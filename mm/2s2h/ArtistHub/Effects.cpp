#include "Effects.h"
#include "ArtistHubPages.h"
#include "ModernControls.h"
#include "GrassSounds.h"
#include "PaintedGrass.h"
#include "Water.h"
#include "OcarinaCamera.h"
#include "PhotoMode.h"
#include "PhotoAlbum.h"
#include "VideoRecorder.h"
#include "LiveReload.h"
#include <cstring>

#include <cmath>
#include <unordered_map>
#include <vector>
#include <string>
#include <algorithm>
#include <filesystem>
#include <deque>
#include <fstream>
#include <nlohmann/json.hpp>
#include <fast/PostFx.h>
#include <fast/Shading.h>
#include <libultraship/bridge/consolevariablebridge.h>
#include "2s2h/BenGui/BenMenu.h"
#include "2s2h/BenGui/MenuTypes.h"
#include "2s2h/BenGui/UIWidgets.hpp"
#include "2s2h/BenGui/BenGui.hpp"
#include "2s2h/BenPort.h"
#include "TitleFonts.h"
#include "ControllerView.h"
#include "HudButtons.h"
#include "HudPictures.h"
#include "HubLog.h"
#include <libultraship/libultraship.h>
#include <ship/window/gui/GameOverlay.h>
#include <SDL2/SDL.h>

extern "C" {
#include "macros.h"
#include "regs.h"
#include "2s2h/framebuffer_effects.h"
}

#define CVAR_FX(name) "gArtistHub.Effects." name

// Pause blur strength: each whole step doubles the blur.
#define PAUSE_BLUR_WEAKEST 1.0f
#define PAUSE_BLUR_STRONGEST 5.0f
#define PAUSE_BLUR_DEFAULT 3.0f

namespace BenGui {
extern std::shared_ptr<BenMenu> mBenMenu;
}

namespace {

s32 sHudSnapshotFb = -1;
s32 sSkySnapshotFb = -1;
bool sSkyDrawn = false;

// 0 at the given hour, rising to 1 over `width` hours either side (smoothstep).
float HourWeight(float hours, float centre, float width) {
    float d = hours - centre;
    if (d < 0.0f) {
        d = -d;
    }
    float b = 1.0f - d / width;
    if (b < 0.0f) {
        b = 0.0f;
    }
    return b * b * (3.0f - 2.0f * b);
}

// The sun's direction in the world (the space CaptureSkyCamera works in: FB_CopyToFramebuffer loads an
// identity matrix, so the game's turning skybox is not part of it), fading out as it sets.
void SetSun(Fast::PostFxSettings& s, PlayState* play) {
    const Vec3f& sun = play->envCtx.sunPos;
    const float v[3] = { sun.x, sun.y, sun.z };
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    // In cutscenes the sun glides to its place, apart from its light.
    s.exactSunLight = l >= 1e-3f && !play->envCtx.sunDisabled && play->envCtx.lightMode == LIGHT_MODE_TIME &&
                      play->csCtx.state == CS_STATE_IDLE;
    const s8* rounded = play->envCtx.lightSettings.light1Dir;
    for (int i = 0; i < 3; i++) {
        s.sunLightRounded[i] = rounded[i];
        // Only when it really is the sun's: some places set their own light.
        s.exactSunLight = s.exactSunLight && fabsf(rounded[i] - v[i] / 25.0f) < 1.5f;
    }
    if (l < 1e-3f || play->envCtx.sunDisabled) {
        s.sunVisible = 0.0f;
        return;
    }
    const float to[3] = { v[0] / l, v[1] / l, v[2] / l };
    s.sunPath.Set(to);
    float t = (to[1] + 0.06f) / 0.10f;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    s.sunVisible = t * t * (3.0f - 2.0f * t);
}

float NightWeight(float hours) {
    float b = hours >= 12.0f ? (hours - 18.0f) / 1.5f : 1.0f - (hours - 4.5f) / 1.5f;
    b = b < 0.0f ? 0.0f : (b > 1.0f ? 1.0f : b);
    return b * b * (3.0f - 2.0f * b);
}

// Sky through the day, from midnight. Neighbouring keys blend smoothly; noon is the brightest.
struct SkyKey {
    float hour;
    float zenith[3];
    float horizon[3];
    float cloud[3];
    float cover;
};

const SkyKey kSkyKeys[] = {
    { 0.0f, { 0.05f, 0.06f, 0.18f }, { 0.12f, 0.14f, 0.32f }, { 0.12f, 0.12f, 0.24f }, 0.0f },   // night
    { 4.5f, { 0.05f, 0.06f, 0.18f }, { 0.12f, 0.14f, 0.32f }, { 0.12f, 0.12f, 0.24f }, 0.0f },   // night
    { 5.5f, { 0.16f, 0.15f, 0.36f }, { 0.50f, 0.36f, 0.52f }, { 0.62f, 0.48f, 0.62f }, 0.25f },  // first light
    { 6.5f, { 0.32f, 0.42f, 0.68f }, { 0.96f, 0.74f, 0.64f }, { 1.00f, 0.80f, 0.74f }, 0.40f },  // sunrise
    { 8.0f, { 0.28f, 0.52f, 0.86f }, { 0.70f, 0.83f, 0.94f }, { 0.96f, 0.96f, 0.98f }, 0.45f },  // morning
    { 12.0f, { 0.30f, 0.58f, 0.95f }, { 0.80f, 0.91f, 1.00f }, { 1.00f, 1.00f, 1.00f }, 0.45f }, // noon
    { 15.5f, { 0.27f, 0.50f, 0.86f }, { 0.70f, 0.82f, 0.94f }, { 0.97f, 0.96f, 0.95f }, 0.45f }, // afternoon
    { 17.0f, { 0.32f, 0.44f, 0.72f }, { 0.94f, 0.78f, 0.58f }, { 1.00f, 0.82f, 0.64f }, 0.40f }, // golden hour
    { 18.0f, { 0.34f, 0.27f, 0.50f }, { 0.84f, 0.56f, 0.48f }, { 0.92f, 0.62f, 0.58f }, 0.30f }, // sunset
    { 19.0f, { 0.13f, 0.12f, 0.31f }, { 0.38f, 0.28f, 0.46f }, { 0.42f, 0.32f, 0.48f }, 0.12f }, // dusk
    { 20.0f, { 0.05f, 0.06f, 0.18f }, { 0.12f, 0.14f, 0.32f }, { 0.12f, 0.12f, 0.24f }, 0.0f },  // night
    { 24.0f, { 0.05f, 0.06f, 0.18f }, { 0.12f, 0.14f, 0.32f }, { 0.12f, 0.12f, 0.24f }, 0.0f },
};

void Mix3(float* out, const float* a, const float* b, float t) {
    for (int i = 0; i < 3; i++) {
        out[i] = a[i] + (b[i] - a[i]) * t;
    }
}

void SetSkyForHour(Fast::PostFxSettings& s, float hours, float overcast) {
    const int n = sizeof(kSkyKeys) / sizeof(kSkyKeys[0]);
    int k = 0;
    while (k < n - 2 && hours >= kSkyKeys[k + 1].hour) {
        k++;
    }
    const SkyKey& a = kSkyKeys[k];
    const SkyKey& b = kSkyKeys[k + 1];
    float t = (hours - a.hour) / (b.hour - a.hour);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    t = t * t * (3.0f - 2.0f * t);
    Mix3(s.skyZenith, a.zenith, b.zenith, t);
    Mix3(s.skyHorizon, a.horizon, b.horizon, t);
    Mix3(s.cloudColor, a.cloud, b.cloud, t);
    s.cloudCover = a.cover + (b.cover - a.cover) * t;
    // Rain: grey, low and fully clouded over (keeping how dark the time of day is).
    if (overcast > 0.0f) {
        float* colours[3] = { s.skyZenith, s.skyHorizon, s.cloudColor };
        for (float* c : colours) {
            float lum = 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
            const float grey[3] = { lum * 0.85f, lum * 0.88f, lum * 0.95f };
            Mix3(c, c, grey, overcast * 0.8f);
        }
        float daylight = 1.0f - NightWeight(hours);
        s.cloudCover += (0.9f * daylight - s.cloudCover) * overcast;
    }
}

// Colour mixer bands, in hue order, with each band's centre hue (degrees) for the slider tracks.
const char* const kMixerColours[8] = { "Red", "Orange", "Yellow", "Green", "Aqua", "Blue", "Purple", "Magenta" };
const float kMixerHues[8] = { 0.0f, 30.0f, 60.0f, 120.0f, 180.0f, 240.0f, 270.0f, 300.0f };
#define MIXER_CVARS(prop)                                                                                    \
    {                                                                                                        \
        CVAR_FX("Mixer." prop ".Red"), CVAR_FX("Mixer." prop ".Orange"), CVAR_FX("Mixer." prop ".Yellow"),   \
            CVAR_FX("Mixer." prop ".Green"), CVAR_FX("Mixer." prop ".Aqua"), CVAR_FX("Mixer." prop ".Blue"), \
            CVAR_FX("Mixer." prop ".Purple"), CVAR_FX("Mixer." prop ".Magenta")                              \
    }
const char* const kMixerCVars[3][8] = { MIXER_CVARS("Hue"), MIXER_CVARS("Saturation"), MIXER_CVARS("Luminance") };
#undef MIXER_CVARS

const char* const kAdjustmentCVars[] = {
    CVAR_FX("Exposure"), CVAR_FX("Contrast"),    CVAR_FX("AdjustHighlights"), CVAR_FX("Shadows"),
    CVAR_FX("Whites"),   CVAR_FX("Blacks"),      CVAR_FX("Temperature"),      CVAR_FX("Tint"),
    CVAR_FX("Vibrance"), CVAR_FX("AdjustSaturation"),
};

// ---- Presets (named "looks" in the code) ----
// A preset is a base: optionally Casper's tuned colour grade, plus Light / Colour / Colour Mixer
// values. It never switches Bloom, Ambient Occlusion or Distance Haze: those stay separate.
// One preset is active at a time (scaled by Preset Strength); the menu sliders are the player's own
// tweaks, kept separately and added on top. Player presets are JSON files in the "presets" folder.
struct Look {
    std::string name;
    std::string description;
    bool builtIn = false;
    float grade = 0.0f;                           // how much of Casper's grade, 0..1
    std::unordered_map<std::string, float> values; // slider CVar -> value, in menu units
    std::string file;
};

const char* const kNoLook = "None";
const char* const kCaspersLook = "Casper's Preset";

// Every slider a look stores: Light and Colour, then the colour mixer.
std::vector<const char*> LookSliderCVars() {
    std::vector<const char*> cvars(std::begin(kAdjustmentCVars), std::end(kAdjustmentCVars));
    for (const auto& kind : kMixerCVars) {
        cvars.insert(cvars.end(), std::begin(kind), std::end(kind));
    }
    return cvars;
}

std::filesystem::path LooksFolder() {
    const std::filesystem::path folder = Ship::Context::GetPathRelativeToAppDirectory("presets", appShortName);
    // Earlier builds kept them in "looks": move that folder over once.
    const std::filesystem::path old = Ship::Context::GetPathRelativeToAppDirectory("looks", appShortName);
    std::error_code ec;
    if (!std::filesystem::exists(folder, ec) && std::filesystem::is_directory(old, ec)) {
        std::filesystem::rename(old, folder, ec);
    }
    return folder;
}

std::vector<Look>& Looks() {
    static std::vector<Look> sLooks;
    return sLooks;
}

void LoadLooks() {
    std::vector<Look>& looks = Looks();
    looks.clear();
    looks.push_back({ kNoLook, "No preset: only your own Light, Colour and Colour Mixer settings.", true, 0.0f });
    looks.push_back({ kCaspersLook,
                      "Casper's colour grade: richer colours, warm light at dusk and dawn, purple shadows at "
                      "night. Colour only: Bloom, Ambient Occlusion and Distance Haze are switched on "
                      "separately on the Effects page. Pairs well with Modern Sky, also there.",
                      true, 1.0f });
    std::error_code ec;
    if (!std::filesystem::is_directory(LooksFolder(), ec)) {
        return;
    }
    std::vector<Look> found;
    for (const auto& entry : std::filesystem::directory_iterator(LooksFolder(), ec)) {
        if (entry.path().extension() != ".json") {
            continue;
        }
        try {
            std::ifstream in(entry.path());
            nlohmann::json j = nlohmann::json::parse(in);
            Look look;
            look.name = j.value("name", entry.path().stem().string());
            look.grade = std::clamp(j.value("caspersGrade", 0.0f), 0.0f, 1.0f);
            look.description = look.grade > 0.0f ? "Your saved preset, built on Casper's Preset." : "Your saved preset.";
            look.file = entry.path().string();
            if (j.contains("values") && j["values"].is_object()) {
                for (const char* cvar : LookSliderCVars()) {
                    const std::string key = cvar + strlen(CVAR_FX(""));
                    if (j["values"].contains(key) && j["values"][key].is_number()) {
                        look.values[cvar] = j["values"][key].get<float>();
                    }
                }
            }
            if (look.name != kNoLook && look.name != kCaspersLook) {
                found.push_back(look);
            }
        } catch (...) {
            // A broken or hand-edited file is skipped rather than stopping the others loading.
        }
    }
    std::sort(found.begin(), found.end(), [](const Look& a, const Look& b) { return a.name < b.name; });
    looks.insert(looks.end(), found.begin(), found.end());
}

const Look& ActiveLook() {
    if (Looks().empty()) {
        LoadLooks();
    }
    const std::string name = CVarGetString(CVAR_FX("LookPreset"), kNoLook);
    for (const Look& look : Looks()) {
        if (look.name == name) {
            return look;
        }
    }
    return Looks()[0];
}

// Slider range, for clamping a look's value plus the tweak on top.
float SliderLimit(const char* cvar) {
    return strcmp(cvar, CVAR_FX("Exposure")) == 0 ? 3.0f : 100.0f;
}

// What a slider amounts to right now: the active look's value (times Look Strength) plus the tweak.
float Combined(const char* cvar) {
    const Look& look = ActiveLook();
    const float strength = CVarGetFloat(CVAR_FX("LookStrength"), 1.0f);
    const auto it = look.values.find(cvar);
    const float base = it != look.values.end() ? it->second * strength : 0.0f;
    const float limit = SliderLimit(cvar);
    return std::clamp(base + CVarGetFloat(cvar, 0.0f), -limit, limit);
}

// Turns a look name into a safe file name (letters, digits, spaces, - and _ kept).
std::string LookFileName(const std::string& name) {
    std::string file;
    for (char c : name) {
        file += (isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_') ? c : '_';
    }
    return file + ".json";
}

// Saves what is on screen as a look: the active look's grade and values (times its strength)
// with the tweaks added in. The new look becomes active and the tweaks return to 0, so nothing
// changes on screen.
bool SaveLook(const std::string& name) {
    if (name.empty() || name == kNoLook || name == kCaspersLook) {
        return false;
    }
    const Look& active = ActiveLook();
    nlohmann::json j;
    j["name"] = name;
    j["caspersGrade"] = active.grade * CVarGetFloat(CVAR_FX("LookStrength"), 1.0f);
    nlohmann::json values = nlohmann::json::object();
    for (const char* cvar : LookSliderCVars()) {
        const float v = Combined(cvar);
        if (v != 0.0f) {
            values[cvar + strlen(CVAR_FX(""))] = v;
        }
    }
    j["values"] = values;
    std::error_code ec;
    std::filesystem::create_directories(LooksFolder(), ec);
    std::ofstream out(LooksFolder() / LookFileName(name));
    if (!out) {
        return false;
    }
    out << j.dump(4);
    out.close();
    for (const char* cvar : LookSliderCVars()) {
        CVarClear(cvar);
    }
    CVarSetString(CVAR_FX("LookPreset"), name.c_str());
    CVarSetFloat(CVAR_FX("LookStrength"), 1.0f);
    CVarSave();
    LoadLooks();
    return true;
}

void DeleteLook(const std::string& name) {
    for (const Look& look : Looks()) {
        if (look.name == name && !look.builtIn) {
            std::error_code ec;
            std::filesystem::remove(look.file, ec);
        }
    }
    CVarSetString(CVAR_FX("LookPreset"), kNoLook);
    CVarSave();
    LoadLooks();
}

void ReadSettings(Fast::PostFxSettings& s) {
    const Fast::PostFxSettings d; // defaults
    s.bloom = CVarGetInteger(CVAR_FX("Bloom"), d.bloom);
    s.bloomStrength = CVarGetFloat(CVAR_FX("BloomStrength"), d.bloomStrength);
    s.bloomThreshold = CVarGetFloat(CVAR_FX("BloomThreshold"), d.bloomThreshold);
    s.bloomRadius = CVarGetFloat(CVAR_FX("BloomRadius"), d.bloomRadius);
    s.ambientOcclusion = CVarGetInteger(CVAR_FX("AmbientOcclusion"), 0);
    s.aoStrength = CVarGetFloat(CVAR_FX("AOStrength"), d.aoStrength);
    s.aoRadius = CVarGetFloat(CVAR_FX("AORadius"), d.aoRadius);
    s.haze = CVarGetInteger(CVAR_FX("Haze"), d.haze);
    s.water = CVarGetInteger(CVAR_WATER(""), 0);
    s.hazeAmount = CVarGetFloat(CVAR_FX("HazeAmount"), d.hazeAmount);
    s.hazeDistance = CVarGetFloat(CVAR_FX("HazeDistance"), d.hazeDistance);
    s.hazeStart = CVarGetFloat(CVAR_FX("HazeStart"), d.hazeStart);
    s.godlight = CVarGetInteger(CVAR_FX("Godlight"), 0);
    s.godlightStrength = CVarGetFloat(CVAR_FX("GodlightStrength"), d.godlightStrength);
    s.godlightLength = CVarGetFloat(CVAR_FX("GodlightLength"), d.godlightLength);
    s.shadowStrength = CVarGetFloat(CVAR_FX("CastShadowStrength"), d.shadowStrength);

    // The active look's share of Casper's tuned grade, scaled as a whole by Look Strength.
    const float look = ActiveLook().grade * CVarGetFloat(CVAR_FX("LookStrength"), 1.0f);
    s.grading = look > 0.0f;
    s.modernSky = CVarGetInteger(CVAR_FX("ModernSky"), 0);
    s.saturation = 1.0f + (d.saturation - 1.0f) * look;
    s.warmth = d.warmth * look;
    s.vignette = d.vignette * look;
    s.highlights = d.highlights * look;
    s.selectiveColor = d.selectiveColor * look;
    s.yellowShift = d.yellowShift;
    s.yellowDesaturate = d.yellowDesaturate;
    s.redBoost = d.redBoost;
    s.goldenHour = look; // weighted by the clock below
    s.night = look;

    // Lightroom-style adjustments (menu values -100..100, exposure in stops): the active look's
    // values plus the player's tweaks.
    s.exposure = Combined(CVAR_FX("Exposure"));
    s.contrast = Combined(CVAR_FX("Contrast")) / 100.0f;
    s.highlightsAdjust = Combined(CVAR_FX("AdjustHighlights")) / 100.0f;
    s.shadows = Combined(CVAR_FX("Shadows")) / 100.0f;
    s.whites = Combined(CVAR_FX("Whites")) / 100.0f;
    s.blacks = Combined(CVAR_FX("Blacks")) / 100.0f;
    s.temperature = Combined(CVAR_FX("Temperature")) / 100.0f;
    s.tint = Combined(CVAR_FX("Tint")) / 100.0f;
    s.vibrance = Combined(CVAR_FX("Vibrance")) / 100.0f;
    s.saturationAdjust = Combined(CVAR_FX("AdjustSaturation")) / 100.0f;
    // Like a photo editor: no switch, the adjustments apply as soon as one moves off 0.
    s.adjust = s.exposure != 0.0f || s.contrast != 0.0f || s.highlightsAdjust != 0.0f || s.shadows != 0.0f ||
               s.whites != 0.0f || s.blacks != 0.0f || s.temperature != 0.0f || s.tint != 0.0f ||
               s.vibrance != 0.0f || s.saturationAdjust != 0.0f;
    for (int i = 0; i < 8; i++) {
        s.mixHue[i] = Combined(kMixerCVars[0][i]) / 100.0f;
        s.mixSaturation[i] = Combined(kMixerCVars[1][i]) / 100.0f;
        s.mixLuminance[i] = Combined(kMixerCVars[2][i]) / 100.0f;
        s.adjust = s.adjust || s.mixHue[i] != 0.0f || s.mixSaturation[i] != 0.0f || s.mixLuminance[i] != 0.0f;
    }
}

void ReadShading(Fast::ShadingSettings& s) {
    const Fast::ShadingSettings d; // defaults
    s.cel = CVarGetInteger(CVAR_FX("CelShading"), 0);
    s.celScenery = CVarGetInteger(CVAR_FX("CelScenery"), 0);
    s.edge = CVarGetFloat(CVAR_FX("CelEdge"), d.edge);
    s.softness = CVarGetFloat(CVAR_FX("CelSoftness"), d.softness);
    s.shadow = CVarGetFloat(CVAR_FX("CelShadow"), d.shadow);
    s.rim = CVarGetFloat(CVAR_FX("CelRim"), d.rim);
    s.materials = CVarGetInteger(CVAR_FX("Materials"), 1);
    s.shine = CVarGetFloat(CVAR_FX("Shine"), d.shine);
}

} // namespace

extern "C" void ArtistHubEffects_OnWorldDrawn(PlayState* play) {
    OPEN_DISPS(play->state.gfxCtx);
    gDPSunShadows(POLY_OPA_DISP++, G_SUNSHADOWS_VIEW_OFF);
    gDPSunShadows(POLY_XLU_DISP++, G_SUNSHADOWS_VIEW_OFF);
    CLOSE_DISPS(play->state.gfxCtx);
    Fast::PostFxSettings& s = Fast::GetPostFxSettings();
    ReadSettings(s);
    ReadShading(Fast::GetShadingSettings());
    s.worldFrame++;
    s.active = true;
    s.freezeDepth = R_PAUSE_BG_PRERENDER_STATE == PAUSE_BG_PRERENDER_PROCESS ||
                    R_PAUSE_BG_PRERENDER_STATE == PAUSE_BG_PRERENDER_READY;
    s.pauseBlurFb = CVarGetInteger(CVAR_FX("PauseBlur"), 1) ? gPauseFrameBuffer : -1;
    s.pauseBlurStrength = CVarGetFloat(CVAR_FX("PauseBlurStrength"), PAUSE_BLUR_DEFAULT);

    float hours = (float)gSaveContext.save.time * (24.0f / 65536.0f);
    float golden = HourWeight(hours, 17.5f, 1.5f);
    float dawn = HourWeight(hours, 6.5f, 1.25f);
    s.skyAmount = s.modernSky ? 1.0f : 0.0f;
    s.goldenHour *= golden > dawn ? golden : dawn;
    s.night *= NightWeight(hours);

    // Overcast eases in and out over a couple of seconds when rain starts or stops.
    static float sOvercast = 0.0f;
    float rain = play->envCtx.precipitation[PRECIP_RAIN_CUR] != 0 ? 1.0f : 0.0f;
    sOvercast += (rain - sOvercast) * 0.02f;
    SetSkyForHour(s, hours, sOvercast);
    s.starsVisible = NightWeight(hours) * (1.0f - sOvercast);
    SetSun(s, play);
    s.godlightWeather = 1.0f - sOvercast;

    // While paused the world on screen is the saved last frame, so its sky snapshot still matches.
    if (!s.freezeDepth) {
        s.skySnapshotFb = sSkyDrawn ? sSkySnapshotFb : -1;
    }
    sSkyDrawn = false;

    s.hudSnapshotFb = -1;
    if (!s.Any() || gSaveContext.gameMode != GAMEMODE_NORMAL) {
        return;
    }
    if (sHudSnapshotFb == -1) {
        sHudSnapshotFb = gfx_create_framebuffer(SCREEN_WIDTH, SCREEN_HEIGHT, SCREEN_WIDTH, SCREEN_HEIGHT, true,
                                                false);
    }
    // The pause menu draws into the opaque list, so while paused the snapshot is taken there,
    // right after the saved world picture and before the menu.
    OPEN_DISPS(play->state.gfxCtx);
    if (s.freezeDepth) {
        Gfx* gfx = POLY_OPA_DISP;
        FB_CopyToFramebuffer(&gfx, 0, sHudSnapshotFb, false, NULL);
        POLY_OPA_DISP = gfx;
    } else {
        Gfx* gfx = OVERLAY_DISP;
        FB_CopyToFramebuffer(&gfx, 0, sHudSnapshotFb, false, NULL);
        OVERLAY_DISP = gfx;
    }
    CLOSE_DISPS(play->state.gfxCtx);
    s.hudSnapshotFb = sHudSnapshotFb;
}

// Godlight's shadows: 1 when the world under the light being drawn now gets them, 0 when it doesn't.
static float sCastShadows = 0.0f;

static float Luminance(const float c[3]) {
    return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
}

// Whether the sun and moon light the area. Elsewhere only characters and objects cast shadows, or the ceiling would
// darken everything.
static bool IsOutdoors(PlayState* play) {
    switch (play->sceneId) {
        case SCENE_SOUGEN: // the field on the moon: always the same light
            return true;
        case SCENE_INISIE_N: // Stone Tower Temple: mostly roofed, but lit by the time of day
        case SCENE_INISIE_R:
        case SCENE_CASTLE:
            return false;
        default:
            return play->skyboxId != SKYBOX_NONE && !play->envCtx.sunDisabled &&
                   play->envCtx.lightMode == LIGHT_MODE_TIME && play->roomCtx.curRoom.type != ROOM_TYPE_INDOORS;
    }
}

extern "C" int ArtistHubEffects_SkyColors(PlayState* play, float zenith[3], float horizon[3]) {
    if (!IsOutdoors(play)) {
        return 0;
    }
    Fast::PostFxSettings sky;
    SetSkyForHour(sky, gSaveContext.save.time * (24.0f / 65536.0f),
                  play->envCtx.precipitation[PRECIP_RAIN_CUR] != 0 ? 1.0f : 0.0f);
    for (int c = 0; c < 3; c++) {
        zenith[c] = sky.skyZenith[c];
        horizon[c] = sky.skyHorizon[c];
    }
    return 1;
}

// The lamp, torch or fire that lights the player the most.
static void FindLamp(PlayState* play, Fast::ShadowLamp& lamp) {
    lamp.strength = 0.0f;
    const Player* player = GET_PLAYER(play);
    if (player == nullptr) {
        return;
    }
    const Vec3f& at = player->actor.world.pos;
    const float middle = at.y + 30.0f;
    float best = 0.0f, second = 0.0f;
    for (const LightNode* node = play->lightCtx.listHead; node != nullptr; node = node->next) {
        if (node->info == nullptr || node->info->type == LIGHT_DIRECTIONAL) {
            continue;
        }
        const LightPoint& light = node->info->params.point;
        const float dx = light.x - at.x, dy = light.y - middle, dz = light.z - at.z;
        const float far2 = (dx * dx + dy * dy + dz * dz) / fmaxf((float)light.radius * light.radius, 1.0f);
        const float distance = sqrtf(dx * dx + dy * dy + dz * dz);
        // Tatl flutters around Link, and a burning stick is in his hand: their shadows would jump about.
        const float held = (distance - 45.0f) / 40.0f;
        const Actor* tatl = player->tatlActor;
        const bool isTatl = tatl != nullptr && fabsf(tatl->world.pos.x - light.x) < 30.0f &&
                            fabsf(tatl->world.pos.y - light.y) < 30.0f && fabsf(tatl->world.pos.z - light.z) < 30.0f;
        if (far2 >= 1.0f || held <= 0.0f || isTatl) {
            continue;
        }
        const float color[3] = { light.color[0] / 255.0f, light.color[1] / 255.0f, light.color[2] / 255.0f };
        const float score = Luminance(color) * (1.0f - far2) * fminf(held, 1.0f);
        if (score > best) {
            second = best;
            best = score;
            const float pos[3] = { (float)light.x, (float)light.y, (float)light.z };
            for (int c = 0; c < 3; c++) {
                lamp.pos[c] = pos[c];
                lamp.color[c] = color[c];
            }
            lamp.radius = light.radius;
        } else if (score > second) {
            second = score;
        }
    }
    if (best <= 0.0f) {
        return;
    }
    // Fades in and out, also while another lamp takes over.
    lamp.strength = fminf(best / 0.1f, 1.0f) * fminf((best - second) / (0.2f * best), 1.0f);
    lamp.target[0] = at.x;
    lamp.target[1] = middle;
    lamp.target[2] = at.z;
}

extern "C" void ArtistHubEffects_LightDirection(const LightParams* light, float to[3]) {
    const Fast::PostFxSettings& s = Fast::GetPostFxSettings();
    const s8 dir[3] = { light->dir.x, light->dir.y, light->dir.z };
    const s8* sun = s.sunLightRounded;
    const bool isSun = dir[0] == sun[0] && dir[1] == sun[1] && dir[2] == sun[2];
    const bool isMoon = dir[0] == -sun[0] && dir[1] == -sun[1] && dir[2] == -sun[2];
    const Vec3f& exact = gPlayState->envCtx.sunPos;
    if (s.exactSunLight && (isSun || isMoon)) {
        const float way = isSun ? 1.0f : -1.0f;
        to[0] = exact.x * way;
        to[1] = exact.y * way;
        to[2] = exact.z * way;
    } else {
        for (int c = 0; c < 3; c++) {
            to[c] = dir[c];
        }
    }
    const float length = fmaxf(sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]), 0.001f);
    for (int c = 0; c < 3; c++) {
        to[c] /= length;
    }
}

