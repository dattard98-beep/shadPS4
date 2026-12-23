// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <utility>

#include "shader_recompiler/ir/ir_emitter.h"

namespace Shader::Optimization::SkyValue {

inline thread_local IR::IREmitter* emitter{};

// A value of the shader, for the drawing in weather_sky.h.
struct F {
    IR::F32 v;

    F() = default;
    F(float value) : v{emitter->Imm32(value)} {}
    F(const IR::F32& value) : v{value} {}
};

inline F operator+(const F& a, const F& b) {
    return IR::F32{emitter->FPAdd(a.v, b.v)};
}
inline F operator-(const F& a, const F& b) {
    return IR::F32{emitter->FPSub(a.v, b.v)};
}
inline F operator*(const F& a, const F& b) {
    return IR::F32{emitter->FPMul(a.v, b.v)};
}
inline F Fract(const F& a) {
    return IR::F32{emitter->FPFract(a.v)};
}
inline F Floor(const F& a) {
    return IR::F32{emitter->FPFloor(a.v)};
}
inline F Abs(const F& a) {
    return IR::F32{emitter->FPAbs(a.v)};
}
inline F Sqrt(const F& a) {
    return emitter->FPSqrt(a.v);
}
inline F Rcp(const F& a) {
    return IR::F32{emitter->FPRecip(a.v)};
}
inline F Min(const F& a, const F& b) {
    return IR::F32{emitter->FPMin(a.v, b.v)};
}
inline F Max(const F& a, const F& b) {
    return IR::F32{emitter->FPMax(a.v, b.v)};
}
inline std::pair<F, F> SinCos(const F& a) {
    const F turns = a * F{0.15915494f}; // the unit of the console's sine
    return {F{emitter->FPSin(turns.v)}, F{emitter->FPCos(turns.v)}};
}

} // namespace Shader::Optimization::SkyValue
