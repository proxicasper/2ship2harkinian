#include "Effects.h"

#include <cmath>
#include <unordered_map>
#include <vector>
#include <string>
#include <fast/PostFx.h>
#include <libultraship/bridge/consolevariablebridge.h>
#include "2s2h/BenGui/BenMenu.h"
#include "2s2h/BenGui/MenuTypes.h"
#include "2s2h/BenGui/UIWidgets.hpp"

extern "C" {
#include "macros.h"
#include "regs.h"
#include "2s2h/framebuffer_effects.h"
}

#define CVAR_FX(name) "gArtistHub.Effects." name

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

// The sun's direction in the skybox's own space (the sky's clouds are drawn in that space),
// fading out as it sets below the horizon.
void SetSun(Fast::PostFxSettings& s, PlayState* play) {
    Vec3f sun = play->envCtx.sunPos;
    Vec3f local;
    const SkyboxContext& sky = play->skyboxCtx;
    Matrix_Push();
    Matrix_RotateZF(-sky.rot.z, MTXMODE_NEW);
    Matrix_RotateYF(-sky.rot.y, MTXMODE_APPLY);
    Matrix_RotateXFApply(-sky.rot.x);
    Matrix_MultVec3f(&sun, &local);
    Matrix_Pop();
    float v[3] = { local.x, local.y, local.z };
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l < 1e-3f || play->envCtx.sunDisabled) {
        s.sunVisible = 0.0f;
        return;
    }
    for (int i = 0; i < 3; i++) {
        s.sunDirection[i] = v[i] / l;
    }
    float t = (s.sunDirection[1] + 0.06f) / 0.10f;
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

void ReadSettings(Fast::PostFxSettings& s) {
    const Fast::PostFxSettings d; // defaults
    s.bloom = CVarGetInteger(CVAR_FX("Bloom"), 0);
    s.bloomStrength = CVarGetFloat(CVAR_FX("BloomStrength"), d.bloomStrength);
    s.bloomThreshold = CVarGetFloat(CVAR_FX("BloomThreshold"), d.bloomThreshold);
    s.bloomRadius = CVarGetFloat(CVAR_FX("BloomRadius"), d.bloomRadius);
    s.ambientOcclusion = CVarGetInteger(CVAR_FX("AmbientOcclusion"), 0);
    s.aoStrength = CVarGetFloat(CVAR_FX("AOStrength"), d.aoStrength);
    s.aoRadius = CVarGetFloat(CVAR_FX("AORadius"), d.aoRadius);
    s.haze = CVarGetInteger(CVAR_FX("Haze"), 0);
    s.hazeAmount = CVarGetFloat(CVAR_FX("HazeAmount"), d.hazeAmount);
    s.hazeDistance = CVarGetFloat(CVAR_FX("HazeDistance"), d.hazeDistance);
    s.hazeStart = CVarGetFloat(CVAR_FX("HazeStart"), d.hazeStart);

    // Casper's Look: the tuned grade, scaled as a whole by one dial.
    s.grading = CVarGetInteger(CVAR_FX("Look"), 0);
    const float look = CVarGetFloat(CVAR_FX("LookStrength"), 1.0f);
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

    // Lightroom-style adjustments (menu values -100..100, exposure in stops).
    s.exposure = CVarGetFloat(CVAR_FX("Exposure"), 0.0f);
    s.contrast = CVarGetFloat(CVAR_FX("Contrast"), 0.0f) / 100.0f;
    s.highlightsAdjust = CVarGetFloat(CVAR_FX("AdjustHighlights"), 0.0f) / 100.0f;
    s.shadows = CVarGetFloat(CVAR_FX("Shadows"), 0.0f) / 100.0f;
    s.whites = CVarGetFloat(CVAR_FX("Whites"), 0.0f) / 100.0f;
    s.blacks = CVarGetFloat(CVAR_FX("Blacks"), 0.0f) / 100.0f;
    s.temperature = CVarGetFloat(CVAR_FX("Temperature"), 0.0f) / 100.0f;
    s.tint = CVarGetFloat(CVAR_FX("Tint"), 0.0f) / 100.0f;
    s.vibrance = CVarGetFloat(CVAR_FX("Vibrance"), 0.0f) / 100.0f;
    s.saturationAdjust = CVarGetFloat(CVAR_FX("AdjustSaturation"), 0.0f) / 100.0f;
    // Like a photo editor: no switch, the adjustments apply as soon as one moves off 0.
    s.adjust = s.exposure != 0.0f || s.contrast != 0.0f || s.highlightsAdjust != 0.0f || s.shadows != 0.0f ||
               s.whites != 0.0f || s.blacks != 0.0f || s.temperature != 0.0f || s.tint != 0.0f ||
               s.vibrance != 0.0f || s.saturationAdjust != 0.0f;
    for (int i = 0; i < 8; i++) {
        s.mixHue[i] = CVarGetFloat(kMixerCVars[0][i], 0.0f) / 100.0f;
        s.mixSaturation[i] = CVarGetFloat(kMixerCVars[1][i], 0.0f) / 100.0f;
        s.mixLuminance[i] = CVarGetFloat(kMixerCVars[2][i], 0.0f) / 100.0f;
        s.adjust = s.adjust || s.mixHue[i] != 0.0f || s.mixSaturation[i] != 0.0f || s.mixLuminance[i] != 0.0f;
    }
}

