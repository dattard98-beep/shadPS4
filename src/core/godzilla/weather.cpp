// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <optional>
#include <random>
#include <string_view>

#include <fmt/format.h>

#include "common/logging/log.h"
#include "common/path_util.h"
#include "core/godzilla/mod_fighters.h"
#include "core/godzilla/split_screen.h"
#include "core/godzilla/weather.h"
#include "core/godzilla/weather_ambience.h"
#include "core/godzilla/weather_ground.h"
#include "core/godzilla/weather_menu.h"
#include "core/godzilla/weather_sky.h"
#include "core/godzilla/weather_thunder.h"

namespace Core::Godzilla::Weather {

namespace {

// Addresses in the game's file, CUSA02046 1.01.
constexpr u64 LinkBase = 0x400000;
constexpr u64 ApplyAllValues = 0x58a400;
constexpr u64 Online = 0xac3350;
constexpr u64 BattleSeed = 0xb9aa10 + 0x2794e8;
constexpr u64 StageArea = 0xb9aa10 + 0x3f0;
constexpr u64 StageVariant = StageArea + 4;
constexpr u64 BattleTask = 0xac0890;
constexpr u64 Fighters = 0xac08a0;   // four
constexpr u64 PacsToLoad = 0xb9a960; // a list; its first is the one being read
constexpr u64 ActiveCamera = 0xb9aa10 + 0x3e8;

// The stage's look as it is handed to the materials, as floats.
constexpr u64 Look = 0xe183e0 + 0x460;
constexpr u64 LookChanged = 0xe183e0 + 0x530;
enum LookValue : u32 {
    HeightFog = 0,   // color and density
    DistanceFog = 4, // color and density
    HeightRange = 8, // start, 1 / length
    DistanceRange = 10,
    SkyFog = 12, // height, 1 / length, exponent, least amount
    Ambient1 = 16,
    Ambient2 = 20,
    ShadowLight = 30, // light left in a shadow
    Brightness = 31,  // of the finished color of everything
    LookValues = 32,
};
constexpr u8 AllChanged = 0xf;

// Offsets in a material's list of parameters.
constexpr u64 ParamAmbient1 = 0x38;
constexpr u64 ParamAmbient2 = 0x40;
constexpr u64 ParamShadowLight = 0x48;

// Offsets in the stage: its sky's SkyFogParam values.
constexpr u64 StageSkyCount = 0x300;
constexpr u64 StageSkies = 0x308;

// Offsets in a camera.
constexpr u64 CameraEye = 0xe0;
constexpr u64 CameraView = 0x160;
constexpr u64 CameraProjection = 0x220;

// Offset in a fighter: what was picked, first the number of the monster (16 bits).
constexpr u64 FighterPick = 0x818;

constexpr float StepsPerSecond = 60.0f;

u8* g_image = nullptr;
bool g_lightning = true;
std::atomic<bool> g_sky_shader{true};

// Of the battle; used on the game's main thread only.
Kind g_kind = Kind::Clear;
u32 g_seed = 0;
u32 g_steps = 0;
bool g_in_battle = false;
Kind g_rolled = Kind::Clear; // before a fighter brought another one
bool g_mist = false;         // Godzilla Ultima's, with any weather
s64 g_mist_from = 0;         // step; before the battle if it was chosen early in it
bool g_ultima = false;       // fights
bool g_snow_goji = false;

// After a choice in the pause menu the picture goes over to the new weather, also while the game
// stands still.
constexpr float FadeSeconds = 1.5f;
float g_fade = 1.0f; // 0: as before the choice, 1: done
std::chrono::steady_clock::time_point g_look_time;
u64 g_stage = 0; // the stage of the last step
bool g_sky_changed = false;
float g_wet = 0.0f; // as shown; moves to what GroundTarget says
float g_snow = 0.0f;

// The look as the game has it, and as this last wrote it.
std::array<float, LookValues> g_source{};
std::array<float, LookValues> g_written{};
std::array<float, LookValues> g_fade_from{};
bool g_changed = false;

std::mutex g_view_mutex;
Views g_views;
std::array<std::chrono::steady_clock::time_point, 2> g_view_times;

// The battle stays loaded, without steps, through cutscenes and the screens at its end.
struct Falling {
    u32 steps = 0;      // when it was last looked at
    float still = 0.0f; // seconds without a step
    float extra = 0.0f; // seconds rain and snow fell without steps
    float shown = 1.0f; // 0: they are hidden
    bool moves = true;  // false: they stand still or are hidden, and make no sound
};
Falling g_falling;

template <typename T>
T& At(u64 address) {
    return *reinterpret_cast<T*>(g_image + (address - LinkBase));
}

template <typename T>
T& Field(u64 object, u64 offset) {
    return *reinterpret_cast<T*>(object + offset);
}

u64 Mix(u64 v) {
    v += 0x9e3779b97f4a7c15ull;
    v = (v ^ (v >> 30)) * 0xbf58476d1ce4e5b9ull;
    v = (v ^ (v >> 27)) * 0x94d049bb133111ebull;
    return v ^ (v >> 31);
}

float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

const char* Name(Kind kind) {
    switch (kind) {
    case Kind::Rain:
        return "rain";
    case Kind::Fog:
        return "fog";
    case Kind::Snow:
        return "snow";
    case Kind::Storm:
        return "storm";
    case Kind::Snowstorm:
        return "snowstorm";
    default:
        return "clear";
    }
}

struct Preset {
    std::array<float, 3> tint; // of the fog, on the stage's own fog brightness
    float least_luminance;     // of the fog
    float most_luminance;
    float fog_density;  // far away
    float fog_start;    // distance
    float fog_length;   // distance to full density
    float ground_fog;   // density added near the ground
    float sky_cover;    // how much of the sky is fog
    float gray_ambient; // how much the light on the kaiju loses its color
    float ambient;
    float shadow_light; // shadows fade under clouds
    float brightness;
    float first; // strength at the start of the battle
    float grow;  // seconds to full strength
};

// clang-format off
constexpr Preset Presets[]{
    {},
    {{0.93f, 1.00f, 1.08f}, 0.30f, 0.80f, 0.78f, 20.0f, 620.0f, 0.15f, 0.82f, 0.5f, 0.85f, 1.6f, 0.80f, 0.45f, 80.0f},
    {{1.00f, 1.00f, 1.00f}, 0.40f, 1.10f, 0.86f, 10.0f, 430.0f, 0.35f, 0.95f, 0.6f, 0.95f, 2.0f, 0.95f, 0.30f, 60.0f},
    {{0.96f, 1.00f, 1.06f}, 0.45f, 1.10f, 0.80f, 20.0f, 560.0f, 0.20f, 0.88f, 0.5f, 1.00f, 1.6f, 0.95f, 0.40f, 90.0f},
    {{0.86f, 0.96f, 1.12f}, 0.16f, 0.42f, 0.84f, 20.0f, 560.0f, 0.15f, 0.93f, 0.7f, 0.75f, 1.6f, 0.62f, 0.60f, 60.0f},
    {{0.96f, 1.00f, 1.06f}, 0.45f, 1.10f, 0.84f, 20.0f, 490.0f, 0.22f, 0.90f, 0.5f, 1.00f, 1.6f, 0.93f, 0.55f, 60.0f},
};
// clang-format on

float Strength() {
    const Preset& p = Presets[u32(g_kind)];
    if (g_kind == Kind::Clear) {
        return 0.0f;
    }
    const float t = std::min(float(g_steps) / StepsPerSecond / p.grow, 1.0f);
    return Lerp(p.first, 1.0f, t * t * (3.0f - 2.0f * t));
}

// Ultima's red mist.
struct Mist {
    // As the picture has them, before the game brightens it.
    std::array<float, 3> far{0.170f, 0.005f, 0.015f};
    std::array<float, 3> low{0.125f, 0.003f, 0.004f};
    float far_density = 0.90f;
    float far_start = 25.0f;
    float far_length = 520.0f;
    float low_density = 0.55f;
    float low_height = 55.0f; // about the chest of a kaiju
    float sky_cover = 0.88f;
};
constexpr Mist RedMist{};

float MistStrength() {
    if (!g_in_battle || !g_mist || s64(g_steps) < g_mist_from) {
        return 0.0f;
    }
    const float seconds = float(s64(g_steps) - g_mist_from) / StepsPerSecond;
    const float t = std::min(seconds / 30.0f, 1.0f);
    // Mostly there when the battle begins; it never appears all at once.
    return std::min(seconds / 1.5f, 1.0f) * Lerp(0.65f, 1.0f, t * t * (3.0f - 2.0f * t));
}

// The look of the weather, or of the stage, seen through the red mist.
void AddMist(std::array<float, LookValues>& look, float strength, float flash) {
    const Mist& m = RedMist;
    // The shaders make this of a fog color in the end; the weather's own light stays in it.
    const float scale = (1.0f + 1.2f * flash) / (0.5f * std::max(g_source[Brightness], 0.05f));
    for (u32 i = 0; i < 3; ++i) {
        look[DistanceFog + i] = Lerp(look[DistanceFog + i], m.far[i] * scale, strength);
        look[HeightFog + i] = Lerp(look[HeightFog + i], m.low[i] * scale, strength);
    }
    look[DistanceFog + 3] =
        Lerp(look[DistanceFog + 3], std::max(look[DistanceFog + 3], m.far_density), strength);
    look[HeightFog + 3] =
        Lerp(look[HeightFog + 3], std::max(look[HeightFog + 3], m.low_density), strength);
    if (const float inverse = look[DistanceRange + 1]; inverse > 0.0f) {
        const float start = look[DistanceRange];
        const float end = start + 1.0f / inverse;
        const float new_start = Lerp(start, std::min(m.far_start, start), strength);
        const float new_end = Lerp(end, std::min(m.far_start + m.far_length, end), strength);
        look[DistanceRange] = new_start;
        look[DistanceRange + 1] = 1.0f / std::max(new_end - new_start, 50.0f);
    }
    // From its start down to the ground this fog gets thicker, so its length is negative.
    if (const float inverse = look[HeightRange + 1]; inverse < 0.0f) {
        const float top = look[HeightRange];
        const float bottom = top + 1.0f / inverse;
        const float new_top = Lerp(top, std::max(top, m.low_height), strength);
        const float new_bottom = Lerp(bottom, std::max(bottom, -10.0f), strength);
        look[HeightRange] = new_top;
        look[HeightRange + 1] = -1.0f / std::max(new_top - new_bottom, 10.0f);
    }
    look[SkyFog + 3] = Lerp(look[SkyFog + 3], std::max(look[SkyFog + 3], m.sky_cover), strength);
    constexpr std::array<float, 3> light{1.18f, 0.66f, 0.68f};
    for (const u32 at : {u32(Ambient1), u32(Ambient2)}) {
        for (u32 i = 0; i < 3; ++i) {
            look[at + i] *= Lerp(1.0f, light[i], strength);
        }
    }
}

struct GroundCover {
    float wet;
    float snow;
};

// What has come down so far, for the shaders of the stage: wet ground and puddles, or snow.
GroundCover GroundTarget() {
    const float t = float(g_steps) / StepsPerSecond;
    switch (g_kind) {
    case Kind::Rain:
        return {std::min(0.15f + t / 100.0f, 0.80f), 0.0f};
    case Kind::Storm:
        return {std::min(0.25f + t / 60.0f, 1.0f), 0.0f};
    case Kind::Snow:
        return {0.0f, std::min(0.10f + t / 240.0f, 0.80f)};
    case Kind::Snowstorm:
        return {0.0f, std::min(0.15f + t / 110.0f, 1.0f)};
    default:
        return {0.0f, 0.0f};
    }
}

// The battle is cut in slots of 5 seconds; a slot may hold one strike, which is a flash and a
// weaker second one. Never more than those two in a second.
struct Lightning {
    Sky::Strike sky;
    float near = 0.0f; // 0 to 1
    u32 seed = 0;
    s32 since = -1; // steps