extern "C" void ArtistHubEffects_BeginWorld(PlayState* play) {
    // Artist views change how the world is drawn from here until ArtistHubEffects_OnWorldDrawn.
    Fast::GetShadingSettings().view = CVarGetInteger("gArtistHub.View", 0);
    OPEN_DISPS(play->state.gfxCtx);
    gDPSunShadows(POLY_OPA_DISP++, G_SUNSHADOWS_VIEW_ON);
    gDPSunShadows(POLY_XLU_DISP++, G_SUNSHADOWS_VIEW_ON);
    CLOSE_DISPS(play->state.gfxCtx);

    Fast::PostFxSettings& s = Fast::GetPostFxSettings();
    sCastShadows = 0.0f;
    Fast::GetShadingSettings().tellLight = false;
    Fast::GetShadingSettings().unpaintShadows = 0.0f;
    if (!s.active || !CVarGetInteger(CVAR_FX("Godlight"), 0) || gSaveContext.gameMode != GAMEMODE_NORMAL ||
        CVarGetInteger(CVAR_MSAA_VALUE, 1) > 1) {
        return;
    }

    // The stronger of the scene's two lights: outdoors the sun and the moon, which shine from opposite sides.
    const LightParams* lights[2] = { &play->envCtx.dirLight1.params, &play->envCtx.dirLight2.params };
    float color[2][3], level[2];
    for (int i = 0; i < 2; i++) {
        for (int c = 0; c < 3; c++) {
            color[i][c] = lights[i]->dir.color[c] / 255.0f;
        }
        level[i] = Luminance(color[i]);
    }
    const int key = level[1] > level[0];
    const bool outdoors = IsOutdoors(play);
    float to[3] = { (float)lights[key]->dir.x, (float)lights[key]->dir.y, (float)lights[key]->dir.z };
    const s8* sun = s.sunLightRounded;
    if (s.exactSunLight && fabsf(to[0] - sun[0]) + fabsf(to[1] - sun[1]) + fabsf(to[2] - sun[2]) < 4.0f) {
        memcpy(to, &play->envCtx.sunPos, sizeof(to));
    } else if (s.exactSunLight && fabsf(to[0] + sun[0]) + fabsf(to[1] + sun[1]) + fabsf(to[2] + sun[2]) < 4.0f) {
        to[0] = -play->envCtx.sunPos.x;
        to[1] = -play->envCtx.sunPos.y;
        to[2] = -play->envCtx.sunPos.z;
    }
    float length = sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
    if (length < 1.0f || (!outdoors && level[key] < 0.1f)) {
        to[0] = to[2] = 0.0f;
        to[1] = length = 1.0f;
    }
    // Never so low that shadows have no end.
    const float lowest = outdoors ? 0.25f : 0.6f;
    for (float& c : to) {
        c /= length;
    }
    if (to[1] < lowest) {
        const float flat = sqrtf(to[0] * to[0] + to[2] * to[2]);
        const float shrink = flat > 1e-4f ? sqrtf(1.0f - lowest * lowest) / flat : 0.0f;
        to[0] *= shrink;
        to[2] *= shrink;
        to[1] = flat > 1e-4f ? lowest : 1.0f;
    }
    s.lightPath.Set(to);
    for (int c = 0; c < 3; c++) {
        s.lightColor[c] = color[key][c];
        s.shadeColor[c] = play->lightCtx.ambientColor[c] / 255.0f + color[1 - key][c] * 0.6f;
        if (Fast::GetShadingSettings().cel) {
            // As the cel shading does it (celShade in the default shader).
            s.shadeColor[c] = play->lightCtx.ambientColor[c] / 255.0f * (1.0f - Fast::GetShadingSettings().shadow) +
                              color[1 - key][c] * 0.45f;
        }
        if (!outdoors) {
            // Rooms are mostly lit from all around; their shadows still have to be seen.
            s.lightColor[c] = fmaxf(s.lightColor[c], s.shadeColor[c] * 0.7f);
        }
    }
    float contrast = 1.0f;
    if (outdoors) {
        // Both lights equally strong (dawn, dusk): no shadows while the main one changes sides.
        const float share = level[0] / fmaxf(level[0] + level[1], 0.001f);
        float t = (fabsf(2.0f * share - 1.0f) - 0.02f) / 0.33f;
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        contrast = t * t * (3.0f - 2.0f * t) * (0.25f + 0.75f * s.godlightWeather);
    }
    s.shadowContrast = contrast;
    // Level ground is fully lit, also when the light is low.
    Fast::GetShadingSettings().evenLight = fmaxf(to[1], 0.5f);
    s.shadowEvenLight = Fast::GetShadingSettings().cel ? 0.9f : fmaxf(to[1], 0.5f);
    s.shadowLevel = 1.0f;
    if (outdoors && !Fast::GetShadingSettings().cel) {
        float ground[3], full[3], way[2][3];
        ArtistHubEffects_LightDirection(lights[0], way[0]);
        ArtistHubEffects_LightDirection(lights[1], way[1]);
        for (int c = 0; c < 3; c++) {
            const float ambient = play->lightCtx.ambientColor[c] / 255.0f;
            ground[c] = ambient;
            for (int i = 0; i < 2; i++) {
                ground[c] += color[i][c] * fmaxf(way[i][1], 0.0f);
            }
            ground[c] = fminf(ground[c], 1.0f);
            full[c] = fminf(ambient + color[key][c] * s.shadowEvenLight, 1.0f);
        }
        s.shadowLevel = fminf(Luminance(ground) / fmaxf(Luminance(full), 0.001f), 1.0f);
    }
    s.lightBeams = outdoors;
    FindLamp(play, s.lamp);
    sCastShadows = contrast;
    Fast::GetShadingSettings().tellLight = true;
    Fast::GetShadingSettings().unpaintShadows = outdoors ? 1.0f - ArtistHubEffects_FakeShadows() : 0.0f;

    OPEN_DISPS(play->state.gfxCtx);
    gDPSunShadows(POLY_OPA_DISP++, outdoors ? G_SUNSHADOWS_COLLECT : G_SUNSHADOWS_COLLECT_OBJECTS);
    // See-through things are drawn after everything solid, so this comes right in between.
    gDPSunShadows(POLY_XLU_DISP++, G_SUNSHADOWS_DRAW);
    CLOSE_DISPS(play->state.gfxCtx);
}

