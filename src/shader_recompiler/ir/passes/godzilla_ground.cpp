// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <unordered_map>
#include <vector>

#include "common/logging/log.h"
#include "core/godzilla/weather.h"
#include "core/godzilla/weather_ground.h"
#include "shader_recompiler/info.h"
#include "shader_recompiler/ir/basic_block.h"
#include "shader_recompiler/ir/ir_emitter.h"
#include "shader_recompiler/ir/passes/godzilla_value.h"
#include "shader_recompiler/ir/program.h"
#include "shader_recompiler/ir/reg.h"
#include "shader_recompiler/profile.h"

namespace Shader::Optimization {

namespace {

// All of them get these from their vertex shaders.
constexpr u32 PositionInput = 1; // and the distance
constexpr u32 NormalInput = 2;

// Where a shader has its things in its constants, in dwords.
struct Layout {
    u8 brightness;
    u8 fog;
    u8 fog_range;
};

struct StageShader {
    u32 hash;
    u16 texture; // the instruction that reads the color
    u16 layout;
};

// Of all stages, from the names in the game's own shader files; sorted by hash.
#include "shader_recompiler/ir/passes/godzilla_ground_table.inc"

const StageShader* Find(u64 hash) {
    const auto it = std::ranges::lower_bound(StageShaders, hash, {}, &StageShader::hash);
    return it != std::end(StageShaders) && it->hash == hash ? &*it : nullptr;
}

using SkyValue::F;

F Input(const Profile& profile, u32 number, u32 comp) {
    IR::IREmitter& ir = *SkyValue::emitter;
    const auto attribute = IR::Attribute(u32(IR::Attribute::Param0) + number);
    if (!profile.needs_manual_interpolation) {
        return ir.GetAttribute(attribute, comp);
    }
    const F p0 = ir.GetAttribute(attribute, comp, 0);
    const F p1 = ir.GetAttribute(attribute, comp, 1);
    const F p2 = ir.GetAttribute(attribute, comp, 2);
    return p0 + (p1 - p0) * F{ir.GetAttribute(IR::Attribute::BaryCoordSmooth, 0)} +
           (p2 - p0) * F{ir.GetAttribute(IR::Attribute::BaryCoordSmooth, 1)};
}

F LowBits(const IR::U32& bits) {
    IR::IREmitter& ir = *SkyValue::emitter;
    const IR::U32 low{ir.BitwiseAnd(bits, ir.Imm32(Core::Godzilla::Weather::Ground::TagMask))};
    return IR::F32{ir.ConvertUToF(32, 32, low)};
}

// How much the surface faces the sky.
F Up(const Profile& profile) {
    std::array<F, 3> n;
    for (u32 i = 0; i < 3; ++i) {
        n[i] = Input(profile, NormalInput, i);
    }
    return n[1] * Rcp(Sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] + 1.0e-12f));
}

IR::Block* Home(const IR::Program& program, const IR::Inst* inst) {
    for (IR::Block* const block : program.blocks) {
        for (const IR::Inst& other : block->Instructions()) {
            if (&other == inst) {
                return block;
            }
        }
    }
    return nullptr;
}

// The blocks that can be reached without going through `block`.
std::vector<const IR::Block*> Avoiding(const IR::Block* entry, const IR::Block* block) {
    std::vector<const IR::Block*> found;
    if (entry != block) {
        found.push_back(entry);
    }
    for (size_t i = 0; i < found.size(); ++i) {
        for (const IR::Block* const next : found[i]->ImmSuccessors()) {
            if (next != block && std::ranges::find(found, next) == found.end()) {
                found.push_back(next);
            }
        }
    }
    return found;
}

// The constants' address made again where `ir` is; a shader loads it anew all over. Empty if it
// comes from anything but the shader's own registers and tables.
IR::Value Again(IR::IREmitter& ir, const IR::Value& value) {
    if (value.IsImmediate()) {
        return value;
    }
    const IR::Inst& inst = *value.Inst();
    const auto arg = [&](size_t i) { return Again(ir, inst.Arg(i)); };
    switch (inst.GetOpcode()) {
    case IR::Opcode::GetUserData:
        return ir.GetUserData(inst.Arg(0).ScalarReg());
    case IR::Opcode::ReadConst: {
        const IR::Value base = arg(0);
        return base.IsEmpty() || !inst.Arg(1).IsImmediate()
                   ? IR::Value{}
                   : ir.ReadConst(base, IR::U32{inst.Arg(1)});
    }
    case IR::Opcode::CompositeConstructU32x2: {
        const IR::Value a = arg(0);
        const IR::Value b = arg(1);
        return a.IsEmpty() || b.IsEmpty() ? IR::Value{} : ir.CompositeConstruct(a, b);
    }
    case IR::Opcode::CompositeConstructU32x4: {
        const std::array<IR::Value, 4> v{arg(0), arg(1), arg(2), arg(3)};
        return std::ranges::any_of(v, &IR::Value::IsEmpty)
                   ? IR::Value{}
                   : ir.CompositeConstruct(v[0], v[1], v[2], v[3]);
    }
    default:
        return {};
    }
}

