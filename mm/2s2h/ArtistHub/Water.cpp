#include "Water.h"
#include "Effects.h"
#include "PaintedGrass.h"

#include <algorithm>
#include <cmath>

#include <libultraship/bridge/consolevariablebridge.h>
#include "fast/Water.h"

extern "C" {
#include "functions.h"
#include "macros.h"
#include "variables.h"
}

namespace {

float Amount(const char* cvar, float standard) {
    return std::clamp(CVarGetFloat(cvar, standard), 0.0f, 1.0f);
}

// Low mist rolls over water underground, and over the laundry pool at night.
void AddMistOverWater(PlayState* play, const Fast::WaterField& field) {
    float much = Amount(CVAR_WATER("Mist"), 0.5f);
    float zenith[3], horizon[3];
    if (ArtistHubEffects_SkyColors(play, zenith, horizon)) {
        if (play->sceneId != SCENE_ALLEY) {
            return;
        }
        const float hour = gSaveContext.save.time * (24.0f / 65536.0f);
        much *= std::clamp(hour > 12.0f ? (hour - 18.0f) / 1.5f : (6.5f - hour) / 1.5f, 0.0f, 1.0f);
    }
    if (much <= 0.0f) {
        return;
    }
    for (int i = 0; i < play->colCtx.colHeader->numWaterBoxes; i++) {
        const WaterBox& box = play->colCtx.colHeader->waterBoxes[i];
        const int room = WATERBOX_ROOM(box.properties);
        if (room != WATERBOX_ROOM_ALL && room != play->roomCtx.curRoom.num) {
            continue;
        }
        const Fast::WaterArea& area = field.areas[i];
        Fast::MistBank bank{ area.left, area.right, area.back, area.front, area.surface, area.surface + 85.0f };
        bank.thick = 0.018f * much;
        for (int c = 0; c < 3; c++) {
            bank.color[c] = std::min(0.2f + 0.75f * field.light[c], 0.92f);
        }
        Fast::GetMist().push_back(bank);
    }
}

} // namespace

extern "C" int ArtistHubMist_Add(PlayState* play, const Vec3f* foot, float radius, float height, const u8 color[3]) {
    const float much = Amount(CVAR_WATER("Mist"), 0.5f);
    if (!CVarGetInteger(CVAR_WATER(""), 0) || much <= 0.0f) {
        return 0;
    }
    Fast::MistBank bank{ foot->x - radius, foot->x + radius, foot->z - radius,
                         foot->z + radius, foot->y,          foot->y + height };
    bank.round = true;
    bank.thick = 0.01f * much;
    for (int c = 0; c < 3; c++) {
        bank.color[c] = color[c] / 255.0f;
    }
    Fast::GetMist().push_back(bank);
    return 1;
}

extern "C" void ArtistHubMist_Draw(PlayState* play) {
    if (Fast::GetMist().empty()) {
        return;
    }
    OPEN_DISPS(play->state.gfxCtx);
    gDPSunShadows(POLY_XLU_DISP++, G_SUNSHADOWS_MIST);
    CLOSE_DISPS(play->state.gfxCtx);
}