// How much of the game's own round shadows under characters is left.
extern "C" float ArtistHubEffects_FakeShadows(void) {
    const float strength = Fast::GetPostFxSettings().shadowStrength;
    return 1.0f - sCastShadows * (strength > 0.3f ? 1.0f : strength / 0.3f);
}

extern "C" int ArtistHubEffects_DrawsSky(void) {
    const Fast::PostFxSettings& s = Fast::GetPostFxSettings();
    return (sSkyDrawn || s.skySnapshotFb >= 0) && s.Any() && s.modernSky && s.skyAmount > 0.0f && s.haveCamera;
}

extern "C" void ArtistHubEffects_OnSkyDrawn(PlayState* play) {
    const Fast::PostFxSettings& s = Fast::GetPostFxSettings();
    if (!s.Any() || !(s.modernSky || s.godlight) || gSaveContext.gameMode != GAMEMODE_NORMAL) {
        return;
    }
    if (sSkySnapshotFb == -1) {
        sSkySnapshotFb = gfx_create_framebuffer(SCREEN_WIDTH, SCREEN_HEIGHT, SCREEN_WIDTH, SCREEN_HEIGHT, true,
                                                false);
    }
    OPEN_DISPS(play->state.gfxCtx);
    Gfx* gfx = POLY_OPA_DISP;
    FB_CopyToFramebuffer(&gfx, 0, sSkySnapshotFb, false, NULL);
    if (s.modernSky) {
        // The copy command put the modern sky in the framebuffer: draw it over the game's, so smoke,
        // leaves and glare drawn from here on are see-through to the right sky.
        FB_DrawFromFramebuffer(&gfx, sSkySnapshotFb, 255);
    }
    POLY_OPA_DISP = gfx;
    CLOSE_DISPS(play->state.gfxCtx);
    sSkyDrawn = true;
}