struct Use {
    IR::Inst* user;
    size_t arg;
    u32 comp;
    bool is_bits;
};

} // namespace

// Adds the weather's wetness, puddles and snow to the shaders of Godzilla's stages.
void GodzillaGroundPass(IR::Program& program, const Profile& profile) {
    namespace Ground = Core::Godzilla::Weather::Ground;
    if (program.info.hw_stage != HwStage::Fragment || !Core::Godzilla::Weather::IsActive()) {
        return;
    }
    const StageShader* const shader = Find(program.info.pgm_hash);
    if (!shader) {
        return;
    }
    const Layout& layout = Layouts[shader->layout];
    const auto unknown = [&](const char* what) {
        LOG_WARNING(Render_Vulkan, "Godzilla weather: stage shader {:#x} is not as expected, {}",
                    shader->hash, what);
    };

    // The color of the texture, the constants and the finished color.
    IR::Inst* texel{};
    IR::Value constants;
    IR::BufferInstInfo constants_info{};
    IR::Block* last{};
    IR::Block::iterator finish{};
    std::array<IR::Inst*, 3> outputs{};
    for (IR::Block* const block : program.blocks) {
        for (auto it = block->begin(); it != block->end(); ++it) {
            IR::Inst& inst = *it;
            if (inst.GetOpcode() == IR::Opcode::ImageSampleRaw &&
                inst.Flags<IR::TextureInstInfo>().pc == shader->texture) {
                texel = &inst;
            } else if (inst.GetOpcode() == IR::Opcode::ReadConstBuffer && constants.IsEmpty() &&
                       inst.Arg(1).IsImmediate() && inst.Arg(1).U32() == layout.brightness) {
                constants = inst.Arg(0);
                constants_info = inst.Flags<IR::BufferInstInfo>();
            } else if (inst.GetOpcode() == IR::Opcode::SetAttribute &&
                       inst.Arg(0).Attribute() == IR::Attribute::RenderTarget0) {
                if (!last) {
                    last = block;
                    finish = it;
                }
                if (const u32 comp = inst.Arg(2).U32(); comp < 3 && last == block) {
                    outputs[comp] = &inst;
                }
            }
        }
    }
    if (!outputs[0] && !outputs[1] && !outputs[2]) {
        return; // nothing but depth
    }
    if (!texel || constants.IsEmpty() || !outputs[0] || !outputs[1] || !outputs[2]) {
        unknown("something is missing");
        return;
    }

    // The place where the texture's color and the constants are both known: in the block that
    // reads the color, which all blocks that use it come after.
    IR::Block* const home = Home(program, texel);
    const std::vector<const IR::Block*> elsewhere = Avoiding(program.blocks.front(), home);
    const auto is_later = [&](const IR::Block* block) {
        return block != home && std::ranges::find(elsewhere, block) == elsewhere.end();
    };
    struct Color {
        u32 comp;
        bool is_bits;
    };
    std::unordered_map<const IR::Inst*, Color> colors; // under any name
    auto place = home->end();
    bool seen_texel = false;
    for (auto it = home->begin(); it != home->end(); ++it) {
        IR::Inst& inst = *it;
        const bool is_extract =
            inst.GetOpcode() == IR::Opcode::CompositeExtractF32x4 && inst.Arg(0).TryInst() == texel;
        if (is_extract && inst.Arg(1).U32() < 3) {
            colors[&inst] = {inst.Arg(1).U32(), false};
        }
        seen_texel |= is_extract;
        if (is_extract) {
            place = std::next(it);
        }
    }
    if (!seen_texel) {
        unknown("its order");
        return;
    }
    u32 early = 0;
    std::vector<Use> uses;
    for (IR::Block* const block : program.blocks) {
        bool after = is_later(block);
        for (auto it = block->begin(); it != block->end(); ++it) {
            after |= block == home && it == place;
            IR::Inst& inst = *it;
            const auto opcode = inst.GetOpcode();
            const bool to_bits = opcode == IR::Opcode::BitCastU32F32;
            if (to_bits || opcode == IR::Opcode::BitCastF32U32) {
                const auto from = colors.find(inst.Arg(0).TryInst());
                if (from != colors.end()) {
                    colors[&inst] = {from->second.comp, to_bits};
                    continue;
                }
            }
            if (opcode == IR::Opcode::SetVectorRegister ||
                opcode == IR::Opcode::SetScalarRegister) {
                continue;
            }
            for (size_t arg = 0; arg < inst.NumArgs(); ++arg) {
                const auto from = colors.find(inst.Arg(arg).TryInst());
                if (from == colors.end()) {
                    continue;
                }
                const auto is_known = [&](const IR::Block* from_block) {
                    return from_block == home || is_later(from_block);
                };
                if (after || (IR::IsPhi(inst) && is_known(inst.PhiBlock(arg)))) {
                    uses.push_back({&inst, arg, from->second.comp, from->second.is_bits});
                } else {
                    ++early;
                }
            }
        }
    }
    if (early != 0 || uses.empty()) {
        unknown(early != 0 ? "early uses" : "no uses");
        return;
    }

    IR::IREmitter ir{*home, place};
    SkyValue::emitter = &ir;
    IR::Value address = Again(ir, constants);
    if (address.IsEmpty()) {
        SkyValue::emitter = nullptr;
        unknown("its constants");
        return;
    }
    const auto constant = [&](u32 at) {
        return ir.ReadConstBuffer(address, ir.Imm32(at), constants_info);
    };
    const auto surface_of = [&](const std::array<F, 3>& texture, std::array<F, 3>& position) {
        for (u32 i = 0; i < 3; ++i) {
            position[i] = Input(profile, PositionInput, i);
        }
        return Ground::Cover<F>(texture, position, Up(profile),
                                LowBits(constant(layout.brightness)));
    };
    std::array<F, 3> position;
    std::array<F, 3> color;
    for (const auto& [inst, what] : colors) {
        if (inst->GetOpcode() == IR::Opcode::CompositeExtractF32x4) {
            color[what.comp] = IR::F32{IR::Value{const_cast<IR::Inst*>(inst)}};
        }
    }
    for (F& comp : color) {
        if (comp.v.IsEmpty()) {
            comp = F{0.0f};
        }
    }
    auto surface = surface_of(color, position);
    std::array<IR::Value, 3> bits;
    for (u32 i = 0; i < 3; ++i) {
        bits[i] = ir.BitCast<IR::U32>(surface.color[i].v);
    }
    for (const Use& use : uses) {
        use.user->SetArg(use.arg,
                         use.is_bits ? bits[use.comp] : IR::Value{surface.color[use.comp].v});
    }

    ir = IR::IREmitter{*last, finish};
    if (last != home && !is_later(last)) {
        // Pixels that the texture left out come by here too.
        address = Again(ir, constants);
        surface = surface_of({0.0f, 0.0f, 0.0f}, position);
    }
    std::array<F, 4> fog;
    for (u32 i = 0; i < 4; ++i) {
        fog[i] = ir.BitCast<IR::F32>(constant(layout.fog + i));
    }
    const std::array<F, 3> done{IR::F32{outputs[0]->Arg(1)}, IR::F32{outputs[1]->Arg(1)},
                                IR::F32{outputs[2]->Arg(1)}};
    const F depth = Input(profile, PositionInput, 3);
    const F brightness = ir.BitCast<IR::F32>(constant(layout.brightness));
    const F ticks = LowBits(constant(layout.fog));
    const auto mirrored =
        Ground::Mirror<F>(done, surface.puddle, position, depth, fog,
                          ir.BitCast<IR::F32>(constant(layout.fog_range + 2)),
                          ir.BitCast<IR::F32>(constant(layout.fog_range + 3)), brightness, ticks);
    const auto result = Ground::Drift<F>(mirrored, position, depth, fog, brightness, ticks,
                                         LowBits(constant(layout.fog + 1)));
    for (u32 i = 0; i < 3; ++i) {
        outputs[i]->SetArg(1, result[i].v);
    }
    SkyValue::emitter = nullptr;
}

} // namespace Shader::Optimization