    // How much of it lights the stage.
    float Stage() const {
        return sky.flash * (0.25f + 0.75f * near * near);
    }
};

Lightning FindLightning() {
    constexpr u32 SlotSteps = 300;
    Lightning found;
    if (g_kind != Kind::Storm || !g_lightning) {
        return found;
    }
    const u32 slot = g_steps / SlotSteps;
    const u64 h = Mix(u64(g_seed) << 32 | slot);
    if (h % 100 >= 72) {
        return found;
    }
    const s32 since = s32(g_steps % SlotSteps) - s32((h >> 8) % (SlotSteps - 90));
    if (since < 0) {
        return found;
    }
    found.since = since;
    found.seed = u32(h >> 32);
    found.near = float((h >> 24) & 0xff) / 255.0f;
    const float size = 0.65f + 0.34f * found.near;
    const float first = std::exp(-float(since) / 6.0f);
    const float second = since >= 22 ? 0.7f * std::exp(-float(since - 22) / 10.0f) : 0.0f;
    const float flash = size * std::max(first, second);
    found.sky.flash = flash < 0.01f ? 0.0f : flash;

    // Most are before the camera: it is where each player looks, only the time is shared.
    static u32 placed = 0;
    static Sky::Strike place;
    if (placed != found.seed) {
        placed = found.seed;
        const u64 camera = At<u64>(ActiveCamera);
        const float* view = camera ? &Field<float>(camera, CameraView) : nullptr;
        const float ahead = view ? std::atan2(-view[2], -view[10]) / 6.2831853f : 0.0f;
        const float random = float((h >> 40) & 0xff) / 255.0f - 0.5f;
        const bool before = ((h >> 48) & 3) != 0;
        place.angle = ahead + random * (before ? 0.17f : 1.0f);
        // Six of ten are bolts, the others stay in the clouds.
        place.shape = u32((h >> 50) & 7) | ((h >> 53) % 10 < 6 ? Sky::StrikeBolt : 0);
    }
    found.sky.angle = place.angle;
    found.sky.shape = place.shape;
    return found;
}

std::array<float, LookValues> Change(const std::array<float, LookValues>& from, float strength,
                                     float flash) {
    const Preset& p = Presets[u32(g_kind)];
    auto to = from;
    const auto luminance = [&from](u32 at) {
        return 0.3f * from[at] + 0.6f * from[at + 1] + 0.1f * from[at + 2];
    };
    const float fog = std::clamp(luminance(DistanceFog), p.least_luminance, p.most_luminance) *
                      (1.0f + 1.8f * flash);
    for (u32 i = 0; i < 3; ++i) {
        const float color = fog * p.tint[i];
        to[HeightFog + i] = Lerp(from[HeightFog + i], color, strength);
        to[DistanceFog + i] = Lerp(from[DistanceFog + i], color, strength);
        for (const u32 at : {u32(Ambient1), u32(Ambient2)}) {
            const float gray = Lerp(from[at + i], luminance(at), p.gray_ambient * strength);
            to[at + i] = gray * Lerp(1.0f, p.ambient, strength) * (1.0f + 0.8f * flash);
        }
    }
    to[HeightFog + 3] = std::min(from[HeightFog + 3] + p.ground_fog * strength, 1.0f);
    to[DistanceFog + 3] = std::max(from[DistanceFog + 3], p.fog_density * strength);

    // Start and length, with a stage's own fog kept when it is the thicker one.
    const float inverse = from[DistanceRange + 1];
    if (inverse > 0.0f) {
        const float start = from[DistanceRange];
        const float end = start + 1.0f / inverse;
        const float new_start = Lerp(start, std::min(p.fog_start, start), strength);
        const float new_end = Lerp(end, std::min(p.fog_start + p.fog_length, end), strength);
        to[DistanceRange] = new_start;
        to[DistanceRange + 1] = 1.0f / std::max(new_end - new_start, 50.0f);
    }
    to[SkyFog + 3] = std::max(from[SkyFog + 3], p.sky_cover * strength);
    to[ShadowLight] = from[ShadowLight] * Lerp(1.0f, p.shadow_light, strength);
    to[Brightness] = from[Brightness] * Lerp(1.0f, p.brightness, strength) * (1.0f + 1.1f * flash);
    return to;
}

// Rain and snow fall while the battle runs, and in a cutscene that moves the stage's camera. In the
// pause menu they stand still with everything else. Anything else is not a picture of the stage.
void UpdateFalling(const View& last, u64 camera, float seconds) {
    Falling& f = g_falling;
    if (f.steps != g_steps) {
        f.steps = g_steps;
        f.still = 0.0f;
    } else {
        f.still += seconds;
    }
    constexpr float Hitch = 0.25f; // a slow frame is no cutscene
    f.moves = f.still < Hitch;
    bool visible = f.moves || WeatherMenu::GetPanel().visible;
    if (!visible && camera &&
        (std::memcmp(last.eye.data(), &Field<float>(camera, CameraEye), sizeof(last.eye)) != 0 ||
         std::memcmp(last.view.data(), &Field<float>(camera, CameraView), sizeof(last.view)) !=
             0)) {
        f.extra += seconds;
        f.moves = visible = true;
    }
    const float most = seconds * 5.0f;
    f.shown = std::clamp(f.shown + (visible ? most : -most), 0.0f, 1.0f);
}

void Publish(float strength, float light, float mist, float seconds) {
    std::scoped_lock lock{g_view_mutex};
    const s32 half = SplitScreen::DrawnView();
    const u32 index = half == 1 ? 1 : 0;
    g_views.split = half >= 0;
    View& view = g_views.view[index];
    const u64 camera = At<u64>(ActiveCamera);
    UpdateFalling(view, camera, seconds);
    Ambience::Set(g_kind, g_falling.moves ? strength : 0.0f);
    view.kind = g_kind;
    view.strength = strength * g_falling.shown;
    view.seconds = float(g_steps) / StepsPerSecond + g_falling.extra;
    view.light = light;
    view.mist = mist;
    if (!camera) {
        view.strength = 0.0f;
        return;
    }
    std::memcpy(view.eye.data(), &Field<float>(camera, CameraEye), sizeof(view.eye));
    std::memcpy(view.view.data(), &Field<float>(camera, CameraView), sizeof(view.view));
    std::memcpy(view.projection.data(), &Field<float>(camera, CameraProjection),
                sizeof(view.projection));
    g_view_times[index] = std::chrono::steady_clock::now();
}

// Called while the game's loader opens a file.
ModFighters::Stay HowLongItStays(std::string_view name) {
    constexpr u64 EntryName = 0x10;
    constexpr u64 EntryGroup = 0x90; // 1: the player's kaiju, for all stages; 2: for this stage
    const u64 list = At<u64>(PacsToLoad + 8);
    const u64 entry = list ? Field<u64>(list, 0) : 0;
    if (!entry || entry == list) {
        return ModFighters::Stay::Stage;
    }
    const char* text = &Field<char>(entry, EntryName);
    std::string_view loading{text, strnlen(text, 0x80)};
    loading = loading.substr(loading.find_last_of('/') + 1);
    return loading == name && Field<u16>(entry, EntryGroup) == 1 ? ModFighters::Stay::Run
                                                                 : ModFighters::Stay::Stage;
}

// Whether mods fight that bring their own weather. Which files were read is known when the battle
// begins, the fighters are not there until it runs.
void LookForMods() {
    std::array<u32, 4> numbers{};
    if (g_steps > 0) {
        for (u32 i = 0; i < numbers.size(); ++i) {
            const u64 fighter = At<u64>(Fighters + i * 8);
            const u64 pick = fighter ? Field<u64>(fighter, FighterPick) : 0;
            numbers[i] = pick ? Field<u16>(pick, 0) : 0;
        }
    }
    g_ultima = ModFighters::IsThere(ModFighters::Who::Ultima, numbers);
    g_snow_goji = ModFighters::IsThere(ModFighters::Who::SnowGoji, numbers);
    // Online all see the same, so nobody can switch theirs off alone.
    const bool online = At<s32>(Online) != 0;
    const bool mist = g_ultima && (online || WeatherMenu::IsOn(WeatherMenu::Own::UltimaMist));
    const bool snowstorm =
        g_snow_goji && (online || WeatherMenu::IsOn(WeatherMenu::Own::SnowGojiStorm));
    const Kind kind = snowstorm ? Kind::Snowstorm : g_rolled;
    if (mist == g_mist && kind == g_kind) {
        return;
    }
    if (mist != g_mist) {
        g_mist_from = g_steps;
    }
    g_mist = mist;
    g_kind = kind;
    LOG_INFO(Core, "Godzilla weather: {}{}{} (fighters {} {} {} {})", Name(kind),
             snowstorm ? " of Snow Goji" : "", mist ? ", red mist of Godzilla Ultima" : "",
             numbers[0], numbers[1], numbers[2], numbers[3]);
}

// A battle begins; its stage is chosen and, online, its seed is set.
PS4_SYSV_ABI void OnBattleStart() {
    const bool online = At<s32>(Online) != 0;
    const u32 area = At<u32>(StageArea);
    const u32 stage = area * 10 + At<u32>(StageVariant);
    if (online) {
        g_seed = At<u32>(BattleSeed);
    } else {
        static std::mt19937 random{std::random_device{}()};
        g_seed = random();
    }
    // Online it must be the same for all players.
    const auto pick = online ? WeatherMenu::SharedPick() : WeatherMenu::Pick();
    g_kind = pick.value_or(Roll(g_seed, stage));
    g_rolled = g_kind;
    g_steps = 0;
    g_in_battle = true;
    LOG_INFO(Core, "Godzilla weather: {}, {} (stage {}, {}, seed {:#x})", Name(g_kind),
             pick ? "chosen" : "random", stage, online ? "online" : "offline", g_seed);
    g_mist = false;
    LookForMods();
    g_fade = 1.0f;
    g_falling = {};
    g_stage = 0;
    g_sky_changed = false;
    const GroundCover ground = GroundTarget();
    g_wet = ground.wet;
    g_snow = ground.snow;
}

void WriteSky(u64 stage, const Lightning& lightning);

// The pause menu is open, once per frame. `chosen`: something of it was just changed.
void OnPause(bool chosen) {
    if (!g_in_battle || At<s32>(Online) != 0) {
        return;
    }
    if (chosen) {
        std::memcpy(g_fade_from.data(), &At<float>(Look), sizeof(g_fade_from));
        g_fade = 0.0f;
        const u32 stage = At<u32>(StageArea) * 10 + At<u32>(StageVariant);
        g_rolled = WeatherMenu::Pick().value_or(Roll(g_seed, stage));
        const bool mist = g_mist;
        LookForMods();
        if (g_mist && !mist) {
            g_mist_from = s64(g_steps) - 30 * s64(StepsPerSecond); // all of it at once
        }
        LOG_INFO(Core, "Godzilla weather: {}{} chosen in the pause menu", Name(g_kind),
                 g_mist ? " with red mist" : "");
    }
    if (g_stage) {
        WriteSky(g_stage, FindLightning());
    }
}

// Online, all players are there and the fight begins on every PC at once.
PS4_SYSV_ABI void OnOnlineStart() {
    g_steps = 0;
    g_mist_from = 0;
}

// Every step of a battle, not while it is paused.
PS4_SYSV_ABI void OnStageStep(u64 stage) {
    ++g_steps;
    if (g_in_battle && g_steps <= 600 && g_steps % 30 == 0) {
        LookForMods();
    }
    const Lightning lightning = g_in_battle ? FindLightning() : Lightning{};
    if (lightning.since == 0) {
        // Sound takes its time: from half a second to four.
        Thunder::Play(lightning.seed, lightning.near, 0.4f + 3.4f * (1.0f - lightning.near));
    }
    g_stage = stage;
    WriteSky(stage, lightning);
}

// The sky has values of its own: the look's, or those for the clouds in its shader.
std::array<float, 4> SkyValues(const Lightning& lightning) {
    std::array<float, 4> sky;
    std::memcpy(sky.data(), &At<float>(Look + SkyFog * 4), sizeof(sky));
    // Mist hangs in clouds, whatever the weather is.
    const bool clouds = (g_kind != Kind::Clear && g_kind != Kind::Fog) || MistStrength() > 0.0f;
    if (g_changed && clouds && g_sky_shader) {
        const u32 cover = g_kind == Kind::Storm  ? Sky::CoverStorm
                          : g_kind == Kind::Rain ? Sky::CoverRain
                                                 : Sky::CoverSnow;
        sky = {float(g_steps) / StepsPerSecond, 0.0f, Sky::Pack(cover, lightning.sky), sky[3]};
    }
    return sky;
}

void CopyToSkies(u64 stage, const std::array<float, 4>& sky) {
    const s32 count = Field<s32>(stage, StageSkyCount);
    const u64 skies = Field<u64>(stage, StageSkies);
    if (!skies || count <= 0 || count > 256) {
        return;
    }
    for (s32 i = 0; i < count; ++i) {
        if (float* values = Field<float*>(skies, u64(i) * 8)) {
            std::memcpy(values, sky.data(), sizeof(sky));
        }
    }
}

void WriteSky(u64 stage, const Lightning& lightning) {
    if (!g_changed && !g_sky_changed) {
        return;
    }
    CopyToSkies(stage, SkyValues(lightning));
    g_sky_changed = g_changed;
}

// In place of the game's own copies of the look to the sky, each step and when a stage begins.
// The GPU thread reads the values at any time: were the game's there even for a moment, the sky
// of the stage without weather flashed up for a frame.
PS4_SYSV_ABI void OnGameSky(u64 stage) {
    CopyToSkies(stage, SkyValues(g_changed && g_in_battle ? FindLightning() : Lightning{}));
}

// Every drawn frame, before the look is handed to the materials.
PS4_SYSV_ABI void OnLook() {
    if (g_in_battle && At<u64>(BattleTask) == 0) {
        g_in_battle = false;
        ModFighters::OnBattleEnd();
    }
    float* live = &At<float>(Look);
    if (!g_changed) {
        std::memcpy(g_source.data(), live, sizeof(g_source));
    } else {
        // What is not as this left it, the game has set since.
        for (u32 i = 0; i < LookValues; ++i) {
            if (std::memcmp(&live[i], &g_written[i], sizeof(float)) != 0) {
                g_source[i] = live[i];
            }
        }
    }
    const auto now = std::chrono::steady_clock::now();
    const float seconds =
        std::min(std::chrono::duration<float>(now - g_look_time).count(), 0.1f); // since then
    g_look_time = now;
    g_fade = g_in_battle ? std::min(g_fade + seconds / FadeSeconds, 1.0f) : 1.0f;
    const float strength = g_in_battle ? Strength() : 0.0f;
    const float mist = MistStrength();
    if (strength <= 0.0f && mist <= 0.0f && g_fade >= 1.0f) {
        if (g_changed) {
            std::memcpy(live, g_source.data(), sizeof(g_source));
            At<u8>(LookChanged) |= AllChanged;
            g_changed = false;
        }
        // The shaders of the stage look for the amounts there at all times.
        if (const float dry = Ground::Tag(live[Brightness], 0); dry != live[Brightness]) {
            live[Brightness] = dry;
            At<u8>(LookChanged) |= AllChanged;
        }
        if (const float bare = Ground::Tag(live[DistanceFog + 1], 0);
            bare != live[DistanceFog + 1]) {
            live[DistanceFog + 1] = bare;
            At<u8>(LookChanged) |= AllChanged;
        }
        return;
    }
    const float flash = FindLightning().Stage();
    g_written = strength > 0.0f ? Change(g_source, strength, flash) : g_source;
    if (mist > 0.0f) {
        AddMist(g_written, mist, flash);
    }
    if (g_fade < 1.0f) {
        const float t = g_fade * g_fade * (3.0f - 2.0f * g_fade);
        for (u32 i = 0; i < LookValues; ++i) {
            g_written[i] = Lerp(g_fade_from[i], g_written[i], t);
        }
    }
    const auto approach = [seconds](float& value, float target) {
        const float most = seconds / FadeSeconds;
        value += std::clamp(target - value, -most, most);
    };
    const GroundCover ground = GroundTarget();
    approach(g_wet, ground.wet);
    approach(g_snow, ground.snow);
    g_written[Brightness] = Ground::Tag(g_written[Brightness], Ground::Amounts(g_wet, g_snow));
    const u32 ticks = u32(float(g_steps) * Ground::TicksPerSecond / StepsPerSecond);
    g_written[DistanceFog] = Ground::Tag(g_written[DistanceFog], ticks % Ground::TickCount);
    g_written[DistanceFog + 1] =
        Ground::Tag(g_written[DistanceFog + 1], u32(mist * float(Ground::MistMost) + 0.5f));
    std::memcpy(live, g_written.data(), sizeof(g_written));
    At<u8>(LookChanged) |= AllChanged;
    g_changed = true;
    const float before = g_source[Brightness];
    Publish(strength * g_fade, before > 0.0f ? g_written[Brightness] / before : 1.0f, mist,
            seconds);
}

// In place of the game's function that gives a material all of the look. The game itself gives
// it the light of the sky only once, when it is made.
PS4_SYSV_ABI void OnMaterial(u64 look, u64 params) {
    reinterpret_cast<PS4_SYSV_ABI void (*)(u64, u64)>(g_image +
                                                      (ApplyAllValues - LinkBase))(look, params);
    const auto copy = [params](u64 param, u32 value, u32 count) {
        if (float* to = Field<float*>(params, param)) {
            std::memcpy(to, &At<float>(Look + value * 4), count * sizeof(float));
        }
    };
    copy(ParamAmbient1, Ambient1, 3);
    copy(ParamAmbient2, Ambient2, 3);
    copy(ParamShadowLight, ShadowLight, 1);
}

struct Site {
    u64 address;
    std::array<u8, 7> expected;
    u32 bytes;
    u64 target; // the function the game calls there; 0: the site loads a function's address
};

enum SiteId : u32 {
    BattleStartSite,
    OnlineStartSite,
    StageStepSite,
    LookSite,
    MaterialSite,
    SiteCount,
};

constexpr std::array<Site, SiteCount> Sites{{
    {0x49f7c3, {0xe8, 0xf8, 0x72, 0xff, 0xff}, 5, 0x496ac0},
    {0x49f8fd, {0xe8, 0x2e, 0x8d, 0x0b, 0x00}, 5, 0x558630},
    {0x5924fb, {0xe8, 0x80, 0x02, 0x00, 0x00}, 5, 0x592780},
    {0x578617, {0xe8, 0xe4, 0x19, 0x01, 0x00}, 5, 0x58a000},
    {0x58a062, {0x48, 0x8d, 0x05, 0x97, 0x03, 0x00, 0x00}, 7, 0},
}};

// The game's loops over the skies of a stage: `call stub; jmp behind the loop` in their place.
struct SkySite {
    u64 address;
    std::array<u8, 7> expected;
    u64 end;                        // where it goes on
    std::array<u8, 3> stage_to_rdi; // mov rdi, the register that has the stage
};

constexpr std::array<SkySite, 3> SkySites{{
    {0x592496, {0x49, 0x8b, 0x8f, 0x08, 0x03, 0x00, 0x00}, 0x5924de, {0x4c, 0x89, 0xff}}, // r15
    {0x592703, {0x48, 0x8d, 0x15, 0xd6, 0x5c, 0x88, 0x00}, 0x59274e, {0x48, 0x89, 0xdf}}, // rbx
    {0x591192, {0x48, 0x8d, 0x15, 0x47, 0x72, 0x88, 0x00}, 0x5911de, {0x4c, 0x89, 0xf7}}, // r14
}};

constexpr u32 StubBytes = 64;

const void* Host(u32 site) {
    switch (site) {
    case BattleStartSite:
        return reinterpret_cast<const void*>(&OnBattleStart);
    case OnlineStartSite:
        return reinterpret_cast<const void*>(&OnOnlineStart);
    case StageStepSite:
        return reinterpret_cast<const void*>(&OnStageStep);
    case LookSite:
        return reinterpret_cast<const void*>(&OnLook);
    default:
        return reinterpret_cast<const void*>(&OnMaterial);
    }
}

bool FitsRel32(s64 v) {
    return v >= std::numeric_limits<s32>::min() && v <= std::numeric_limits<s32>::max();
}

// Calls the host function, then goes on to the game's with its arguments as they were.
bool EmitStub(u8* stub, u32 site) {
    u8* p = stub;
    const auto put = [&p](std::initializer_list<u8> bytes) {
        for (const u8 b : bytes) {
            *p++ = b;
        }
    };
    const auto pointer = [&p](const void* value) {
        const u64 v = reinterpret_cast<u64>(value);
        std::memcpy(p, &v, 8);
        p += 8;
    };
    if (Sites[site].target == 0) {
        put({0x48, 0xb8}); // movabs rax, host; jmp rax
        pointer(Host(site));
        put({0xff, 0xe0});
        return true;
    }
    put({0x57, 0x56, 0x48, 0x83, 0xec, 0x08}); // push rdi; push rsi; sub rsp, 8
    put({0x48, 0xb8});                         // movabs rax, host; call rax
    pointer(Host(site));
    put({0xff, 0xd0});
    put({0x48, 0x83, 0xc4, 0x08, 0x5e, 0x5f}); // add rsp, 8; pop rsi; pop rdi
    put({0xe9});
    const s64 rel = g_image + (Sites[site].target - LinkBase) - (p + 4);
    const s32 rel32 = s32(rel);
    std::memcpy(p, &rel32, 4);
    return FitsRel32(rel);
}

void EmitSkyStub(u8* p, const SkySite& site) {
    std::memcpy(p, site.stage_to_rdi.data(), 3);
    const std::array<u8, 6> before{0x48, 0x83, 0xec, 0x08, 0x48, 0xb8}; // sub rsp, 8; movabs rax
    std::memcpy(p + 3, before.data(), before.size());
    const u64 host = reinterpret_cast<u64>(&OnGameSky);
    std::memcpy(p + 9, &host, 8);
    const std::array<u8, 7> after{0xff, 0xd0, 0x48, 0x83, 0xc4, 0x08, 0xc3}; // call; add rsp; ret
    std::memcpy(p + 17, after.data(), after.size());
}

std::string ReadSetting() {
    std::string word;
    if (const char* env = std::getenv("GZ_WEATHER")) {
        word = env;
    } else {
        // Explorer hides the ending of a file, so one is easily made as weather.txt.txt.
        const auto folder = Common::FS::GetUserPath(Common::FS::PathType::UserDir);
        for (const char* name : {"weather.txt", "weather.txt.txt"}) {
            std::ifstream file{folder / name};
            if (file >> word) {
                break;
            }
        }
    }
    if (word.starts_with("\xef\xbb\xbf")) { // Notepad's byte order mark
        word.erase(0, 3);
    }
    std::ranges::transform(word, word.begin(),
                           [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
    return word;
}

} // namespace

Kind Roll(u32 seed, u32 stage) {
    struct Odds {
        u32 clear, rain, fog, snow, snowstorm; // of 100; the rest is storm
    };
    const auto odds = [stage]() -> Odds {
        switch (stage) {
        case 51: // tutorial
            return {100, 0, 0, 0, 0};
        case 40: // Mt. Fuji
        case 41:
            return {30, 12, 13, 24, 16};
        case 33: // sea
        case 34:
            return {40, 25, 15, 0, 0};
        case 31: // in smog already
            return {50, 22, 5, 8, 5};
        default:
            return {36, 23, 13, 10, 6};
        }
    }();
    u32 roll = u32(Mix(u64(seed) << 32 | stage) >> 32) % 100;
    if (roll < odds.clear) {
        return Kind::Clear;
    }
    roll -= odds.clear;
    if (roll < odds.rain) {
        return Kind::Rain;
    }
    roll -= odds.rain;
    if (roll < odds.fog) {
        return Kind::Fog;
    }
    roll -= odds.fog;
    if (roll < odds.snow) {
        return Kind::Snow;
    }
    roll -= odds.snow;
    return roll < odds.snowstorm ? Kind::Snowstorm : Kind::Storm;
}

PausePanel GetPausePanel() {
    return {g_ultima, g_snow_goji, g_in_battle && At<s32>(Online) == 0};
}

void OnPauseMenu(bool chosen) {
    OnPause(chosen);
}

bool IsActive() {
    return g_image != nullptr;
}

void SkyShaderUnknown() {
    g_sky_shader = false;
}

Views GetViews() {
    std::scoped_lock lock{g_view_mutex};
    Views views = g_views;
    const auto now = std::chrono::steady_clock::now();
    for (u32 i = 0; i < views.view.size(); ++i) {
        // A battle that is drawn sets it every frame.
        View& view = views.view[i];
        if (now - g_view_times[i] > std::chrono::milliseconds(250) || (i == 1 && !views.split) ||
            view.kind == Kind::Clear || view.kind == Kind::Fog) {
            view.strength = 0.0f;
        }
    }
    return views;
}

bool Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, std::string* message) {
    const std::string setting = ReadSetting();
    if (setting == "off" || setting == "0") {
        *message = "weather: switched off";
        return false;
    }
    // What the choice in the menu begins with.
    std::optional<Kind> pick;
    for (const Kind kind :
         {Kind::Clear, Kind::Rain, Kind::Fog, Kind::Snow, Kind::Storm, Kind::Snowstorm}) {
        if (setting == Name(kind)) {
            pick = kind;
        }
    }
    const char* lightning = std::getenv("GZ_LIGHTNING");
    g_lightning = !lightning || std::string_view{lightning} != "0";

    for (const auto& site : Sites) {
        const u64 at = site.address - LinkBase;
        if (at + site.bytes > size ||
            std::memcmp(code + at, site.expected.data(), site.bytes) != 0) {
            *message = fmt::format("weather: the code at {:#x} is not as expected (another patch "
                                   "or game version); not used",
                                   site.address);
            return false;
        }
    }
    for (const auto& site : SkySites) {
        const u64 at = site.address - LinkBase;
        if (at + site.expected.size() > size ||
            std::memcmp(code + at, site.expected.data(), site.expected.size()) != 0) {
            *message = fmt::format("weather: the code at {:#x} is not as expected (another patch "
                                   "or game version); not used",
                                   site.address);
            return false;
        }
    }
    u8* stubs = allocate(u64(SiteCount + SkySites.size()) * StubBytes);
    if (!stubs) {
        *message = "weather: no room for its code";
        return false;
    }
    g_image = code;
    std::array<s32, SiteCount> targets{};
    for (u32 i = 0; i < SiteCount; ++i) {
        u8* stub = stubs + i * StubBytes;
        const bool load = Sites[i].target == 0;
        const s64 rel = stub - (code + (Sites[i].address - LinkBase) + (load ? 7 : 5));
        if (!EmitStub(stub, i) || !FitsRel32(rel)) {
            *message = "weather: its code is out of the game's reach";
            return false;
        }
        targets[i] = s32(rel);
    }
    std::array<s32, SkySites.size()> sky_targets{};
    for (u32 i = 0; i < SkySites.size(); ++i) {
        u8* stub = stubs + (SiteCount + i) * StubBytes;
        const s64 rel = stub - (code + (SkySites[i].address - LinkBase) + 5);
        if (!FitsRel32(rel)) {
            *message = "weather: its code is out of the game's reach";
            return false;
        }
        EmitSkyStub(stub, SkySites[i]);
        sky_targets[i] = s32(rel);
    }
    for (u32 i = 0; i < SkySites.size(); ++i) {
        u8* at = code + (SkySites[i].address - LinkBase);
        at[0] = 0xe8;
        std::memcpy(at + 1, &sky_targets[i], 4);
        at[5] = 0xeb;
        at[6] = u8(SkySites[i].end - (SkySites[i].address + 7));
    }
    for (u32 i = 0; i < SiteCount; ++i) {
        const u32 operand = Sites[i].target == 0 ? 3 : 1;
        std::memcpy(code + (Sites[i].address - LinkBase) + operand, &targets[i], 4);
    }
    ModFighters::SetStayFunction(&HowLongItStays);
    WeatherMenu::Load(pick, !std::getenv("GZ_WEATHER"));
    pick = WeatherMenu::Pick();
    std::string menu;
    WeatherMenu::Apply(code, size, allocate, &menu);
    *message = fmt::format("weather: ready ({}); {}", pick ? Name(*pick) : "random", menu);
    return true;
}

} // namespace Core::Godzilla::Weather