extern "C" void ArtistHubWater_Begin(PlayState* play) {
    Fast::WaterField& field = Fast::GetWaterField();
    const Fast::WaterField standard;
    field.areas.clear();
    Fast::GetMist().clear();
    const CollisionHeader* scene = play->colCtx.colHeader;
    if (!CVarGetInteger(CVAR_WATER(""), 0) || scene == nullptr || scene->waterBoxes == nullptr) {
        return;
    }
    for (int i = 0; i < scene->numWaterBoxes; i++) {
        const WaterBox& box = scene->waterBoxes[i];
        field.areas.push_back({ (float)box.minPos.x, (float)box.minPos.x + box.xLength, (float)box.minPos.z,
                                (float)box.minPos.z + box.zLength, (float)box.minPos.y });
    }
    if (field.areas.empty()) {
        return;
    }
    // The floors are looked up once, the water can rise and fall.
    static const CollisionHeader* sScene = nullptr;
    static int sSceneId = -1;
    static s16 sSurface = 0;
    if (sScene != scene || sSceneId != play->sceneId || sSurface != scene->waterBoxes[0].minPos.y) {
        sScene = scene;
        sSceneId = play->sceneId;
        sSurface = scene->waterBoxes[0].minPos.y;
        field.floors.clear();
        for (int i = 0; i < scene->numPolygons; i++) {
            const CollisionPoly& poly = scene->polyList[i];
            if (poly.normal.y < 0x7F00) {
                continue;
            }
            const Vec3s* corners[3] = { &scene->vtxList[COLPOLY_VTX_INDEX(poly.flags_vIA)],
                                        &scene->vtxList[COLPOLY_VTX_INDEX(poly.flags_vIB)],
                                        &scene->vtxList[COLPOLY_VTX_INDEX(poly.vIC)] };
            for (const Fast::WaterArea& area : field.areas) {
                if (fabsf(corners[0]->y - area.surface) < 5.0f) {
                    Fast::WaterField::Floor floor;
                    for (int k = 0; k < 3; k++) {
                        floor.x[k] = corners[k]->x;
                        floor.z[k] = corners[k]->z;
                    }
                    field.floors.push_back(floor);
                    break;
                }
            }
        }
    }
    field.darkness = Amount(CVAR_WATER("Darkness"), standard.darkness);
    field.ripples = Amount(CVAR_WATER("Ripples"), standard.ripples);
    field.reflections = Amount(CVAR_WATER("Reflections"), standard.reflections);
    field.glints = Amount(CVAR_WATER("Glints"), standard.glints);
    field.foam = Amount(CVAR_WATER("Foam"), standard.foam);
    field.painted = Amount(CVAR_WATER("Painted"), standard.painted);
    // Where the palm trees are.
    field.tropical = play->sceneId == SCENE_30GYOSON || play->sceneId == SCENE_31MISAKI;
    // Only the sea washes up the shore; pools, ponds and rivers lie still at their edges.
    field.waves = field.tropical;
    const float toward = CVarGetFloat(CVAR_GRASS_WIND_DIRECTION, GRASS_WIND_DIRECTION_DEFAULT) * (float)M_PI / 180.0f;
    field.wind[0] = sinf(toward);
    field.wind[1] = cosf(toward);

    const LightParams* lights[2] = { &play->envCtx.dirLight1.params, &play->envCtx.dirLight2.params };
    float strongest = -1.0f;
    for (int c = 0; c < 3; c++) {
        field.light[c] = play->lightCtx.ambientColor[c] / 255.0f;
    }
    for (int i = 0; i < 2; i++) {
        float to[3], color[3];
        ArtistHubEffects_LightDirection(lights[i], to);
        for (int c = 0; c < 3; c++) {
            color[c] = lights[i]->dir.color[c] / 255.0f;
            field.light[c] += color[c] * std::max(to[1], 0.0f);
        }
        const float level = (color[0] + color[1] + color[2]) * std::max(to[1], 0.0f);
        if (level > strongest) {
            strongest = level;
            std::copy(to, to + 3, field.toSun);
            std::copy(color, color + 3, field.sun);
        }
    }
    for (float& c : field.light) {
        c = std::min(c, 1.0f);
    }
    if (!ArtistHubEffects_SkyColors(play, field.zenith, field.horizon)) {
        // Under a ceiling there's only a dim room to reflect, and no sun.
        for (int c = 0; c < 3; c++) {
            field.zenith[c] = field.horizon[c] = field.light[c] * 0.3f;
            field.sun[c] *= 0.3f;
        }
    }
    AddMistOverWater(play, field);
    OPEN_DISPS(play->state.gfxCtx);
    gDPSunShadows(POLY_OPA_DISP++, G_SUNSHADOWS_WATER_FIND_SOLID);
    gDPSunShadows(POLY_XLU_DISP++, G_SUNSHADOWS_WATER_FIND);
    CLOSE_DISPS(play->state.gfxCtx);
}

extern "C" void ArtistHubWater_Draw(PlayState* play) {
    if (Fast::GetWaterField().areas.empty()) {
        return;
    }
    OPEN_DISPS(play->state.gfxCtx);
    gDPSunShadows(POLY_XLU_DISP++, G_SUNSHADOWS_WATER);
    CLOSE_DISPS(play->state.gfxCtx);
}