const char* const kAdjustmentCVars[] = {
    CVAR_FX("Exposure"), CVAR_FX("Contrast"),    CVAR_FX("AdjustHighlights"), CVAR_FX("Shadows"),
    CVAR_FX("Whites"),   CVAR_FX("Blacks"),      CVAR_FX("Temperature"),      CVAR_FX("Tint"),
    CVAR_FX("Vibrance"), CVAR_FX("AdjustSaturation"),
};

} // namespace

extern "C" void ArtistHubEffects_OnWorldDrawn(PlayState* play) {
    Fast::PostFxSettings& s = Fast::GetPostFxSettings();
    ReadSettings(s);
    s.worldFrame++;
    s.active = true;
    s.freezeDepth = R_PAUSE_BG_PRERENDER_STATE == PAUSE_BG_PRERENDER_PROCESS ||
                    R_PAUSE_BG_PRERENDER_STATE == PAUSE_BG_PRERENDER_READY;

    float hours = (float)gSaveContext.save.time * (24.0f / 65536.0f);
    float golden = HourWeight(hours, 17.5f, 1.5f);
    float dawn = HourWeight(hours, 6.5f, 1.25f);
    s.skyAmount = s.grading ? s.goldenHour : 0.0f; // the Look strength, before the clock weights
    s.goldenHour *= golden > dawn ? golden : dawn;
    s.night *= NightWeight(hours);

    // Overcast eases in and out over a couple of seconds when rain starts or stops.
    static float sOvercast = 0.0f;
    float rain = play->envCtx.precipitation[PRECIP_RAIN_CUR] != 0 ? 1.0f : 0.0f;
    sOvercast += (rain - sOvercast) * 0.02f;
    SetSkyForHour(s, hours, sOvercast);
    s.starsVisible = NightWeight(hours) * (1.0f - sOvercast);
    SetSun(s, play);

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

extern "C" int ArtistHubEffects_DrawsSky(void) {
    const Fast::PostFxSettings& s = Fast::GetPostFxSettings();
    return (sSkyDrawn || s.skySnapshotFb >= 0) && s.Any() && s.grading && s.skyAmount > 0.0f && s.haveCamera;
}

extern "C" void ArtistHubEffects_OnSkyDrawn(PlayState* play) {
    const Fast::PostFxSettings& s = Fast::GetPostFxSettings();
    if (!s.Any() || !s.grading || gSaveContext.gameMode != GAMEMODE_NORMAL) {
        return;
    }
    if (sSkySnapshotFb == -1) {
        sSkySnapshotFb = gfx_create_framebuffer(SCREEN_WIDTH, SCREEN_HEIGHT, SCREEN_WIDTH, SCREEN_HEIGHT, true,
                                                false);
    }
    OPEN_DISPS(play->state.gfxCtx);
    Gfx* gfx = POLY_OPA_DISP;
    FB_CopyToFramebuffer(&gfx, 0, sSkySnapshotFb, false, NULL);
    POLY_OPA_DISP = gfx;
    CLOSE_DISPS(play->state.gfxCtx);
    sSkyDrawn = true;
}

namespace {

using namespace UIWidgets;

// A section's on/off switch. When sections stack in one column (big menu text, narrow window),
// a gap above the switch keeps each section apart; at the top of a column it needs none.
void Checkbox(WidgetPath& path, const char* label, const char* cvar, const char* tooltip) {
    BenGui::mBenMenu->AddWidget(path, label, WIDGET_CVAR_CHECKBOX)
        .CVar(cvar)
        .PreFunc([](WidgetInfo& info) {
            if (ImGui::GetCursorPosY() > ImGui::GetStyle().WindowPadding.y + 1.0f) {
                ImGui::Dummy(ImVec2(0.0f, ImGui::GetFontSize() * 1.2f));
            }
        })
        .Options(CheckboxOptions().Tooltip(tooltip).DefaultValue(false));
}

// Each section setting's CVar -> its section switch's CVar and the "turn it on" tooltip.
std::unordered_map<std::string, std::pair<const char*, const char*>>& SectionSwitches() {
    static std::unordered_map<std::string, std::pair<const char*, const char*>> sSwitches;
    return sSwitches;
}

// A setting of the section headed by the switch `switchCvar`: greyed out while the switch is off,
// with `offTooltip` saying why.
void Slider(WidgetPath& path, const char* label, const char* cvar, float min, float max, float def,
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
            if (!CVarGetInteger(switchCvar, 0)) {
                info.options->disabled = true;
                info.options->disabledTooltip = offTooltip;
            }
        });
    }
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