namespace {

using namespace UIWidgets;

// A section's title, in the line above it. A gap keeps it apart from the section before; at the top of
// a column it needs none.
void SectionTitle(WidgetPath& path, const char* title) {
    BenGui::mBenMenu->AddWidget(path, title, WIDGET_SEPARATOR_TEXT).PreFunc([](WidgetInfo& info) {
        if (ImGui::GetCursorPosY() > ImGui::GetStyle().WindowPadding.y + 1.0f) {
            ImGui::Dummy(ImVec2(0.0f, ImGui::GetFontSize() * 1.2f));
        }
    });
}

// A section's on/off switch. The section's title names it, so it has no label of its own.
void Checkbox(WidgetPath& path, const char* label, const char* cvar, const char* tooltip, bool on = false) {
    BenGui::mBenMenu->AddWidget(path, label, WIDGET_CVAR_CHECKBOX)
        .CVar(cvar)
        .Options(CheckboxOptions().Switch().LabelPosition(LabelPosition::None).Tooltip(tooltip).DefaultValue(on));
}

// Each section setting's CVar -> its section switch's CVar and the "turn it on" tooltip.
std::unordered_map<std::string, std::pair<const char*, const char*>>& SectionSwitches() {
    static std::unordered_map<std::string, std::pair<const char*, const char*>> sSwitches;
    return sSwitches;
}

// A setting of the section headed by the switch `switchCvar`: greyed out while the switch is off,
// with `offTooltip` saying why.
WidgetInfo& Slider(WidgetPath& path, const char* label, const char* cvar, float min, float max, float def,
                   const char* tooltip, const char* switchCvar = nullptr, const char* offTooltip = nullptr) {
    auto& widget = BenGui::mBenMenu->AddWidget(path, label, WIDGET_CVAR_SLIDER_FLOAT)
                       .CVar(cvar)
                       .Options(FloatSliderOptions()
                                    .Min(min)
                                    .Max(max)
                                    .DefaultValue(def)
                                    .Step(0.01f)
                                    .Format("%.2f")
                                    .Tooltip(tooltip));
    if (switchCvar != nullptr) {
        SectionSwitches()[cvar] = { switchCvar, offTooltip };
        widget.PreFunc([](WidgetInfo& info) {
            const auto& [switchCvar, offTooltip] = SectionSwitches().at(info.cVar);
            if (!CVarGetInteger(switchCvar, strcmp(switchCvar, CVAR_PAINTED_GRASS) == 0)) { // the grass is on unless turned off
                info.options->disabled = true;
                info.options->disabledTooltip = offTooltip;
            }
        });
    }
    return widget;
}

// Like Slider, for settings with whole numbers.
void WholeSlider(WidgetPath& path, const char* label, const char* cvar, float min, float max, float def,
                 const char* format, const char* tooltip, const char* switchCvar, const char* offTooltip) {
    auto& widget = Slider(path, label, cvar, min, max, def, tooltip, switchCvar, offTooltip);
    std::static_pointer_cast<FloatSliderOptions>(widget.options)->Step(1.0f).Format(format);
}

// A -100..100 photo adjustment whose track shows what it does.
WidgetInfo& Adjustment(WidgetPath& path, const char* label, const char* cvar, const char* tooltip,
                       std::vector<ImVec4> gradient) {
    return BenGui::mBenMenu->AddWidget(path, label, WIDGET_CVAR_SLIDER_FLOAT)
        .CVar(cvar)
        .Options(FloatSliderOptions()
                     .Min(-100.0f)
                     .Max(100.0f)
                     .DefaultValue(0.0f)
                     .Step(1.0f)
                     .Format("%.0f")
                     .Tooltip(tooltip)
                     .Gradient(std::move(gradient)));
}

ImVec4 Hsv(float degrees, float s, float v) {
    float r, g, b;
    ImGui::ColorConvertHSVtoRGB(std::fmod(degrees + 360.0f, 360.0f) / 360.0f, s, v, r, g, b);
    return ImVec4(r, g, b, 1.0f);
}

ImVec4 Grey(float v) {
    return ImVec4(v, v, v, 1.0f);
}

// Grey fading into the full colour spectrum, left to right (saturation and vibrance).
std::vector<ImVec4> GreyToSpectrum() {
    std::vector<ImVec4> stops;
    for (int k = 0; k <= 12; k++) {
        const float f = k / 12.0f;
        stops.push_back(Hsv(k * 30.0f, 0.85f * std::sqrt(f), 0.62f + 0.30f * f));
    }
    return stops;
}

// Hues from `from` to `to` degrees, smooth enough to read as one sweep.
std::vector<ImVec4> HueSweep(float from, float to) {
    std::vector<ImVec4> stops;
    for (int k = 0; k <= 8; k++) {
        stops.push_back(Hsv(from + (to - from) * k / 8.0f, 0.80f, 0.95f));
    }
    return stops;
}

// Track colours shared by the light sliders: dark to light.
const std::vector<ImVec4> kDarkToLight = { Grey(0.06f), Grey(0.50f), Grey(0.95f) };

// Each mixer slider's CVar -> its setting (0 hue, 1 saturation, 2 luminance) and colour band,
// so only the sliders of the chosen view show.
std::unordered_map<std::string, std::pair<int, int>>& MixerSliders() {
    static std::unordered_map<std::string, std::pair<int, int>> sSliders;
    return sSliders;
}

// Views, like Lightroom's: one colour's three settings, or one setting for all eight colours.
enum MixerView { MIXER_VIEW_COLOUR, MIXER_VIEW_HUE, MIXER_VIEW_SATURATION, MIXER_VIEW_LUMINANCE };
const std::unordered_map<int32_t, const char*> kMixerModes = {
    { MIXER_VIEW_COLOUR, "Colour" },
    { MIXER_VIEW_HUE, "Hue" },
    { MIXER_VIEW_SATURATION, "Saturation" },
    { MIXER_VIEW_LUMINANCE, "Luminance" },
};

// A label with its dropdown beside it, or below it when there isn't room for both.
static void LabelForDropdown(const char* label) {
    const float em = ImGui::GetFontSize();
    ImGui::AlignTextToFramePadding();
    const bool beside =
        ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(label).x - ImGui::GetStyle().ItemSpacing.x >= em * 9.0f;
    ImGui::TextUnformatted(label);
    if (beside) {
        ImGui::SameLine();
    }
}

// A dropdown of this width with its name in front. Its choices are numbered from 0.
static void AlbumCombo(const char* label, const char* cvar, std::initializer_list<const char*> choices, float width,
                       const char* tooltip) {
    const int chosen = std::clamp(CVarGetInteger(cvar, 0), 0, (int)choices.size() - 1);
    const float from = ImGui::GetCursorPosX();
    ImGui::PushID(cvar);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(from + width - ImGui::GetCursorPosX());
    UIWidgets::KeepPopupInWindow();
    if (ImGui::BeginCombo("##choice", choices.begin()[chosen])) {
        for (int i = 0; i < (int)choices.size(); i++) {
            if (ImGui::Selectable(choices.begin()[i], i == chosen)) {
                CVarSetInteger(cvar, i);
                Ship::Context::GetRawInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
            }
            if (i == chosen) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered() || ImGui::IsItemFocused()) {
        UIWidgets::ShowTooltip(tooltip);
    }
    ImGui::PopID();
}

// Two rows as wide as the pictures below: what's shown, and the folders. Side by side wherever the text has room.
static void DrawAlbumBar(WidgetInfo& info) {
    const float gap = ImGui::GetFontSize() * 0.5f, room = ImGui::GetContentRegionAvail().x;
    const float half = std::floor((room - gap) * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    UIWidgets::PushStyleCombobox(THEME_COLOR);
    auto needs = [&](const char* label, const char* longest) {
        return ImGui::CalcTextSize(label).x + gap + ImGui::CalcTextSize(longest).x +
               ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetFrameHeight();
    };
    // Equal halves, unless the second one needs a bit more.
    const float first = std::min(half, std::floor(room - gap - needs("Sort", "Newest First")));
    const bool beside = first >= needs("Show", "Photos");
    AlbumCombo("Show", CVAR_ALBUM_SHOW, { "All", "Photos", "Videos" }, beside ? first : room, "What the album shows.");
    if (beside) {
        ImGui::SameLine();
    }
    AlbumCombo("Sort", CVAR_ALBUM_SORT, { "Newest First", "Oldest First" }, beside ? room - gap - first : room,
               "By the date they were made.");
    UIWidgets::PopStyleCombobox();

    const char* const photos = "Open Photos Folder";
    const char* const videos = "Open Videos Folder";
    auto options = [&](bool fits, const char* tooltip) {
        return ButtonOptions().Color(THEME_COLOR).Size(ImVec2(fits ? half : room, 0.0f)).Tooltip(tooltip);
    };
    const bool fits = half >= ImGui::CalcTextSize(photos).x + ButtonOptions().padding.x * 2.0f;
    if (UIWidgets::Button(photos, options(fits, "Photos are saved in the photos folder next to the game, at your "
                                                "screen's resolution."))) {
        PhotoAlbum::OpenFolder();
    }
    if (fits) {
        ImGui::SameLine();
    }
    if (UIWidgets::Button(videos, options(fits, "Videos are saved in the videos folder next to the game, as MP4 at your "
                                                "screen's resolution, 60 pictures a second, without sound."))) {
        PhotoAlbum::OpenPath(VideoRecorder::Folder());
    }
    ImGui::PopStyleVar();
}

// Look picker: None, Casper's Look, then the player's saved looks.
void DrawLookPicker(WidgetInfo& info) {
    const Look& active = ActiveLook();
    LabelForDropdown("Preset");
    UIWidgets::PushStyleCombobox(THEME_COLOR);
    ImGui::SetNextItemWidth(-FLT_MIN);
    UIWidgets::KeepPopupInWindow();
    if (ImGui::BeginCombo("##LookPicker", active.name.c_str())) {
        for (const Look& look : Looks()) {
            const bool chosen = look.name == active.name;
            if (ImGui::Selectable(look.name.c_str(), chosen)) {
                CVarSetString(CVAR_FX("LookPreset"), look.name.c_str());
                CVarSave();
            }
            if (ImGui::IsItemHovered()) {
                UIWidgets::ShowTooltip(look.description);
            }
            if (chosen) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    UIWidgets::PopStyleCombobox();
    if (ImGui::IsItemHovered()) {
        UIWidgets::ShowTooltip(active.description +
                               "\n\nYour Light, Colour and Colour Mixer sliders add on top of the preset.");
    }
}

// Save the current picture as a look (name box + Save), and delete the active look if it's the
// player's own.
void DrawLookSaving(WidgetInfo& info) {
    static char sName[48] = "";
    const ImGuiStyle& style = ImGui::GetStyle();
    const char* saveLabel = "Save Preset";
    const float saveW = ImGui::CalcTextSize(saveLabel).x + 20.0f;
    UIWidgets::PushStyleInput(THEME_COLOR);
    // Name and button side by side, or one above the other when the name would get too little room.
    const float nameW = ImGui::GetContentRegionAvail().x - saveW - style.ItemSpacing.x;
    const bool beside = nameW >= ImGui::GetFontSize() * 8.0f;
    ImGui::SetNextItemWidth(beside ? nameW : -FLT_MIN);
    ImGui::InputTextWithHint("##LookName", "Name your preset", sName, sizeof(sName));
    UIWidgets::PopStyleInput();
    std::string name = sName;
    name.erase(0, name.find_first_not_of(' '));
    name.erase(name.find_last_not_of(' ') + 1);
    const bool reserved = name == kNoLook || name == kCaspersLook;
    if (beside) {
        ImGui::SameLine();
    }
    UIWidgets::ButtonOptions saveOptions = UIWidgets::ButtonOptions().Size(UIWidgets::Sizes::Inline).Color(THEME_COLOR);
    saveOptions.disabled = name.empty() || reserved;
    saveOptions.disabledTooltip = reserved ? "That name belongs to a built-in preset." : "Type a name for your preset first.";
    saveOptions.tooltip = "Saves what you see now (the preset plus your slider changes) as a new preset and switches "
                          "to it. Saving with the name of one of your presets replaces it.";
    if (UIWidgets::Button(saveLabel, saveOptions) && SaveLook(name)) {
        sName[0] = '\0';
    }

    const Look& active = ActiveLook();
    if (!active.builtIn) {
        static std::string sDeleteLabel;
        const float letters = (ImGui::GetContentRegionAvail().x - 20.0f) / std::max(ImGui::CalcTextSize("0").x, 1.0f);
        sDeleteLabel = UIWidgets::WrappedText("Delete \"" + active.name + "\"", (unsigned int)std::max(letters, 4.0f));
        UIWidgets::ButtonOptions deleteOptions =
            UIWidgets::ButtonOptions().Color(UIWidgets::Colors::Red).Tooltip("Deletes this preset's file.");
        if (UIWidgets::Button(sDeleteLabel.c_str(), deleteOptions)) {
            static std::string sToDelete;
            sToDelete = active.name;
            BenGui::RegisterPopup("Delete Preset", "Delete the preset \"" + sToDelete + "\"? This can't be undone.",
                                  "Delete", "Cancel", []() { DeleteLook(sToDelete); }, nullptr, true);
        }
    }
}

// Row of 8 colour dots choosing the colour shown in the Colour view. The chosen dot is filled
// with a light ring around it (the others are outlines), so the choice doesn't rely on colour.
void DrawMixerColourDots(WidgetInfo& info) {
    if (CVarGetInteger(CVAR_FX("MixerMode"), MIXER_VIEW_COLOUR) != MIXER_VIEW_COLOUR) {
        return;
    }
    const int chosen = CVarGetInteger(CVAR_FX("MixerColour"), 0);
    const float avail = ImGui::GetContentRegionAvail().x;
    const float size = std::clamp((avail - 4.0f * 7.0f) / 8.0f, 24.0f, std::max(ImGui::GetFrameHeight(), 24.0f));
    const float gap = ImMax((avail - size * 8.0f) / 7.0f, 4.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < 8; i++) {
        if (i > 0) {
            ImGui::SameLine(0.0f, gap);
        }
        ImGui::PushID(i);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton(kMixerColours[i], ImVec2(size, size))) {
            CVarSetInteger(CVAR_FX("MixerColour"), i);
            CVarSave();
        }
        const bool hovered = ImGui::IsItemHovered();
        if (hovered) {
            UIWidgets::ShowTooltip(kMixerColours[i]);
        }
        const ImVec2 c(p.x + size * 0.5f, p.y + size * 0.5f);
        const float r = size * 0.32f;
        const ImU32 col = ImGui::GetColorU32(Hsv(kMixerHues[i], 0.80f, 0.92f));
        if (i == chosen) {
            dl->AddCircle(c, r + 4.0f, ImGui::GetColorU32(ImVec4(0.92f, 0.92f, 0.96f, 1.0f)), 0, 2.0f);
            dl->AddCircleFilled(c, r, col);
        } else {
            if (hovered) {
                dl->AddCircleFilled(c, r + 4.0f, ImGui::GetColorU32(ImVec4(0.92f, 0.92f, 0.96f, 0.15f)));
            }
            dl->AddCircle(c, r, col, 0, 2.5f);
        }
        ImGui::PopID();
    }
}

// ---- Title Cards ----
static std::shared_ptr<Ship::GameOverlay> Overlay() {
    auto gui = Ship::Context::GetRawInstance()->GetWindow()->GetGui();
    return gui == nullptr ? nullptr : gui->GetGameOverlay();
}

// Font dropdown for a font setting, each name shown in its own font.
static void FontCombo(const char* label, const char* comboId, const char* cvar) {
    const TitleFonts::Entry& active = TitleFonts::Active(cvar);
    const float em = ImGui::GetFontSize();
    LabelForDropdown(label);
    UIWidgets::PushStyleCombobox(THEME_COLOR);
    ImGui::SetNextItemWidth(-FLT_MIN);
    UIWidgets::KeepPopupInWindow();
    if (ImGui::BeginCombo(comboId, active.label.c_str())) {
        for (const TitleFonts::Entry& entry : TitleFonts::Entries()) {
            const bool chosen = entry.id == active.id;
            ImGui::PushID(entry.id.c_str());
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##font", chosen, 0, ImVec2(0.0f, em * 1.5f))) {
                CVarSetString(cvar, entry.id.c_str());
                CVarSave();
            }
            if (ImGui::IsItemHovered()) {
                UIWidgets::ShowTooltip(entry.overlayKey.empty()
                                            ? "The game's own letters."
                                            : (entry.id.rfind("file:", 0) == 0 ? entry.id.substr(5).c_str()
                                                                               : "Built in."));
            }
            // Each name in its own font (the game's letters are sized by cell, so drawn a bit larger).
            const ImVec2 textAt(at.x + ImGui::GetStyle().FramePadding.x, at.y + em * 0.15f);
            auto overlay = Overlay();
            if (overlay != nullptr && overlay->HasFont(entry.overlayKey)) {
                Ship::TextStyle plain;
                plain.color = ImGui::GetStyleColorVec4(ImGuiCol_Text);
                const bool bitmap = overlay->IsBitmapFont(entry.overlayKey);
                overlay->DrawStyledLine(ImGui::GetWindowDrawList(), entry.overlayKey, em * (bitmap ? 1.3f : 1.15f),
                                        ImVec2(textAt.x, textAt.y - (bitmap ? em * 0.1f : 0.0f)), entry.label,
                                        plain);
            } else {
                ImGui::GetWindowDrawList()->AddText(textAt, ImGui::GetColorU32(ImGuiCol_Text), entry.label.c_str());
            }
            if (chosen) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    UIWidgets::PopStyleCombobox();
}

// ---- Font previews ----
// A preview draws itself at a place and size and returns its height; with no draw list it only
// measures. Sizes follow em, so the same preview works on the page and in the floating card.
using PreviewFunc = float (*)(ImDrawList* draw, ImVec2 min, float width, float em);

static void DrawPreviewMessage(ImDrawList* draw, ImVec2 min, float width, float height, float em, const char* text) {
    draw->AddRectFilled(min, ImVec2(min.x + width, min.y + height), IM_COL32(16, 18, 28, 255),
                        ImGui::GetStyle().FrameRounding);
    ImFont* font = ImGui::GetFont();
    float size = em;
    ImVec2 textSize = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    if (textSize.x > width - em) {
        size *= std::max(width - em, 1.0f) / textSize.x;
        textSize = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    }
    draw->AddText(font, size, ImVec2(min.x + (width - textSize.x) * 0.5f, min.y + (height - textSize.y) * 0.5f),
                  IM_COL32(255, 255, 255, 255), text);
}

// Where the page's own preview is, so the floating card can stay out of its way.
static ImRect sInlinePreview;        // whole panel
static ImRect sInlinePreviewVisible; // the part not scrolled away
static int sInlinePreviewFrame = -10;

static void DrawInlinePreview(PreviewFunc preview) {
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = preview(ImGui::GetWindowDrawList(), min, width, ImGui::GetFontSize());
    sInlinePreview = ImRect(min, ImVec2(min.x + width, min.y + height));
    sInlinePreviewVisible = sInlinePreview;
    sInlinePreviewVisible.ClipWithFull(ImGui::GetCurrentWindow()->ClipRect);
    sInlinePreviewFrame = ImGui::GetFrameCount();
    ImGui::Dummy(ImVec2(width, height));
}

// Preview: the day announcement in the chosen font and Text Style, on a dark panel.
float DrawTitlePreview(ImDrawList* draw, ImVec2 min, float width, float em) {
    const TitleFonts::Entry& active = TitleFonts::Active();
    auto overlay = Overlay();
    const std::string& font = active.overlayKey;
    if (overlay == nullptr || !overlay->HasFont(font)) {
        const float height = em * 3.4f;
        if (draw != nullptr) {
            DrawPreviewMessage(draw, min, width, height, em, "The game draws its own title card");
        }
        return height;
    }
    const Ship::TextStyle style = TitleFonts::ReadStyle(TitleFonts::kTitleStyle);
    const char* lines[] = { "Dawn of", "The First Day" };
    float size = overlay->IsBitmapFont(font) ? em * 2.4f : em * 2.0f;
    float widest = 0.0f;
    for (const char* line : lines) {
        widest = std::max(widest, overlay->MeasureStyledLine(font, size, line, style));
    }
    if (widest > width - em * 2.0f) { // keep wide fonts and big tracking inside the panel
        size *= (width - em * 2.0f) / widest;
    }
    const float lineH = size * style.leading;
    const float blockH = lineH + size;
    // The banner at the same scale as the text: the preview stands for a screen this many pixels tall.
    const TitleFonts::BannerImage& banner = TitleFonts::ActiveBannerImage();
    const float screenH = size / (overlay->IsBitmapFont(font) ? 12.0f / 240.0f : 0.065f);
    const float k = CVarGetFloat("gArtistHub.TitleCards.BannerSize", 100.0f) / 100.0f * screenH / 1080.0f;
    const ImVec2 bannerSize(banner.width * k, banner.height * k);
    const ImVec2 bannerOffset(CVarGetFloat("gArtistHub.TitleCards.BannerOffsetX", 0.0f) / 1000.0f * screenH,
                              CVarGetFloat("gArtistHub.TitleCards.BannerOffsetY", 0.0f) / 1000.0f * screenH);
    // Room for leading, baseline, shadow and banner without leaving the panel.
    float height = std::max(em * 4.0f, blockH + em * 1.5f);
    if (banner.texture != nullptr) {
        height = std::min(std::max(height, bannerSize.y + std::abs(bannerOffset.y) * 2.0f + em), em * 14.0f);
    }
    if (draw == nullptr) {
        return height;
    }
    draw->AddRectFilled(min, ImVec2(min.x + width, min.y + height), IM_COL32(16, 18, 28, 255),
                        ImGui::GetStyle().FrameRounding);
    draw->PushClipRect(min, ImVec2(min.x + width, min.y + height), true);
    float y = min.y + (height - blockH) * 0.5f;
    if (banner.texture != nullptr) {
        const ImVec2 c(min.x + width * 0.5f + bannerOffset.x,
                       y + blockH * 0.5f + bannerOffset.y);
        draw->AddImage(banner.texture, ImVec2(c.x - bannerSize.x * 0.5f, c.y - bannerSize.y * 0.5f),
                       ImVec2(c.x + bannerSize.x * 0.5f, c.y + bannerSize.y * 0.5f));
    } else if (TitleFonts::ActiveBanner() == TitleFonts::kGameBanner) {
        // A stand-in for the game's purple banner strip.
        const float stripH = size * 2.3f;
        const float cy = y + blockH * 0.5f;
        draw->AddRectFilledMultiColor(ImVec2(min.x, cy - stripH * 0.5f), ImVec2(min.x + width, cy + stripH * 0.5f),
                                      IM_COL32(140, 40, 160, 0), IM_COL32(140, 40, 160, 200),
                                      IM_COL32(140, 40, 160, 200), IM_COL32(140, 40, 160, 0));
    }
    for (const char* line : lines) {
        const float w = overlay->MeasureStyledLine(font, size, line, style);
        overlay->DrawStyledLine(draw, font, size, ImVec2(min.x + (width - w) * 0.5f, y), line, style);
        y += lineH;
    }
    draw->PopClipRect();
    return height;
}

void DrawTitleFontPicker(WidgetInfo& info) {
    FontCombo("Title Card Font", "##TitleCardFont", TitleFonts::kCVar);
    DrawInlinePreview(DrawTitlePreview);
}

// ---- Dialogue ----
void DrawDialogueFontPicker(WidgetInfo& info) {
    const bool on = CVarGetInteger(TitleFonts::kDialogueOn, 0) != 0;
    ImGui::BeginDisabled(!on);
    FontCombo("Dialogue Font", "##DialogueFont", TitleFonts::kDialogueCVar);
    ImGui::EndDisabled();
    if (!on && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        UIWidgets::ShowTooltip("Turn on Custom Dialogue Text to change this.");
    }
}

// A made-up text box: the chosen font, size and Text Style, a coloured word and a button icon.
float DrawDialogueBox(ImDrawList* draw, ImVec2 min, float width, float em) {
    auto overlay = Overlay();
    const bool on = CVarGetInteger(TitleFonts::kDialogueOn, 0) != 0;
    const std::string& font = TitleFonts::Active(TitleFonts::kDialogueCVar).overlayKey;
    const Ship::TextStyle style = TitleFonts::ReadStyle(TitleFonts::kDialogueStyle);
    const float cell = em * 1.2f; // stands for the game's 12-pixel letter cell
    const float height = std::max(em * 5.0f, cell * (1.0f + style.leading * 2.0f) + em * 1.6f);
    if (draw == nullptr) {
        return height;
    }
    const ImVec2 max(min.x + width, min.y + height);
    draw->AddRectFilled(min, max, IM_COL32(16, 18, 28, 255), ImGui::GetStyle().FrameRounding);
    // The text box itself: the game's translucent black box.
    const ImVec2 boxMin(min.x + em * 0.6f, min.y + em * 0.5f), boxMax(max.x - em * 0.6f, max.y - em * 0.5f);
    draw->AddRectFilled(boxMin, boxMax, IM_COL32(0, 0, 0, 200), em * 0.6f);
    if (!on || overlay == nullptr || !overlay->HasFont(font)) {
        DrawPreviewMessage(draw, min, width, height, em, "The game draws its own dialogue");
        return height;
    }
    const bool bitmap = overlay->IsBitmapFont(font);
    const float size = cell * (CVarGetFloat(TitleFonts::kDialogueSize, 100.0f) / 100.0f) * (bitmap ? 1.0f : 1.15f);
    struct Run {
        const char* text;
        ImVec4 colour; // alpha 0: the style's own colour
        bool icon;
    };
    const ImVec4 kRed(1.0f, 0.24f, 0.24f, 1.0f), kBlue(0.39f, 0.59f, 1.0f, 1.0f), kDefault(0, 0, 0, 0);
    const std::vector<std::vector<Run>> lines = {
        { { "Hey, you there! Have you", kDefault, false } },
        { { "seen my ", kDefault, false }, { "Mask", kRed, false }, { "? Press ", kDefault, false },
          { "\xC2\xB0", kBlue, true } },
        // The game's own letters have their own codes for accents.
        { { bitmap ? "\xC2\x80 bient\xC2\xA7t, fairy boy..." : "\xC3\x80 bient\xC3\xB4t, fairy boy...", kDefault,
            false } },
    };
    draw->PushClipRect(boxMin, boxMax, true);
    float y = boxMin.y + em * 0.5f;
    for (const auto& line : lines) {
        float x = boxMin.x + em * 0.8f;
        for (const Run& run : line) {
            Ship::TextStyle runStyle = style;
            if (run.colour.w > 0.0f) {
                runStyle.color = ImVec4(run.colour.x, run.colour.y, run.colour.z, style.color.w);
            }
            if (run.icon) {
                runStyle.baseline = 0.0f;
                runStyle.color = run.colour;
                overlay->DrawStyledLine(draw, TitleFonts::GameFontKey(), cell, ImVec2(x, y), run.text, runStyle);
                x += overlay->MeasureStyledLine(TitleFonts::GameFontKey(), cell, run.text, runStyle);
            } else {
                overlay->DrawStyledLine(draw, font, size, ImVec2(x, y), run.text, runStyle);
                x += overlay->MeasureStyledLine(font, size, run.text, runStyle) + style.tracking * size;
            }
        }
        y += cell * style.leading;
    }
    draw->PopClipRect();
    return height;
}

void DrawDialoguePreview(WidgetInfo& info) {
    DrawInlinePreview(DrawDialogueBox);
}

// ---- Floating preview ----
// While a font setting changes and the page's preview is scrolled out of view, a copy of it fades
// in beside the control being used. Runs after each of those controls (PostFunc). It watches the
// value itself, so mouse, keyboard, controller and the -/+ buttons all count.
static std::unordered_map<std::string, std::string>& PreviewValues() {
    static std::unordered_map<std::string, std::string> sValues;
    return sValues;
}

void PreviewWhileChanging(WidgetInfo& info) {
    // One card at a time, owned by the control that changed last.
    static std::string sOwner;
    static double sUntil = 0.0;
    static float sAlpha = 0.0f;
    static bool sAbove = true;

    const ImGuiContext& g = *GImGui;
    const double now = ImGui::GetTime();
    const std::string cvar = info.cVar;
    const bool dialogue = cvar.rfind("gArtistHub.Dialogue.", 0) == 0;
    const ImRect control(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    const float em = ImGui::GetFontSize();

    std::string value;
    if (info.type == WIDGET_CUSTOM) {
        const Color_RGBA8 c = CVarGetColor(info.cVar, { 1, 2, 3, 4 });
        value = std::to_string(c.r) + "," + std::to_string(c.g) + "," + std::to_string(c.b) + "," +
                std::to_string(c.a);
    } else if (info.type == WIDGET_CVAR_CHECKBOX) {
        value = std::to_string(CVarGetInteger(info.cVar, -1));
    } else {
        value = std::to_string(CVarGetFloat(info.cVar, -99999.0f));
    }
    auto [known, firstSeen] = PreviewValues().try_emplace(cvar, value);
    const bool changed = !firstSeen && known->second != value;
    known->second = value;

    const bool inlineDrawn = ImGui::GetFrameCount() - sInlinePreviewFrame <= 1;
    const bool hasVisiblePart = inlineDrawn && sInlinePreviewVisible.GetHeight() > 0.0f;
    if (changed) {
        const bool showing = sOwner == cvar && now < sUntil;
        // Decided once per adjustment: changing Leading resizes the page's preview, which must not
        // make the card come and go mid-drag. Seeing most of the page's preview is enough.
        const bool inView =
            hasVisiblePart && sInlinePreviewVisible.GetHeight() >= sInlinePreview.GetHeight() * 0.9f;
        if (showing || !inView) {
            if (sOwner != cvar && now >= sUntil) {
                sAlpha = 0.0f;
            }
            sOwner = cvar;
            // A drag lasts as long as it is held; a single press of - or + needs time to be seen.
            sUntil = now + (ImGui::IsItemActive() ? 0.1 : 0.5);
        }
    }
    if (sOwner != cvar) {
        return;
    }
    if (now < sUntil && ImGui::IsItemActive()) {
        sUntil = std::max(sUntil, now + 0.1); // holding still mid-drag keeps it
    }
    const bool wanted = now < sUntil;
    if (CVarGetInteger("gSettings.Menu.ReduceMotion", 0)) {
        sAlpha = wanted ? 1.0f : 0.0f;
    } else {
        const float step = g.IO.DeltaTime / (wanted ? 0.12f : 0.10f);
        sAlpha = std::clamp(sAlpha + (wanted ? step : -step), 0.0f, 1.0f);
    }
    if (sAlpha <= 0.0f) {
        if (!wanted) {
            sOwner.clear();
        }
        return;
    }

    // Keep clear of the control, and of the colour picker when it's open.
    ImRect avoid = control;
    for (const ImGuiPopupData& popup : g.OpenPopupStack) {
        if (popup.Window != nullptr && popup.Window->WasActive) {
            avoid.Add(popup.Window->Rect());
        }
    }
    const PreviewFunc preview = dialogue ? DrawDialogueBox : DrawTitlePreview;
    const ImRect area = ImGui::GetCurrentWindow()->RootWindow->Rect();
    const float gap = em * 0.5f;
    const float pad = em * 0.4f;
    const float width = std::min(std::max(control.GetWidth(), em * 18.0f), area.GetWidth() - gap * 2.0f);
    const float x = std::clamp(control.Min.x, area.Min.x + gap, std::max(area.Min.x + gap, area.Max.x - gap - width));
    auto heightAt = [&](float size) { return preview(nullptr, ImVec2(0, 0), width - pad * 2.0f, size) + pad * 2.0f; };

    // Room above and below, stopping at whatever part of the page's preview still shows.
    float top = area.Min.y + gap, bottom = area.Max.y - gap;
    if (hasVisiblePart && sInlinePreviewVisible.Min.x < x + width && sInlinePreviewVisible.Max.x > x) {
        if (sInlinePreviewVisible.GetCenter().y < avoid.Min.y) {
            top = std::max(top, sInlinePreviewVisible.Max.y + gap);
        } else if (sInlinePreviewVisible.GetCenter().y > avoid.Max.y) {
            bottom = std::min(bottom, sInlinePreviewVisible.Min.y - gap);
        }
    }
    const float roomAbove = avoid.Min.y - gap - top;
    const float roomBelow = bottom - avoid.Max.y - gap;
    float size = em;
    float height = heightAt(size);
    if (sAlpha < 0.2f || (sAbove ? roomAbove : roomBelow) < em * 3.0f) {
        // Above by preference (tooltips open below); below when only that side fits or has more room.
        sAbove = roomAbove >= height || roomAbove >= roomBelow;
    }
    const float room = sAbove ? roomAbove : roomBelow;
    if (room < em * 2.0f) {
        return; // nowhere to put it without covering the control
    }
    for (int i = 0; i < 4 && height > room; i++) { // too tall: shrink until it fits
        size *= std::max(room / height, 0.3f) * 0.99f;
        height = heightAt(size);
    }
    if (height > room) {
        return;
    }
    const ImVec2 min(x, sAbove ? avoid.Min.y - gap - height : avoid.Max.y + gap);
    const ImVec2 max(x + width, min.y + height);

    // On top of the menu, but only drawn: it takes no clicks and no keyboard focus.
    ImDrawList* draw = ImGui::GetForegroundDrawList(ImGui::GetWindowViewport());
    const int firstVertex = draw->VtxBuffer.Size;
    const float rounding = ImGui::GetStyle().FrameRounding + pad * 0.5f;
    draw->AddRectFilled(ImVec2(min.x + em * 0.12f, min.y + em * 0.15f), ImVec2(max.x + em * 0.12f, max.y + em * 0.15f),
                        IM_COL32(0, 0, 0, 130), rounding);
    draw->AddRectFilled(min, max, IM_COL32(16, 18, 28, 255), rounding);
    preview(draw, ImVec2(min.x + pad, min.y + pad), width - pad * 2.0f, size);
    draw->AddRect(min, max, IM_COL32(190, 196, 225, 255), rounding, 0, std::max(1.5f, em * 0.08f));
    // Fade the whole card together.
    for (int i = firstVertex; i < draw->VtxBuffer.Size; i++) {
        ImU32& col = draw->VtxBuffer[i].col;
        const ImU32 alpha = (ImU32)(((col >> IM_COL32_A_SHIFT) & 0xFF) * sAlpha);
        col = (col & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT);
    }
}

// Banner dropdown: the game's banner, none, or a picture from the banners folder.
void DrawBannerPicker(WidgetInfo& info) {
    const std::string active = TitleFonts::ActiveBanner();
    std::string activeLabel = active;
    for (const auto& b : TitleFonts::Banners()) {
        if (b.id == active) {
            activeLabel = b.label;
        }
    }
    LabelForDropdown("Banner");
    UIWidgets::PushStyleCombobox(THEME_COLOR);
    ImGui::SetNextItemWidth(-FLT_MIN);
    UIWidgets::KeepPopupInWindow();
    if (ImGui::BeginCombo("##TitleBanner", activeLabel.c_str())) {
        for (const auto& b : TitleFonts::Banners()) {
            const bool chosen = b.id == active;
            if (ImGui::Selectable(b.label.c_str(), chosen)) {
                CVarSetString(TitleFonts::kBannerCVar, b.id.c_str());
                CVarSave();
            }
            if (ImGui::IsItemHovered()) {
                UIWidgets::ShowTooltip(b.id == TitleFonts::kGameBanner ? "The game's purple banner."
                                        : b.id == TitleFonts::kNoBanner ? "No banner: just the text."
                                                                        : b.id.substr(5).c_str());
            }
            if (chosen) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    UIWidgets::PopStyleCombobox();
    const std::string& error = TitleFonts::ActiveBannerImage().error;
    if (!error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, UIWidgets::ColorValues.at(UIWidgets::Colors::Yellow));
        ImGui::TextWrapped("Can't use this picture: %s", error.c_str());
        ImGui::PopStyleColor();
    }
}

void DrawBannerNotes(WidgetInfo& info) {
    ImGui::TextWrapped("Put PNG pictures in the banners folder (up to %d px on each side). A picture keeps its own "
                       "shape and is centred on the title text. It's sized for a 1080-pixel-tall screen, so "
                       "1920\xC3\x97" "200 spans a widescreen. Saving the file updates it in the game.",
                       TitleFonts::kMaxBannerSide);
}

// Banner Size/Offset only mean something for a picture.
void BannerPictureOnly(WidgetInfo& info) {
    if (TitleFonts::ActiveBanner().rfind("file:", 0) != 0) {
        info.options->disabled = true;
        info.options->disabledTooltip = "Choose a picture as the Banner to change this.";
    }
}

// Keeps generated CVar names alive (widgets store a pointer to their CVar name).
static const char* Intern(const std::string& text) {
    static std::deque<std::string> sNames;
    for (const auto& name : sNames) {
        if (name == text) {
            return name.c_str();
        }
    }
    return sNames.emplace_back(text).c_str();
}

// Text colour pickers, keyed by the widget's CVar ("<style prefix>.Colour" or ".ShadowColour").
void DrawStyleColour(WidgetInfo& info) {
    const std::string cvar = info.cVar;
    const bool isShadow = cvar.size() > 13 && cvar.compare(cvar.size() - 13, 13, ".ShadowColour") == 0;
    const std::string prefix = cvar.substr(0, cvar.rfind('.'));
    const TitleFonts::StyleDefaults d = TitleFonts::DefaultsFor(prefix.c_str());
    const bool off = isShadow && !CVarGetInteger((prefix + ".Shadow").c_str(), d.shadow ? 1 : 0);
    ImGui::BeginDisabled(off);
    UIWidgets::CVarColorPicker(isShadow ? "Shadow Colour" : "Text Colour", info.cVar,
                               isShadow ? Color_RGBA8{ 0, 0, 0, d.shadowAlpha } : Color_RGBA8{ 255, 255, 255, 255 },
                               true);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        UIWidgets::ShowTooltip(off ? "Turn on Shadow to change this."
                                    : (isShadow ? "Colour and opacity of the shadow."
                                                : "Colour and opacity of the letters."));
    }
}

// A text-style slider in whole menu units (percent or thousandths of an em).
// Default of each style's Shadow switch, keyed by the switch's CVar.
static std::unordered_map<std::string, bool>& SwitchDefaults() {
    static std::unordered_map<std::string, bool> sDefaults;
    return sDefaults;
}

// Which font a Text Style CVar's page is using.
static const std::string& FontOfStyle(const char* cvar) {
    const bool dialogue = std::string(cvar).rfind("gArtistHub.Dialogue.", 0) == 0;
    return TitleFonts::Active(dialogue ? TitleFonts::kDialogueCVar : TitleFonts::kCVar).overlayKey;
}

// Kerning only does something when the font has kerned letter pairs.
void KerningNeedsPairs(WidgetInfo& info) {
    auto overlay = Overlay();
    if (overlay != nullptr && overlay->KernedPairs(FontOfStyle(info.cVar)).empty()) {
        info.options->disabled = true;
        info.options->disabledTooltip = "This font has no kerning of its own. Use Tracking to space its letters.";
    }
}

// Under the Kerning slider, for fonts that kern only a few pairs: says so, and shows those pairs
// in the font as the slider moves, since ordinary text (and the preview) won't change.
void DrawKerningPairs(WidgetInfo& info) {
    auto overlay = Overlay();
    if (overlay == nullptr) {
        return;
    }
    const std::string& font = FontOfStyle(info.cVar);
    const std::vector<std::string>& pairs = overlay->KernedPairs(font);
    if (pairs.empty()) {
        ImGui::TextWrapped("This font has no kerning of its own. Use Tracking to space its letters.");
        return;
    }
    Ship::TextStyle off, full;
    off.kerning = 0.0f;
    float change = 0.0f;
    for (const char* text : { "Hey, you there! Have you", "seen my Mask? Press", "Dawn of The First Day" }) {
        change += std::abs(overlay->MeasureStyledLine(font, 1.0f, text, full) -
                           overlay->MeasureStyledLine(font, 1.0f, text, off));
    }
    if (change > 0.01f) {
        return; // the preview already shows it
    }
    ImGui::TextWrapped("This font only kerns a few letter pairs, shown here. Most text won't change: use "
                       "Tracking to space every letter.");
    const float em = ImGui::GetFontSize();
    const float size = em * 1.8f;
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max(min.x + ImGui::GetContentRegionAvail().x, min.y + size * 1.4f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(min, max, IM_COL32(16, 18, 28, 255), ImGui::GetStyle().FrameRounding);
    Ship::TextStyle style = full;
    style.color = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    style.kerning = CVarGetFloat(info.cVar, 100.0f) / 100.0f;
    float x = min.x + em * 0.6f;
    for (const std::string& pair : pairs) {
        // Placed by the widest the pair can be, so the pairs after it stay put.
        const float width = std::max(overlay->MeasureStyledLine(font, size, pair, off),
                                     overlay->MeasureStyledLine(font, size, pair, style));
        if (x + width > max.x - em * 0.6f) {
            break;
        }
        overlay->DrawStyledLine(draw, font, size, ImVec2(x, min.y + size * 0.2f), pair, style);
        x += overlay->MeasureStyledLine(font, size, pair, off) + em * 0.9f;
    }
    ImGui::Dummy(ImVec2(max.x - min.x, max.y - min.y));
}

WidgetInfo& StyleSlider(WidgetPath& path, const char* label, const char* cvar, float min, float max, float def,
                 const char* format, const char* tooltip, const char* switchCvar = nullptr,
                 bool switchDefault = false) {
    auto& widget = BenGui::mBenMenu->AddWidget(path, label, WIDGET_CVAR_SLIDER_FLOAT)
                       .CVar(cvar)
                       .Options(FloatSliderOptions()
                                    .Min(min)
                                    .Max(max)
                                    .DefaultValue(def)
                                    .Step(1.0f)
                                    .Format(format)
                                    .Tooltip(tooltip));
    widget.PostFunc(PreviewWhileChanging);
    if (switchCvar != nullptr) {
        SectionSwitches()[cvar] = { switchCvar, "Turn on Shadow to change this." };
        SwitchDefaults()[switchCvar] = switchDefault;
        widget.PreFunc([](WidgetInfo& info) {
            const auto& [switchCvar, offTooltip] = SectionSwitches().at(info.cVar);
            if (!CVarGetInteger(switchCvar, SwitchDefaults()[switchCvar] ? 1 : 0)) {
                info.options->disabled = true;
                info.options->disabledTooltip = offTooltip;
            }
        });
    }
    return widget;
}

// Where to put fonts, and what happened to the ones found there.
void DrawTitleFontFolder(WidgetInfo& info) {
    ImGui::TextWrapped("Put .ttf or .otf font files in the fonts folder, then restart the game. Up to %d fonts "
                       "are loaded.",
                       (int)TitleFonts::kMaxFonts);
    const std::vector<std::string> fresh = TitleFonts::NewFiles();
    if (!fresh.empty()) {
        std::string names;
        for (const auto& name : fresh) {
            names += (names.empty() ? "" : ", ") + name;
        }
        ImGui::PushStyleColor(ImGuiCol_Text, UIWidgets::ColorValues.at(UIWidgets::Colors::Yellow));
        ImGui::TextWrapped("New fonts found: restart the game to use them (%s).", names.c_str());
        ImGui::PopStyleColor();
    }
    for (const auto& skipped : TitleFonts::Skipped()) {
        ImGui::TextWrapped("Not loaded: %s", skipped.c_str());
    }
}

// Text Style controls for one style prefix (title cards or dialogue).
void AddTextStyleWidgets(WidgetPath& path, const char* prefix, const char* leadingExample) {
    auto& menu = BenGui::mBenMenu;
    const std::string p = prefix;
    const TitleFonts::StyleDefaults d = TitleFonts::DefaultsFor(prefix);
    const char* shadowCvar = Intern(p + ".Shadow");
    menu->AddWidget(path, "Text Colour", WIDGET_CUSTOM)
        .CVar(Intern(p + ".Colour"))
        .CustomFunction(DrawStyleColour)
        .PostFunc(PreviewWhileChanging);
    StyleSlider(path, "Kerning", Intern(p + ".Kerning"), 0.0f, 200.0f, 100.0f, "%.0f%%",
                "How much of the font's own spacing between letter pairs (like \"AV\") to use. 100% is the "
                "font as designed, 0% turns it off.")
        .PreFunc(KerningNeedsPairs);
    menu->AddWidget(path, "Kerned Pairs", WIDGET_CUSTOM)
        .CVar(Intern(p + ".Kerning"))
        .CustomFunction(DrawKerningPairs)
        .HideInSearch(true);
    StyleSlider(path, "Tracking", Intern(p + ".Tracking"), -200.0f, 500.0f, 0.0f, "%.0f",
                "Even space added between every letter, in thousandths of the font size. Negative tightens.");
    StyleSlider(path, "Leading", Intern(p + ".Leading"), 50.0f, 250.0f, 100.0f, "%.0f%%",
                Intern("Space from one line to the next, like \"" + std::string(leadingExample) +
                       "\". 100% is the normal spacing."));
    StyleSlider(path, "Baseline", Intern(p + ".Baseline"), -500.0f, 500.0f, 0.0f, "%.0f",
                "Moves the text up (positive) or down (negative), in thousandths of the font size. Handy for "
                "fonts that sit too high or low.");
    menu->AddWidget(path, "Shadow", WIDGET_CVAR_CHECKBOX)
        .CVar(shadowCvar)
        .PostFunc(PreviewWhileChanging)
        .PreFunc([](WidgetInfo& info) { ImGui::Dummy(ImVec2(0.0f, ImGui::GetFontSize() * 1.2f)); })
        .Options(CheckboxOptions().Switch().Tooltip("A shadow behind the letters.").DefaultValue(d.shadow));
    menu->AddWidget(path, "Shadow Colour", WIDGET_CUSTOM)
        .CVar(Intern(p + ".ShadowColour"))
        .CustomFunction(DrawStyleColour)
        .PostFunc(PreviewWhileChanging);
    StyleSlider(path, "Shadow Distance", Intern(p + ".ShadowDistance"), 0.0f, 300.0f, d.shadowDistance, "%.0f",
                "How far the shadow falls from the letters, in thousandths of the font size.", shadowCvar,
                d.shadow);
    StyleSlider(path, "Shadow Angle", Intern(p + ".ShadowAngle"), 0.0f, 359.0f, d.shadowAngle, "%.0f\xC2\xB0",
                "Direction the shadow falls: 0 is right, 90 is down, 180 is left, 270 is up.", shadowCvar, d.shadow);
    StyleSlider(path, "Shadow Softness", Intern(p + ".ShadowSoftness"), 0.0f, 200.0f, 0.0f, "%.0f",
                "Blurs the shadow's edges. 0 is a sharp shadow.", shadowCvar, d.shadow);
    menu->AddWidget(path, "Reset Text Style", WIDGET_BUTTON)
        .CVar(Intern(p + ".Reset"))
        .Callback([](WidgetInfo& info) {
            const std::string resetCvar = info.cVar;
            const std::string prefix = resetCvar.substr(0, resetCvar.rfind('.'));
            for (const char* name : { "Colour", "Kerning", "Tracking", "Leading", "Baseline", "Shadow",
                                      "ShadowColour", "ShadowDistance", "ShadowAngle", "ShadowSoftness" }) {
                CVarClear((prefix + "." + name).c_str());
            }
            PreviewValues().clear(); // a reset isn't an adjustment: no floating preview
            CVarSave();
        })
        .Options(ButtonOptions().Tooltip("Puts every Text Style setting on this page back to its default."));
}

void RegisterEffectsMenu() {
    const Fast::PostFxSettings d;
    auto& menu = BenGui::mBenMenu;
    menu->AddMenuEntry("Artist Hub", "gSettings.Menu.ArtistHubSidebarSection");

    // Light & Shadow: how light falls on models, then the screen effects of light and shadow.
    menu->AddSidebarEntry("Artist Hub", kPageLightAndShadow, 2);
    menu->FadeWhileDragging("Artist Hub", kPageLightAndShadow);
    WidgetPath path = { "Artist Hub", kPageLightAndShadow, SECTION_COLUMN_1 };
    const Fast::ShadingSettings cel;
    const char* celOff = "Turn on Cel Shading to change this.";
    SectionTitle(path, "Cel Shading");
    Checkbox(path, "Cel Shading", CVAR_FX("CelShading"),
             "Light falls in flat shapes with a crisp edge, like a drawing, with bright outlines.");
    Slider(path, "Shadow Darkness", CVAR_FX("CelShadow"), 0.0f, 1.0f, cel.shadow,
           "How dark the shadow side gets. At 0 it's as bright as the game's own shadows.", CVAR_FX("CelShading"),
           celOff);
    Slider(path, "Shadow Size", CVAR_FX("CelEdge"), -0.5f, 0.8f, cel.edge,
           "Where light turns to shadow. Higher: shadows cover more of each model.", CVAR_FX("CelShading"), celOff);
    Slider(path, "Edge Softness", CVAR_FX("CelSoftness"), 0.0f, 0.5f, cel.softness,
           "How soft the line between light and shadow is. At 0 it's perfectly crisp.", CVAR_FX("CelShading"), celOff);
    Slider(path, "Rim Light", CVAR_FX("CelRim"), 0.0f, 1.0f, cel.rim,
           "A bright outline on characters while the sun or moon is behind them, so they stand out from the "
           "background. Nothing to do with how strong the light itself is.", CVAR_FX("CelShading"),
           celOff);
    menu->AddWidget(path, "Include Scenery", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_FX("CelScenery"))
        .PreFunc([](WidgetInfo& info) {
            if (!CVarGetInteger(CVAR_FX("CelShading"), 0)) {
                info.options->disabled = true;
                info.options->disabledTooltip = "Turn on Cel Shading to change this.";
            }
        })
        .Options(CheckboxOptions().Switch()
                     .Tooltip("Also shade the ground and buildings, not just characters and objects. Places whose "
                              "lighting is painted on don't change.")
                     .DefaultValue(false));

    SectionTitle(path, "Bloom");
    Checkbox(path, "Bloom", CVAR_FX("Bloom"), "A soft glow around bright parts of the world. The HUD never glows.",
             d.bloom);
    Slider(path, "Glow Strength", CVAR_FX("BloomStrength"), 0.0f, 1.0f, d.bloomStrength, "How bright the glow is.", CVAR_FX("Bloom"),
           "Turn on Bloom to change this.");
    Slider(path, "Glow Threshold", CVAR_FX("BloomThreshold"), 0.0f, 1.0f, d.bloomThreshold,
           "How bright something must be to glow. Higher: only the brightest things glow.", CVAR_FX("Bloom"),
           "Turn on Bloom to change this.");
    Slider(path, "Glow Spread", CVAR_FX("BloomRadius"), 0.0f, 1.0f, d.bloomRadius, "How far the glow spreads.", CVAR_FX("Bloom"),
           "Turn on Bloom to change this.");

    path.column = SECTION_COLUMN_2;
    SectionTitle(path, "God Light");
    Checkbox(path, "God Light", CVAR_FX("Godlight"),
             "The sun and the moon cast real shadows and shine through the air in beams. Indoors, the room's main light "
             "casts the shadows of characters and objects. Replaces the round shadows under characters. Turns off while "
             "MSAA is on.");
    Slider(path, "Cast Shadow Strength", CVAR_FX("CastShadowStrength"), 0.0f, 1.0f, d.shadowStrength,
           "How dark the shadows of the sun, the moon and room lights are.", CVAR_FX("Godlight"),
           "Turn on God Light to change this.");
    Slider(path, "Beam Strength", CVAR_FX("GodlightStrength"), 0.0f, 1.0f, d.godlightStrength, "How bright the beams are.",
           CVAR_FX("Godlight"), "Turn on God Light to change this.");
    Slider(path, "Beam Length", CVAR_FX("GodlightLength"), 0.1f, 1.5f, d.godlightLength,
           "How far the beams reach across the screen. 1 is the height of the screen.", CVAR_FX("Godlight"),
           "Turn on God Light to change this.");

    SectionTitle(path, "Ambient Occlusion");
    Checkbox(path, "Ambient Occlusion", CVAR_FX("AmbientOcclusion"),
             "Soft shadows in corners and creases. Turns off while MSAA is on.");
    Slider(path, "Shadow Strength", CVAR_FX("AOStrength"), 0.0f, 2.0f, d.aoStrength, "How dark the shadows get.", CVAR_FX("AmbientOcclusion"),
           "Turn on Ambient Occlusion to change this.");
    Slider(path, "Shadow Radius", CVAR_FX("AORadius"), 1.0f, 32.0f, d.aoRadius,
           "How far the shadows reach, in game units.", CVAR_FX("AmbientOcclusion"),
           "Turn on Ambient Occlusion to change this.");

    // Environment: painted grass, the sky, water, haze and footsteps.
    menu->AddSidebarEntry("Artist Hub", kPageEnvironment, 2);
    menu->FadeWhileDragging("Artist Hub", kPageEnvironment);
    path = { "Artist Hub", kPageEnvironment, SECTION_COLUMN_1 };
    SectionTitle(path, "Grass");
    Checkbox(path, "Painted Grass", CVAR_PAINTED_GRASS,
             "Shows the grass that mods have painted. Turn it off if the game gets slow near it.", true);
    Slider(path, "Wind Strength", CVAR_GRASS_WIND, 0.0f, 2.0f, GRASS_WIND_DEFAULT,
           "How hard the wind blows through painted grass. 0: no wind.", CVAR_PAINTED_GRASS,
           "Turn on Painted Grass to change this.");
    Slider(path, "Wind Speed", CVAR_GRASS_WIND_SPEED, 0.0f, 3.0f, GRASS_WIND_SPEED_DEFAULT,
           "How fast the gusts roll across the field and the blades flutter. 0: the wind holds still.", CVAR_PAINTED_GRASS,
           "Turn on Painted Grass to change this.");

    Slider(path, "Looseness", CVAR_GRASS_LOOSE, 0.0f, 1.5f, GRASS_LOOSE_DEFAULT,
           "How much the small parts of each plant sway by themselves, with the tips trailing behind. 0: every plant "
           "moves as one stiff piece.", CVAR_PAINTED_GRASS, "Turn on Painted Grass to change this.");
    WholeSlider(path, "Wind Direction", CVAR_GRASS_WIND_DIRECTION, 0, 360, GRASS_WIND_DIRECTION_DEFAULT, "%.0f°",
                "Which way the wind blows, in degrees around the compass.", CVAR_PAINTED_GRASS,
                "Turn on Painted Grass to change this.");
    WholeSlider(path, "Gust Size", CVAR_GRASS_GUST_SIZE, 200, 4000, GRASS_GUST_SIZE_DEFAULT, "%.0f",
                "How far apart the waves of wind are, in game units. Link is about 50 tall.", CVAR_PAINTED_GRASS,
                "Turn on Painted Grass to change this.");
    Slider(path, "Wind Shine", CVAR_GRASS_WIND_SHINE, 0.0f, 1.0f, GRASS_WIND_SHINE_DEFAULT,
           "How much the grass catches the light where a gust bends it. 0: not at all.", CVAR_PAINTED_GRASS,
           "Turn on Painted Grass to change this.");
    Slider(path, "Contrast", CVAR_GRASS_CONTRAST, GRASS_CONTRAST_LOWEST, GRASS_CONTRAST_HIGHEST,
           GRASS_CONTRAST_DEFAULT,
           "Pushes the light and dark parts of the grass apart, or pulls them together. The colours keep their "
           "saturation, and the ground under it matches. 1: unchanged.",
           CVAR_PAINTED_GRASS, "Turn on Painted Grass to change this.");
    Slider(path, "Saturation", CVAR_GRASS_SATURATION, 0.0f, GRASS_SATURATION_HIGHEST, GRASS_SATURATION_DEFAULT,
           "How strong the colours of the grass are. The ground under it matches. 0: grey. 1: unchanged.",
           CVAR_PAINTED_GRASS, "Turn on Painted Grass to change this.");
    Slider(path, "Tall Grass Volume", CVAR_GRASS_BRUSH_VOLUME, 0.0f, 2.0f, GRASS_BRUSH_VOLUME_DEFAULT,
           "How loud tall grass brushes against Link. Only for mods that bring their own sounds for it.",
           CVAR_PAINTED_GRASS, "Turn on Painted Grass to change this.");
    Slider(path, "Rustle Volume", CVAR_GRASS_RUSTLE_VOLUME, 0.0f, 2.0f, GRASS_RUSTLE_VOLUME_DEFAULT,
           "How loud the grass rustles in the wind. Only for mods that bring their own sounds for it.",
           CVAR_PAINTED_GRASS, "Turn on Painted Grass to change this.");

    path.column = SECTION_COLUMN_2;
    SectionTitle(path, "Sky");
    menu->AddWidget(path, "Modern Sky", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_FX("ModernSky"))
        .Options(CheckboxOptions().Switch().DefaultValue(false));
    menu->AddWidget(path, "Modern Sky Description", WIDGET_CUSTOM)
        .CustomFunction([](WidgetInfo& info) {
            ImGui::TextWrapped("Replaces the game's sky with smooth colours through the day, drifting clouds, a "
                               "bright sun and stars at night. Works with any colour preset, or none.");
        })
        .HideInSearch(true);

    SectionTitle(path, "Water");
    const Fast::WaterField water;
    const char* waterOff = "Turn on Better Water to change this.";
    Checkbox(path, "Better Water", CVAR_WATER(""),
             "Seas, lakes and ponds get darker with depth and reflect what's around them, with moving ripples, sun "
             "glints and foam along the shore. Drawn over the game's own water. Turns off while MSAA is on.");
    Slider(path, "Water Depth", CVAR_WATER("Darkness"), 0.0f, 1.0f, water.darkness,
           "How quickly the water gets darker where it's deep. 0: not at all.", CVAR_WATER(""), waterOff);
    Slider(path, "Ripples", CVAR_WATER("Ripples"), 0.0f, 1.0f, water.ripples,
           "How rough the surface is. 0: still as a mirror. They follow Wind Direction.", CVAR_WATER(""), waterOff);
    Slider(path, "Reflections", CVAR_WATER("Reflections"), 0.0f, 1.0f, water.reflections,
           "How strongly the sky and the scenery show in the water.", CVAR_WATER(""), waterOff);
    Slider(path, "Glints", CVAR_WATER("Glints"), 0.0f, 1.0f, water.glints,
           "How much the sun and the moon sparkle on the ripples.", CVAR_WATER(""), waterOff);
    Slider(path, "Foam", CVAR_WATER("Foam"), 0.0f, 1.0f, water.foam,
           "How much foam there is along the shore and around things in the water.", CVAR_WATER(""), waterOff);
    Slider(path, "Painted Water", CVAR_WATER("Painted"), 0.0f, 1.0f, water.painted,
           "How much of the painted water texture still shows, from the game or from a mod.", CVAR_WATER(""), waterOff);

    Slider(path, "Mist", CVAR_WATER("Mist"), 0.0f, 1.0f, 0.5f,
           "Soft mist that rolls over water underground, over the laundry pool at night, over Woodfall's poison and "
           "around Great Bay Temple, and spray under tall waterfalls. 0: none, and the temple has the game's own.",
           CVAR_WATER(""), waterOff);

    SectionTitle(path, "Haze");
    Checkbox(path, "Distance Haze", CVAR_FX("Haze"),
             "Far-away scenery fades into blue haze (indigo at night). Turns off while MSAA is on.", d.haze);
    Slider(path, "Haze Amount", CVAR_FX("HazeAmount"), 0.0f, 1.0f, d.hazeAmount, "The most haze anything gets.", CVAR_FX("Haze"),
           "Turn on Distance Haze to change this.");
    Slider(path, "Haze Start", CVAR_FX("HazeStart"), 0.0f, 6000.0f, d.hazeStart,
           "How far away the haze begins, in game units.", CVAR_FX("Haze"),
           "Turn on Distance Haze to change this.");
    Slider(path, "Haze Falloff", CVAR_FX("HazeDistance"), 100.0f, 12000.0f, d.hazeDistance,
           "How gradually the haze thickens past its start. Higher: more gradual.", CVAR_FX("Haze"),
           "Turn on Distance Haze to change this.");

    // Colour: the finished look, then photo-editor adjustments grouped like Lightroom's.
    menu->AddSidebarEntry("Artist Hub", kPageColour, 3);
    menu->FadeWhileDragging("Artist Hub", kPageColour);
    path = { "Artist Hub", kPageColour, SECTION_COLUMN_1 };
    // Earlier builds had a Casper's Look switch whose sky came with it: carry both over once.
    if (CVarGetString(CVAR_FX("LookPreset"), nullptr) == nullptr) {
        const bool hadLook = CVarGetInteger(CVAR_FX("Look"), 0) != 0;
        CVarSetString(CVAR_FX("LookPreset"), hadLook ? kCaspersLook : kNoLook);
        if (hadLook && CVarGetInteger(CVAR_FX("ModernSky"), -1) == -1) {
            CVarSetInteger(CVAR_FX("ModernSky"), 1);
        }
        CVarSave();
    }
    // The built-in was called "Casper's Look" before presets were renamed.
    if (std::string(CVarGetString(CVAR_FX("LookPreset"), "")) == "Casper's Look") {
        CVarSetString(CVAR_FX("LookPreset"), kCaspersLook);
    }
    menu->AddWidget(path, "Preset", WIDGET_SEPARATOR_TEXT);
    menu->AddWidget(path, "Preset Picker", WIDGET_CUSTOM).CustomFunction(DrawLookPicker).HideInSearch(true);
    menu->AddWidget(path, "Preset Strength", WIDGET_CVAR_SLIDER_FLOAT)
        .CVar(CVAR_FX("LookStrength"))
        .PreFunc([](WidgetInfo& info) {
            if (ActiveLook().name == kNoLook) {
                info.options->disabled = true;
                info.options->disabledTooltip = "Choose a preset to change this.";
            }
        })
        .Options(FloatSliderOptions()
                     .Min(0.0f)
                     .Max(1.0f)
                     .DefaultValue(1.0f)
                     .Step(0.01f)
                     .Format("%.2f")
                     .Tooltip("How much of the preset to apply: its colour grade and its slider values."));
    menu->AddWidget(path, "Preset Saving", WIDGET_CUSTOM).CustomFunction(DrawLookSaving).HideInSearch(true);
    menu->AddWidget(path, "Colour", WIDGET_SEPARATOR_TEXT);
    const std::vector<ImVec4> greyToColour = GreyToSpectrum();
    Adjustment(path, "Temperature", CVAR_FX("Temperature"), "Above 0: warmer (orange). Below 0: cooler (blue).",
               { Hsv(212, 0.70f, 0.97f), Grey(0.90f), Hsv(44, 0.80f, 0.98f) });
    Adjustment(path, "Tint", CVAR_FX("Tint"), "Above 0: magenta. Below 0: green.",
               { Hsv(125, 0.65f, 0.80f), Grey(0.90f), Hsv(305, 0.60f, 0.92f) });
    Adjustment(path, "Vibrance", CVAR_FX("Vibrance"), "Boosts dull colours more than strong ones.", greyToColour);
    Adjustment(path, "Saturation", CVAR_FX("AdjustSaturation"), "Strength of all colours. -100 is black and white.",
               greyToColour);

    path.column = SECTION_COLUMN_2;
    menu->AddWidget(path, "Light", WIDGET_SEPARATOR_TEXT);
    menu->AddWidget(path, "Exposure", WIDGET_CVAR_SLIDER_FLOAT)
        .CVar(CVAR_FX("Exposure"))
        .Options(FloatSliderOptions()
                     .Min(-3.0f)
                     .Max(3.0f)
                     .DefaultValue(0.0f)
                     .Step(0.05f)
                     .Format("%.2f")
                     .Tooltip("Brightness in stops: +1 doubles it, -1 halves it.")
                     .Gradient(kDarkToLight));
    Adjustment(path, "Contrast", CVAR_FX("Contrast"), "Pushes darks and lights apart, or pulls them together.",
               { Grey(0.35f), Grey(0.65f) });
    Adjustment(path, "Highlights", CVAR_FX("AdjustHighlights"), "Brightens or darkens the bright areas.",
               kDarkToLight);
    Adjustment(path, "Shadows", CVAR_FX("Shadows"), "Brightens or darkens the dark areas.", kDarkToLight);
    Adjustment(path, "Whites", CVAR_FX("Whites"), "Moves the very brightest tones.", kDarkToLight);
    Adjustment(path, "Blacks", CVAR_FX("Blacks"), "Moves the very darkest tones.", kDarkToLight);
    menu->AddWidget(path, "Reset Light & Colour", WIDGET_BUTTON)
        .Callback([](WidgetInfo& info) {
            for (const char* cvar : kAdjustmentCVars) {
                CVarClear(cvar);
            }
            CVarSave();
        })
        .Options(ButtonOptions().Tooltip(
            "Sets every Light and Colour slider back to 0 (the preset's own values stay)."));

    // Colour mixer: choose hue, saturation or luminance, then one slider per colour band.
    path.column = SECTION_COLUMN_3;
    menu->AddWidget(path, "Colour Mixer", WIDGET_SEPARATOR_TEXT);
    menu->AddWidget(path, "Adjust", WIDGET_CVAR_COMBOBOX)
        .CVar(CVAR_FX("MixerMode"))
        .Options(ComboboxOptions()
                     .ComboMap(&kMixerModes)
                     .DefaultIndex(MIXER_VIEW_COLOUR)
                     .ComponentAlignment(ComponentAlignment::Right)
                     .LabelPosition(LabelPosition::Far)
                     .Tooltip("Colour: one colour's hue, saturation and luminance (pick the colour below).\n"
                              "Hue, Saturation, Luminance: that setting for all eight colours."));
    menu->AddWidget(path, "Mixer Colours", WIDGET_CUSTOM).CustomFunction(DrawMixerColourDots).HideInSearch(true);
    static const char* const kMixerTips[3] = {
        "Shifts this colour toward its neighbours, e.g. reds toward magenta or orange.",
        "Makes this colour stronger or more muted, leaving other colours alone.",
        "Makes this colour brighter or darker, leaving other colours alone.",
    };
    static const char* const kMixerKindNames[3] = { "Hue", "Saturation", "Luminance" };
    static std::string sMixerLabels[3][8];
    for (int kind = 0; kind < 3; kind++) {
        for (int i = 0; i < 8; i++) {
            const float h = kMixerHues[i];
            // Neighbouring band centres, for the hue track.
            const float before = kMixerHues[(i + 7) % 8] - (i == 0 ? 360.0f : 0.0f);
            const float after = kMixerHues[(i + 1) % 8] + (i == 7 ? 360.0f : 0.0f);
            std::vector<ImVec4> track;
            if (kind == 0) {
                // The hues this colour can move through: half way to each neighbour.
                track = HueSweep((h + before) * 0.5f, (h + after) * 0.5f);
            } else if (kind == 1) {
                track = { Hsv(h, 0.0f, 0.62f), Hsv(h, 0.45f, 0.80f), Hsv(h, 0.95f, 0.95f) };
            } else {
                track = { Hsv(h, 0.85f, 0.15f), Hsv(h, 0.80f, 0.75f), Hsv(h, 0.25f, 1.0f) };
            }
            // Widget names must be unique, so each names its colour and setting, e.g. "Red Hue".
            sMixerLabels[kind][i] = std::string(kMixerColours[i]) + " " + kMixerKindNames[kind];
            MixerSliders()[kMixerCVars[kind][i]] = { kind, i };
            Adjustment(path, sMixerLabels[kind][i].c_str(), kMixerCVars[kind][i], kMixerTips[kind], track)
                .PreFunc([](WidgetInfo& info) {
                    const auto [kind, colour] = MixerSliders().at(info.cVar);
                    const int view = CVarGetInteger(CVAR_FX("MixerMode"), MIXER_VIEW_COLOUR);
                    info.isHidden = view == MIXER_VIEW_COLOUR
                                        ? colour != CVarGetInteger(CVAR_FX("MixerColour"), 0)
                                        : kind != view - MIXER_VIEW_HUE;
                });
        }
    }
    menu->AddWidget(path, "Reset Colour Mixer", WIDGET_BUTTON)
        .Callback([](WidgetInfo& info) {
            for (const auto& kind : kMixerCVars) {
                for (const char* cvar : kind) {
                    CVarClear(cvar);
                }
            }
            CVarSave();
        })
        .Options(ButtonOptions().Tooltip(
            "Sets every colour's hue, saturation and luminance back to 0 (the preset's own values stay)."));

    // Custom HUD: the player's own HUD pictures.
    menu->AddSidebarEntry("Artist Hub", kPageCustomHud, 1);
    menu->FadeWhileDragging("Artist Hub", kPageCustomHud);
    path = { "Artist Hub", kPageCustomHud, SECTION_COLUMN_1 };
    menu->AddWidget(path, "Your Own HUD", WIDGET_SEPARATOR_TEXT);
    menu->AddWidget(path, "HUD Pictures Description", WIDGET_CUSTOM)
        .CustomFunction([](WidgetInfo& info) {
            ImGui::TextWrapped("Creates a folder with every picture on the HUD, for swapping in your own. Replace a "
                               "picture and keep its exact name: it shows up in the game within a couple of seconds. "
                               "PNG and SVG both work. Keep the picture's proportions: a different shape gets "
                               "squashed or stretched to fit.");
        })
        .HideInSearch(true);
    static std::string sHudNote;
    menu->AddWidget(path, "Create HUD Folder", WIDGET_BUTTON)
        .Callback([](WidgetInfo& info) { sHudNote = HudPictures::Create(); })
        .Options(ButtonOptions().Tooltip("Writes the buttons, hearts, items, numbers, clock, magic bar and more, sorted "
                                         "into folders. Press it again to bring back pictures you've deleted; it never "
                                         "replaces yours."));
    menu->AddWidget(path, "Open HUD Folder", WIDGET_BUTTON)
        .Callback([](WidgetInfo& info) {
            PhotoAlbum::OpenPath(HudPictures::Folder());
        })
        .Options(ButtonOptions().Tooltip("Opens the folder your HUD pictures are in."));
    menu->AddWidget(path, "HUD Folder Note", WIDGET_CUSTOM)
        .CustomFunction([](WidgetInfo& info) {
            if (!sHudNote.empty()) {
                ImGui::TextWrapped("%s", sHudNote.c_str());
            }
        })
        .HideInSearch(true);

    // Controls: how the controller works, the button badges, quick items, stacked in one column so the
    // controller pictures get the full width.
    menu->AddSidebarEntry("Artist Hub", kPageControls, 1);
    path = { "Artist Hub", kPageControls, SECTION_COLUMN_1 };
    SectionTitle(path, "Modern Controls");
    menu->AddWidget(path, "Modern Controls", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_MODERN_CONTROLS)
        .Callback([](WidgetInfo& info) { ModernControls::Apply(); })
        .Options(CheckboxOptions().Switch().DefaultValue(false));
    menu->AddWidget(path, "Modern Controls Description", WIDGET_CUSTOM)
        .CustomFunction([](WidgetInfo& info) {
            ImGui::TextWrapped("Your controller works like the Ocarina of Time remake's. In menus, the bottom button "
                               "goes back. The HUD moves to match. Your own mappings and the settings it decides come "
                               "back when it's off.");
            ControllerView::DrawModernControls();
        })
        .HideInSearch(true);
    menu->AddWidget(path, "Buttons", WIDGET_SEPARATOR_TEXT);
    menu->AddWidget(path, "Modern Buttons", WIDGET_CVAR_CHECKBOX)
        .CVar("gArtistHub.Hud.ModernButtons")
        .Options(CheckboxOptions().Switch()
                     .Tooltip("Shows the buttons you really press, on plain white badges. They follow your controller "
                              "and its button mapping. Place them with the HUD Editor, colour them with the "
                              "Cosmetics Editor.")
                     .DefaultValue(false));
    static const std::unordered_map<int32_t, const char*> sButtonSymbols = {
        { 0, "Automatic" }, { 1, "Xbox" }, { 2, "PlayStation" }, { 3, "Nintendo" }, { 4, "Keyboard" },
        { 5, "Custom" }
    };
    menu->AddWidget(path, "Button Symbols", WIDGET_CVAR_COMBOBOX)
        .CVar("gArtistHub.Hud.Symbols")
        .PreFunc([](WidgetInfo& info) {
            if (!CVarGetInteger("gArtistHub.Hud.ModernButtons", 0)) {
                info.options->disabled = true;
                info.options->disabledTooltip = "Turn on Modern Buttons to change this.";
            }
        })
        .Options(ComboboxOptions()
                     .ComboMap(&sButtonSymbols)
                     .DefaultIndex(0)
                     .Tooltip("Automatic follows whichever controller or keyboard you used last. Pick one yourself if "
                              "your controller shows up as a different kind. Custom lets you choose the symbol on every "
                              "button."));
    menu->AddWidget(path, "Controller Picture", WIDGET_CUSTOM).CustomFunction([](WidgetInfo& info) {
        if (CVarGetInteger("gArtistHub.Hud.ModernButtons", 0)) {
            ControllerView::DrawSymbols();
        }
    });

    menu->AddWidget(path, "Button Size", WIDGET_CVAR_SLIDER_FLOAT)
        .CVar("gArtistHub.Hud.ButtonSize")
        .PreFunc([](WidgetInfo& info) {
            if (!CVarGetInteger("gArtistHub.Hud.ModernButtons", 0)) {
                info.options->disabled = true;
                info.options->disabledTooltip = "Turn on Modern Buttons to change this.";
            }
        })
        .Options(FloatSliderOptions().Min(50.0f).Max(175.0f).DefaultValue(100.0f).Step(1.0f).Format("%.0f%%").Tooltip(
            "Makes the badges smaller or larger without changing the items. To resize a whole button, use the HUD "
            "Editor."));
    menu->AddWidget(path, "Quick Items", WIDGET_SEPARATOR_TEXT);
    menu->AddWidget(path, "Quick Item Switching", WIDGET_CVAR_CHECKBOX)
        .CVar("gArtistHub.Hud.QuickItems")
        .Options(CheckboxOptions().Switch()
                     .Tooltip("Change items without opening the pause screen. Hold your Quick Items button and time "
                              "stops: pick with the stick, then press the item button you want it on. Up and down "
                              "switch between items and masks. Let go to carry on.")
                     .DefaultValue(false));
    menu->AddWidget(path, "Quick Items Button", WIDGET_CUSTOM)
        .CustomFunction([](WidgetInfo& info) {
            if (!CVarGetInteger("gArtistHub.Hud.QuickItems", 0)) {
                return;
            }
            auto pad = Ship::Context::GetRawInstance()->GetControlDeck()->GetControllerByPort(0);
            auto button = pad != nullptr ? pad->GetButton(BTN_CUSTOM_QUICK_ITEMS) : nullptr;
            std::string names;
            if (button != nullptr) {
                for (const auto& [id, mapping] : button->GetAllButtonMappings()) {
                    names += (names.empty() ? "" : ", ") + mapping->GetPhysicalInputName();
                }
            }
            if (names.empty()) {
                ImGui::TextWrapped(ICON_FA_EXCLAMATION_TRIANGLE
                                   " Choose a button first: Settings > Controls > Artist Hub Controls.");
            } else {
                ImGui::TextWrapped("Your Quick Items button: %s", names.c_str());
            }
        })
        .HideInSearch(true);
    menu->AddWidget(path, "Stay Open Without Holding", WIDGET_CVAR_CHECKBOX)
        .CVar("gArtistHub.Hud.QuickItemsStayOpen")
        .PreFunc([](WidgetInfo& info) {
            if (!CVarGetInteger("gArtistHub.Hud.QuickItems", 0)) {
                info.options->disabled = true;
                info.options->disabledTooltip = "Turn on Quick Item Switching to change this.";
            }
        })
        .Options(CheckboxOptions().Switch()
                     .Tooltip("Press the Quick Items button once to open the row, and again to close it.")
                     .DefaultValue(false));

    // Title cards.
    menu->AddSidebarEntry("Artist Hub", kPageTitleCards, 2, kGroupFonts);
    path = { "Artist Hub", kPageTitleCards, SECTION_COLUMN_1 };
    menu->AddWidget(path, "Font", WIDGET_SEPARATOR_TEXT);
    menu->AddWidget(path, "Title Card Font", WIDGET_CUSTOM).CustomFunction(DrawTitleFontPicker);
    menu->AddWidget(path, "Open Fonts Folder", WIDGET_BUTTON)
        .Callback([](WidgetInfo& info) {
            PhotoAlbum::OpenPath(TitleFonts::Folder());
        })
        .Options(ButtonOptions().Tooltip("Opens the folder your own title card fonts go in."));
    menu->AddWidget(path, "Font Folder Notes", WIDGET_CUSTOM).CustomFunction(DrawTitleFontFolder).HideInSearch(true);

    menu->AddWidget(path, "Banner", WIDGET_SEPARATOR_TEXT);
    menu->AddWidget(path, "Title Banner", WIDGET_CUSTOM).CustomFunction(DrawBannerPicker);
    menu->AddWidget(path, "Banner Size", WIDGET_CVAR_SLIDER_FLOAT)
        .CVar("gArtistHub.TitleCards.BannerSize")
        .PreFunc(BannerPictureOnly)
        .PostFunc(PreviewWhileChanging)
        .Options(FloatSliderOptions().Min(10.0f).Max(400.0f).DefaultValue(100.0f).Step(1.0f).Format("%.0f%%").Tooltip(
            "Scales the picture, keeping its shape. 100% is its pixel size on a 1080-pixel-tall screen."));
    menu->AddWidget(path, "Banner Offset X", WIDGET_CVAR_SLIDER_FLOAT)
        .CVar("gArtistHub.TitleCards.BannerOffsetX")
        .PreFunc(BannerPictureOnly)
        .PostFunc(PreviewWhileChanging)
        .Options(FloatSliderOptions().Min(-500.0f).Max(500.0f).DefaultValue(0.0f).Step(1.0f).Format("%.0f").Tooltip(
            "Moves the picture right (positive) or left from the text's centre, in thousandths of the screen "
            "height. Handy for speech-bubble tails."));
    menu->AddWidget(path, "Banner Offset Y", WIDGET_CVAR_SLIDER_FLOAT)
        .CVar("gArtistHub.TitleCards.BannerOffsetY")
        .PreFunc(BannerPictureOnly)
        .PostFunc(PreviewWhileChanging)
        .Options(FloatSliderOptions().Min(-500.0f).Max(500.0f).DefaultValue(0.0f).Step(1.0f).Format("%.0f").Tooltip(
            "Moves the picture down (positive) or up from the text's centre, in thousandths of the screen height."));
    menu->AddWidget(path, "Open Banners Folder", WIDGET_BUTTON)
        .Callback([](WidgetInfo& info) {
            PhotoAlbum::OpenPath(TitleFonts::BannerFolder());
        })
        .Options(ButtonOptions().Tooltip("Opens the folder your banner pictures go in."));
    menu->AddWidget(path, "Banner Notes", WIDGET_CUSTOM).CustomFunction(DrawBannerNotes).HideInSearch(true);

    // Text Style: how the chosen font is drawn (not used by the game's own title card).
    path.column = SECTION_COLUMN_2;
    menu->AddWidget(path, "Text Style", WIDGET_SEPARATOR_TEXT);
    AddTextStyleWidgets(path, TitleFonts::kTitleStyle, "Dawn of\" to \"The First Day");

    // Dialogue: what characters say, in a font of your own (the text boxes stay the game's).
    menu->AddSidebarEntry("Artist Hub", kPageDialogue, 2, kGroupFonts);
    path = { "Artist Hub", kPageDialogue, SECTION_COLUMN_1 };
    menu->AddWidget(path, "Font", WIDGET_SEPARATOR_TEXT);
    menu->AddWidget(path, "Custom Dialogue Text", WIDGET_CVAR_CHECKBOX)
        .CVar(TitleFonts::kDialogueOn)
        .Options(CheckboxOptions().Switch().DefaultValue(false).Tooltip(
            "Draws what characters say in the font, size and Text Style below. Coloured words and button "
            "icons keep the game's colours. Off: the game draws its own dialogue."));
    menu->AddWidget(path, "Dialogue Font", WIDGET_CUSTOM).CustomFunction(DrawDialogueFontPicker);
    menu->AddWidget(path, "Text Size", WIDGET_CVAR_SLIDER_FLOAT)
        .CVar(TitleFonts::kDialogueSize)
        .PostFunc(PreviewWhileChanging)
        .PreFunc([](WidgetInfo& info) {
            if (!CVarGetInteger(TitleFonts::kDialogueOn, 0)) {
                info.options->disabled = true;
                info.options->disabledTooltip = "Turn on Custom Dialogue Text to change this.";
            }
        })
        .Options(FloatSliderOptions().Min(60.0f).Max(160.0f).DefaultValue(100.0f).Step(1.0f).Format("%.0f%%").Tooltip(
            "Letter size, times the game's own. A line that would run past the text box shrinks to fit."));
    menu->AddWidget(path, "Dialogue Preview", WIDGET_CUSTOM).CustomFunction(DrawDialoguePreview).HideInSearch(true);
    menu->AddWidget(path, "Fonts come from the same fonts folder as Title Cards.", WIDGET_TEXT).HideInSearch(true);
    path.column = SECTION_COLUMN_2;
    menu->AddWidget(path, "Text Style", WIDGET_SEPARATOR_TEXT);
    AddTextStyleWidgets(path, TitleFonts::kDialogueStyle, "one line of dialogue to the next");

    // Photo Mode: the controls are on screen while it's open.
    menu->AddSidebarEntry("Artist Hub", kPagePhotoMode, 2);
    menu->FadeWhileDragging("Artist Hub", kPagePhotoMode, PhotoMode_IsOpen);
    path = { "Artist Hub", kPagePhotoMode, SECTION_COLUMN_1 };
    SectionTitle(path, "Photo Mode");
    menu->AddWidget(path, "Stops the world and hides the HUD, and the camera moves like Blender's viewport. Ctrl + Space "
                          "lets the world move again: a controller then moves Link, and the mouse and keyboard keep "
                          "the camera. F10 records a video, in photo mode or while you play.",
                    WIDGET_TEXT)
        .HideInSearch(true);
    menu->AddWidget(path, "Start Photo Mode", WIDGET_BUTTON)
        .PreFunc([](WidgetInfo& info) {
            info.name = PhotoMode_IsOpen() ? "Leave Photo Mode" : "Start Photo Mode";
            if (gPlayState == nullptr) {
                info.options->disabled = true;
                info.options->disabledTooltip = "Load a save first.";
            }
        })
        .Callback([](WidgetInfo& info) {
            PhotoMode::Toggle();
            const auto window = Ship::Context::GetRawInstance()->GetWindow();
            window->GetGui()->GetMenu()->ToggleVisibility();
            window->GetMouseStateManager()->UpdateMouseCapture();
        })
        .Options(ButtonOptions().Tooltip("F3 does the same without opening the menu."));
    SectionTitle(path, "Lens");
    auto& lens = Slider(path, "Focal Length", CVAR_PHOTO_LENS, PHOTO_LENS_MIN, PHOTO_LENS_MAX, PHOTO_LENS_DEFAULT,
           "Wide lenses (low numbers) come close and show a lot of the background. Long ones stand back, flatten "
           "faces and bring the background nearer. What's in focus keeps its size. In photo mode, F does the same "
           "with the mouse wheel.");
    lens.PreFunc([](WidgetInfo& info) {
            if (!PhotoMode_IsOpen()) {
                info.options->disabled = true;
                info.options->disabledTooltip = "Start photo mode to change this.";
            }
        });
    std::static_pointer_cast<FloatSliderOptions>(lens.options)->Step(1.0f).Format("%.0f mm");
    SectionTitle(path, "Spinning Camera");
    menu->AddWidget(path, "Start Spinning", WIDGET_BUTTON)
        .PreFunc([](WidgetInfo& info) {
            info.name = PhotoMode::IsSpinning() ? "Stop Spinning" : "Start Spinning";
            if (!PhotoMode_IsOpen()) {
                info.options->disabled = true;
                info.options->disabledTooltip = "Start photo mode first.";
            }
        })
        .Callback([](WidgetInfo& info) { PhotoMode::ToggleSpin(); })
        .Options(ButtonOptions().Tooltip("The camera circles Link, to show him from every side. You can still zoom, "
                                         "tilt and pan. In photo mode, R does the same."));
    WholeSlider(path, "Seconds for One Turn", CVAR_PHOTO_SPIN_SECONDS, PHOTO_SPIN_MIN, PHOTO_SPIN_MAX, PHOTO_SPIN_DEFAULT,
                "%.0f s",
                "How long the camera takes to go around once. While it spins, click the mouse wheel and turn it to "
                "change this.", nullptr, nullptr);
    menu->AddWidget(path, "Spin the Other Way", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_PHOTO_SPIN_LEFT)
        .Options(CheckboxOptions().Switch().Tooltip("The camera circles in the other direction."));
    SectionTitle(path, "Following Link");
    menu->AddWidget(path, "Follow Button", WIDGET_CVAR_COMBOBOX)
        .CVar(CVAR_PHOTO_FOLLOW_BUTTON)
        .Options(ComboboxOptions()
                     .ComboMap(&PhotoMode::FollowButtons())
                     .DefaultIndex(PHOTO_FOLLOW_BUTTON_DEFAULT)
                     .Tooltip("While the world moves in photo mode, this controller button makes the camera follow "
                              "Link, as it does while you play, and again stops it. The right stick then turns around "
                              "him. The button doesn't reach Link while photo mode is open. L on the keyboard does "
                              "the same."));
    SectionTitle(path, "Depth of Field");
    const char* dofOff = "Turn on Depth of Field to change this.";
    Checkbox(path, "Depth of Field", CVAR_PHOTO_DOF,
             "Blurs what's nearer or further away than what's in focus. In photo mode, click on something to focus on "
             "it. Only in photo mode, and not while MSAA is on.");
    Slider(path, "Blur", CVAR_PHOTO_BLUR, 0.0f, 1.0f, PHOTO_BLUR_DEFAULT, "How soft everything out of focus gets.",
           CVAR_PHOTO_DOF, dofOff);
    WholeSlider(path, "Sharp Range", CVAR_PHOTO_SHARP, 0.0f, 300.0f, PHOTO_SHARP_DEFAULT, "%.0f",
                "How far in front of and behind the focus things stay sharp. Link is about 45 tall.", CVAR_PHOTO_DOF,
                dofOff);
    SectionTitle(path, "Controller");
    menu->AddWidget(path,
                    "A: take a photo. X: focus on the middle. Y: spin. Press the right stick: start or stop a video. Left stick: fly. Right stick: look around. Triggers: "
                    "down and up. Shoulder buttons: slower and faster. B: leave.",
                    WIDGET_TEXT)
        .HideInSearch(true);
    path.column = SECTION_COLUMN_2;
    SectionTitle(path, "Album");
    menu->AddWidget(path, "Show, Sort by Date, Open Folder", WIDGET_CUSTOM).CustomFunction(DrawAlbumBar);
    menu->AddWidget(path, "Photos", WIDGET_CUSTOM)
        .CustomFunction([](WidgetInfo& info) { PhotoAlbum::Draw(); })
        .HideInSearch(true);

    // Fine Tuning: mod materials, texture packs, footsteps, the pause menu and views.
    menu->AddSidebarEntry("Artist Hub", kPageFineTuning, 1);
    menu->FadeWhileDragging("Artist Hub", kPageFineTuning);
    path = { "Artist Hub", kPageFineTuning, SECTION_COLUMN_1 };
    SectionTitle(path, "Textures");
    menu->AddWidget(path, "Mod Materials", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_FX("Materials"))
        .Options(CheckboxOptions().Switch()
                     .Tooltip("Normal, metal, roughness and emission maps on materials made in Blender. Nothing changes "
                              "without a mod that has them.")
                     .DefaultValue(true));
    menu->AddWidget(path, "Shine", WIDGET_CVAR_SLIDER_FLOAT)
        .CVar(CVAR_FX("Shine"))
        .PreFunc([](WidgetInfo& info) {
            if (!CVarGetInteger(CVAR_FX("Materials"), 1)) {
                info.options->disabled = true;
                info.options->disabledTooltip = "Turn on Mod Materials to change this.";
            }
        })
        .Options(FloatSliderOptions()
                     .Min(0.0f)
                     .Max(2.0f)
                     .DefaultValue(cel.shine)
                     .Step(0.01f)
                     .Format("%.2f")
                     .Tooltip("How strongly shiny and metal surfaces reflect light."));

    menu->AddWidget(path, "Texture Packs", WIDGET_SEPARATOR_TEXT);
    menu->AddWidget(path, "Match HD Texture Pack", WIDGET_CVAR_CHECKBOX)
        .CVar("gArtistHub.MatchHdTextures")
        .Options(CheckboxOptions().Switch()
                     .Tooltip("With an HD texture pack (such as MM Reloaded), draws the Artist Hub's own titles and "
                              "labels on the pause screen at the pack's size, on its pictures, so they look as sharp "
                              "as the rest. Takes effect the next time you pause.")
                     .DefaultValue(false));

    path.column = SECTION_COLUMN_2;
    SectionTitle(path, "Realistic Footsteps");
    Checkbox(path, "Realistic Footsteps", "gArtistHub.VariedFootsteps",
             "Each of Link's footsteps sounds slightly higher or lower than the last, so they don't sound the same "
             "over and over.");

    SectionTitle(path, "Ocarina");
    Checkbox(path, "Ocarina Camera", CVAR_OCARINA_CAMERA,
             "While Link plays the ocarina, the camera looks at him from above, clear of tall grass, and goes round "
             "him very slowly.", true);

    SectionTitle(path, "Pause Menu");
    Checkbox(path, "Blur Behind the Pause Menu", CVAR_FX("PauseBlur"),
             "Softly blurs the world while the game is paused.", true);
    Slider(path, "Pause Blur Strength", CVAR_FX("PauseBlurStrength"), PAUSE_BLUR_WEAKEST, PAUSE_BLUR_STRONGEST,
           PAUSE_BLUR_DEFAULT, "How blurry the world behind the pause menu is. Takes effect the next time you pause.",
           CVAR_FX("PauseBlur"), "Turn on Blur Behind the Pause Menu to change this.");
    SectionTitle(path, "Views");
    static const std::unordered_map<int32_t, const char*> sViews = {
        { 0, "As Usual" }, { 1, "Wireframe" }, { 2, "Normals" }, { 3, "Lighting Only" }
    };
    menu->AddWidget(path, "World View", WIDGET_CVAR_COMBOBOX)
        .CVar("gArtistHub.View")
        .Options(ComboboxOptions()
                     .ComboMap(&sViews)
                     .DefaultIndex(0)
                     .Tooltip("Shows the world another way while you play, to check your models. Wireframe: only the "
                              "edges of every triangle, fainter further away. Normals: which way each surface faces, "
                              "coloured like a normal map (facing you blue, up green, right red). Lighting Only: every "
                              "texture plain grey, so you see just the light and the vertex colours. The HUD and menus "
                              "stay as usual."));
    // Sets the Collision Viewer (Developer Tools) for the scenery and the things that move with it.
    static const std::unordered_map<int32_t, const char*> sCollision = { { 0, "Off" },
                                                                          { 1, "Solid" },
                                                                          { 2, "See-Through" } };
    menu->AddWidget(path, "Collision", WIDGET_CVAR_COMBOBOX)
        .CVar("gArtistHub.Collision")
        .Callback([](WidgetInfo& info) {
            const int32_t how = CVarGetInteger("gArtistHub.Collision", 0);
            CVarSetInteger("gCollisionViewer.Enabled", how != 0);
            CVarSetInteger("gCollisionViewer.SceneCollisionMode", how);
            CVarSetInteger("gCollisionViewer.BGActorsCollisionMode", how);
        })
        .Options(ComboboxOptions()
                     .ComboMap(&sCollision)
                     .DefaultIndex(0)
                     .Tooltip("Draws what Link can stand on and bump into, coloured by kind of surface: the ground, "
                              "walls, slopes, ways out and more. See-Through lets you compare it with the models. The "
                              "Collision Viewer under Developer Tools has more choices and the colours."));

    // General: what isn't about the picture. Last in the sidebar.
    menu->AddSidebarEntry("Artist Hub", kPageOther, 1);
    path = { "Artist Hub", kPageOther, SECTION_COLUMN_1 };
    SectionTitle(path, "Live Reload");
    menu->AddWidget(path, "Watch My Mods", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_LIVE_RELOAD)
        .Options(CheckboxOptions().Switch().DefaultValue(true).Tooltip(
            "Export a mod again while the game runs, and its textures, normal maps, painted grass and water change "
            "a moment later. For changed models or collision, or a mod that's new, restart the game."));
    menu->AddWidget(path, "Check Now", WIDGET_BUTTON)
        .Callback([](WidgetInfo& info) { LiveReload::CheckNow(); })
        .Options(ButtonOptions().Tooltip("Looks for changed mods once, also while watching is off."));
    SectionTitle(path, "Enemies");
    menu->AddWidget(path, "Hide Enemies", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_PHOTO_HIDE_ENEMIES)
        .Options(CheckboxOptions().Switch().Tooltip(
            "Enemies disappear and leave you alone while you play, so you can look around and take pictures. They're "
            "back when you turn it off. Bosses stay. Doors that open once the enemies are beaten stay shut."));
    SectionTitle(path, "Problem Log");
    menu->AddWidget(path, "Keep a Log", WIDGET_CVAR_CHECKBOX)
        .CVar(HubLog::kOn)
        .Options(CheckboxOptions().Switch()
                     .Tooltip("Notes the frame rate, every stutter and what caused it, and each setting you change. It "
                              "stays on your computer; attach it when you report a problem.")
                     .DefaultValue(true));
    menu->AddWidget(path, "Open Log Folder", WIDGET_BUTTON)
        .Callback([](WidgetInfo& info) {
            PhotoAlbum::OpenPath(HubLog::File().parent_path());
        })
        .Options(ButtonOptions().Tooltip("Opens the folder with \"Artist Hub.log\" in it."));
}

RegisterMenuInitFunc sInitEffectsMenu(RegisterEffectsMenu);

} // namespace
