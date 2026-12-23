// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <utility>

#include "common/logging/log.h"
#include "core/godzilla/weather.h"
#include "core/godzilla/weather_sky.h"
#include "shader_recompiler/info.h"
#include "shader_recompiler/ir/basic_block.h"
#include "shader_recompiler/ir/ir_emitter.h"
#include "shader_recompiler/ir/program.h"
#include "shader_recompiler/profile.h"

namespace Shader::Optimization {

namespace SkyValue {

thread_local IR::IREmitter* emitter{};

// A value of the shader, for the drawing in weather_sky.h.
struct F {
    IR::F32 v;

    F() = default;
    F(float value) : v{emitter->Imm32(value)} {}
    F(const IR::F32& value) : v{value} {}
};

F operator+(const F& a, const F& b) {
    return IR::F32{emitter->FPAdd(a.v, b.v)};
}
F operator-(const F& a, const F& b) {
    return IR::F32{emitter->FPSub(a.v, b.v)};
}
F operator*(const F& a, const F& b) {
    return IR::F32{emitter->FPMul(a.v, b.v)};
}
F Fract(const F& a) {
    return IR::F32{emitter->FPFract(a.v)};
}
F Floor(const F& a) {
    return IR::F32{emitter->FPFloor(a.v)};
}
F Abs(const F& a) {
    return IR::F32{emitter->FPAbs(a.v)};
}
F Sqrt(const F& a) {
    return emitter->FPSqrt(a.v);
}
F Rcp(const F& a) {
    return IR::F32{emitter->FPRecip(a.v)};
}
F Min(const F& a, const F& b) {
    return IR::F32{emitter->FPMin(a.v, b.v)};
}
F Max(const F& a, const F& b) {
    return IR::F32{emitter->FPMax(a.v, b.v)};
}
std::pair<F, F> SinCos(const F& a) {
    const F turns = a * F{0.15915494f}; // the unit of the console's sine
    return {F{emitter->FPSin(turns.v)}, F{emitter->FPCos(turns.v)}};
}

} // namespace SkyValue

// Adds the weather's clouds and lightning to Godzilla's sky shader.
void GodzillaSkyPass(IR::Program& program, const Profile& profile) {
    namespace Sky = Core::Godzilla::Weather::Sky;
    using SkyValue::F;
    if (program.info.hw_stage != HwStage::Fragment || program.info.pgm_hash != Sky::ShaderHash) {
        return;
    }
    // Its constants, as the first block reads them: those come before everything.
    const IR::Inst* constants{};
    for (const IR::Inst& inst : program.blocks.front()->Instructions()) {
        if (inst.GetOpcode() == IR::Opcode::ReadConstBuffer) {
            constants = &inst;
            break;
        }
    }
    // The color it puts out.
    IR::Block* block{};
    std::array<IR::Inst*, 3> outputs{};
    IR::Block::iterator first{};
    for (IR::Block* const candidate : program.blocks) {
        for (auto inst = candidate->begin(); inst != candidate->end(); ++inst) {
            if (inst->GetOpcode() != IR::Opcode::SetAttribute ||
                inst->Arg(0).Attribute() != IR::Attribute::RenderTarget0) {
                continue;
            }
            if (!block) {
                block = candidate;
                first = inst;
            }
            if (const u32 comp = inst->Arg(2).U32(); comp < 3 && candidate == block) {
                outputs[comp] = &*inst;
            }
        }
    }
    if (!constants || !outputs[0] || !outputs[1] || !outputs[2]) {
        LOG_WARNING(Render_Vulkan, "Godzilla weather: the sky shader is not as expected");
        Core::Godzilla::Weather::SkyShaderUnknown();
        return;
    }

    IR::IREmitter ir{*block, first};
    SkyValue::emitter = &ir;
    std::array<F, 4> params;
    for (u32 i = 0; i < 4; ++i) {
        params[i] = ir.BitCast<IR::F32>(ir.ReadConstBuffer(constants->Arg(0),
                                                           ir.Imm32(Sky::ParamsOffset + i),
                                                           constants->Flags<IR::BufferInstInfo>()));
    }
    // The point in the world is the second thing the vertex shader hands over.
    std::array<F, 3> position;
    for (u32 i = 0; i < 3; ++i) {
        if (!profile.needs_manual_interpolation) {
            position[i] = ir.GetAttribute(IR::Attribute::Param1, i);
            continue;
        }
        const F p0 = ir.GetAttribute(IR::Attribute::Param1, i, 0);
        const F p1 = ir.GetAttribute(IR::Attribute::Param1, i, 1);
        const F p2 = ir.GetAttribute(IR::Attribute::Param1, i, 2);
        position[i] = p0 + (p1 - p0) * F{ir.GetAttribute(IR::Attribute::BaryCoordSmooth, 0)} +
                      (p2 - p0) * F{ir.GetAttribute(IR::Attribute::BaryCoordSmooth, 1)};
    }
    const std::array<F, 3> color{IR::F32{outputs[0]->Arg(1)}, IR::F32{outputs[1]->Arg(1)},
                                 IR::F32{outputs[2]->Arg(1)}};
    const auto result = Sky::Draw<F>(color, position, params);
    for (u32 i = 0; i < 3; ++i) {
        outputs[i]->SetArg(1, result[i].v);
    }
    SkyValue::emitter = nullptr;
    LOG_INFO(Render_Vulkan, "Godzilla weather: clouds and lightning added to the sky shader");
}

} // namespace Shader::Optimization