// Row of 8 colour dots choosing the colour shown in the Colour view. The chosen dot is filled
// with a light ring around it (the others are outlines), so the choice doesn't rely on colour.
void DrawMixerColourDots(WidgetInfo& info) {
    if (CVarGetInteger(CVAR_FX("MixerMode"), MIXER_VIEW_COLOUR) != MIXER_VIEW_COLOUR) {
        return;
    }
    const int chosen = CVarGetInteger(CVAR_FX("MixerColour"), 0);
    const float size = ImGui::GetFrameHeight();
    const float avail = ImGui::GetContentRegionAvail().x;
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
            ImGui::SetTooltip("%s", kMixerColours[i]);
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

void RegisterEffectsMenu() {
    const Fast::PostFxSettings d;
    auto& menu = BenGui::mBenMenu;
    menu->AddMenuEntry("Artist Hub", "gSettings.Menu.ArtistHubSidebarSection");

    // Screen effects: one effect per column; its switch heads the column.
    menu->AddSidebarEntry("Artist Hub", "Screen Effects", 3);
    WidgetPath path = { "Artist Hub", "Screen Effects", SECTION_COLUMN_1 };
    Checkbox(path, "Bloom", CVAR_FX("Bloom"), "A soft glow around bright parts of the world. The HUD never glows.");
    Slider(path, "Glow Strength", CVAR_FX("BloomStrength"), 0.0f, 1.0f, d.bloomStrength, "How bright the glow is.", CVAR_FX("Bloom"),
           "Turn on Bloom to change this.");
    Slider(path, "Glow Threshold", CVAR_FX("BloomThreshold"), 0.0f, 1.0f, d.bloomThreshold,
           "How bright something must be to glow. Higher: only the brightest things glow.", CVAR_FX("Bloom"),
           "Turn on Bloom to change this.");
    Slider(path, "Glow Spread", CVAR_FX("BloomRadius"), 0.0f, 1.0f, d.bloomRadius, "How far the glow spreads.", CVAR_FX("Bloom"),
           "Turn on Bloom to change this.");

    path.column = SECTION_COLUMN_2;
    Checkbox(path, "Ambient Occlusion", CVAR_FX("AmbientOcclusion"),
             "Soft shadows in corners and creases. Turns off while MSAA is on.");
    Slider(path, "Shadow Strength", CVAR_FX("AOStrength"), 0.0f, 2.0f, d.aoStrength, "How dark the shadows get.", CVAR_FX("AmbientOcclusion"),
           "Turn on Ambient Occlusion to change this.");
    Slider(path, "Shadow Radius", CVAR_FX("AORadius"), 1.0f, 32.0f, d.aoRadius,
           "How far the shadows reach, in game units.", CVAR_FX("AmbientOcclusion"),
           "Turn on Ambient Occlusion to change this.");

    path.column = SECTION_COLUMN_3;
    Checkbox(path, "Distance Haze", CVAR_FX("Haze"),
             "Far-away scenery fades into blue haze (indigo at night). Turns off while MSAA is on.");
    Slider(path, "Haze Amount", CVAR_FX("HazeAmount"), 0.0f, 1.0f, d.hazeAmount, "The most haze anything gets.", CVAR_FX("Haze"),
           "Turn on Distance Haze to change this.");
    Slider(path, "Haze Start", CVAR_FX("HazeStart"), 0.0f, 6000.0f, d.hazeStart,
           "How far away the haze begins, in game units.", CVAR_FX("Haze"),
           "Turn on Distance Haze to change this.");
    Slider(path, "Haze Falloff", CVAR_FX("HazeDistance"), 100.0f, 12000.0f, d.hazeDistance,
           "How gradually the haze thickens past its start. Higher: more gradual.", CVAR_FX("Haze"),
           "Turn on Distance Haze to change this.");

    // Colour: the finished look, then photo-editor adjustments grouped like Lightroom's.
    menu->AddSidebarEntry("Artist Hub", "Colour", 3);
    path = { "Artist Hub", "Colour", SECTION_COLUMN_1 };
    Checkbox(path, "Casper's Look", CVAR_FX("Look"),
             "A finished colour grade: richer colours, warm light at dusk and dawn, purple shadows at night. "
             "Also replaces the sky with a more modern, appealing one: smooth colours through the day, "
             "drifting clouds and a bright sun.");
    Slider(path, "Look Strength", CVAR_FX("LookStrength"), 0.0f, 1.0f, 1.0f, "How much of the look to apply.", CVAR_FX("Look"),
           "Turn on Casper's Look to change this.");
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
        .Options(ButtonOptions().Tooltip("Sets every Light and Colour slider back to 0."));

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
        .Options(ButtonOptions().Tooltip("Sets every colour's hue, saturation and luminance back to 0."));

    // Title cards.
    menu->AddSidebarEntry("Artist Hub", "Title Cards", 1);
    path = { "Artist Hub", "Title Cards", SECTION_COLUMN_1 };
    menu->AddWidget(path, "Hylia Serif Title Cards", WIDGET_CVAR_CHECKBOX)
        .CVar("gArtistHub.TitleCards.HyliaSerif")
        .Options(CheckboxOptions()
                     .Tooltip("Area names and \"Dawn of the First Day\" in the Hylia Serif font. Needs the font: put "
                              "HyliaSerifBeta-Regular.otf in a fonts folder next to the game (or in a mod at "
                              "fonts/HyliaSerifBeta-Regular.otf) and restart.")
                     .DefaultValue(true));
    menu->AddWidget(path, "Hide Title Banner", WIDGET_CVAR_CHECKBOX)
        .CVar("gArtistHub.TitleCards.HideBanner")
        .Options(CheckboxOptions().Tooltip("No purple banner behind Hylia Serif title cards.").DefaultValue(true));
}

RegisterMenuInitFunc sInitEffectsMenu(RegisterEffectsMenu);

} // namespace
