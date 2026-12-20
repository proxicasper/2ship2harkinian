#include "Water.h"
#include "Effects.h"
#include "PaintedGrass.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>

#include <ship/Context.h>
#include <ship/resource/ResourceManager.h>
#include <ship/resource/archive/ArchiveManager.h>
#include <ship/resource/type/Blob.h>
#include <spdlog/spdlog.h>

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

// How poisoned Woodfall's water is. Once the curse is lifted that wears off, instead of being gone from one moment to
// the next.
float Poison(PlayState* play) {
    static float sPoison = 0.0f;
    static int sScene = -1;
    const float poison =
        play->sceneId == SCENE_21MITURINMAE && !CHECK_WEEKEVENTREG(WEEKEVENTREG_CLEARED_WOODFALL_TEMPLE) ? 1.0f : 0.0f;
    if (sScene != play->sceneId) {
        sScene = play->sceneId;
        sPoison = poison;
    }
    sPoison += std::clamp(poison - sPoison, -0.005f, 0.005f);
    return sPoison;
}

// Low mist rolls over water underground, over the laundry pool at night, and over Woodfall's poison.
void AddMistOverWater(PlayState* play, const Fast::WaterField& field) {
    const bool woodfall = play->sceneId == SCENE_21MITURINMAE;
    float much = Amount(CVAR_WATER("Mist"), 0.5f);
    float zenith[3], horizon[3];
    if (ArtistHubEffects_SkyColors(play, zenith, horizon)) {
        if (woodfall) {
            much *= field.poison;
        } else if (play->sceneId == SCENE_ALLEY) {
            const float hour = gSaveContext.save.time * (24.0f / 65536.0f);
            much *= std::clamp(hour > 12.0f ? (hour - 18.0f) / 1.5f : (6.5f - hour) / 1.5f, 0.0f, 1.0f);
        } else {
            return;
        }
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
        if (woodfall) {
            static const float kPoison[3] = { 0.80f, 0.66f, 0.95f };
            bank.top = area.surface + 150.0f;
            bank.thick *= 0.7f;
            for (int c = 0; c < 3; c++) {
                bank.color[c] *= kPoison[c];
            }
        }
        Fast::GetMist().push_back(bank);
    }
}

// Where the water is, drawn in Blender (the extension's core/water.py): "WATR", u32 version 1, u32 corner count, then
// for each corner f32 x, y, z, u8 waves, three bytes unused. Three corners a triangle.
void LoadShape(const char* scene, std::vector<std::array<float, 4>>& shape) {
    shape.clear();
    const std::string path = std::string("scenes/nonmq/") + scene + "/" + scene + "_water";
    auto manager = Ship::Context::GetRawInstance()->GetResourceManager();
    if (!manager->GetArchiveManager()->HasFile(path)) {
        return;
    }
    auto blob = std::dynamic_pointer_cast<Ship::Blob>(manager->LoadResource(path));
    const std::vector<uint8_t>* data = blob != nullptr ? &blob->Data : nullptr;
    uint32_t version = 0, count = 0;
    if (data == nullptr || data->size() < 12 || memcmp(data->data(), "WATR", 4) != 0) {
        SPDLOG_WARN("Water: {} can't be read", path);
        return;
    }
    memcpy(&version, data->data() + 4, 4);
    memcpy(&count, data->data() + 8, 4);
    if (version != 1 || count % 3 != 0 || data->size() < 12 + (size_t)count * 16) {
        SPDLOG_WARN("Water: {} is not a shape this build reads", path);
        return;
    }
    shape.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* corner = data->data() + 12 + i * 16;
        memcpy(shape[i].data(), corner, 12);
        shape[i][3] = corner[12] / 255.0f;
    }
    SPDLOG_INFO("Water: {} triangles drawn in Blender for {}", count / 3, scene);
}

// The floors that reach within a distance of a place.
std::vector<int> FloorsNear(const CollisionHeader* scene, float x, float z, float reach) {
    std::vector<int> near;
    for (int i = 0; i < scene->numPolygons; i++) {
        const CollisionPoly& poly = scene->polyList[i];
        const Vec3s &a = scene->vtxList[COLPOLY_VTX_INDEX(poly.flags_vIA)],
                    &b = scene->vtxList[COLPOLY_VTX_INDEX(poly.flags_vIB)], &c = scene->vtxList[COLPOLY_VTX_INDEX(poly.vIC)];
        if (poly.normal.y >= 0x150 && std::min({ a.x, b.x, c.x }) <= x + reach &&
            std::max({ a.x, b.x, c.x }) >= x - reach && std::min({ a.z, b.z, c.z }) <= z + reach &&
            std::max({ a.z, b.z, c.z }) >= z - reach) {
            near.push_back(i);
        }
    }
    return near;
}

// The ground at a place, as high as it gets there below a height.
float GroundAt(const CollisionHeader* scene, const std::vector<int>& floors, float x, float z, float below) {
    float highest = -1e9f;
    for (int i : floors) {
        const CollisionPoly& poly = scene->polyList[i];
        const Vec3s &a = scene->vtxList[COLPOLY_VTX_INDEX(poly.flags_vIA)],
                    &b = scene->vtxList[COLPOLY_VTX_INDEX(poly.flags_vIB)], &c = scene->vtxList[COLPOLY_VTX_INDEX(poly.vIC)];
        const float area = (float)(b.x - a.x) * (c.z - a.z) - (float)(b.z - a.z) * (c.x - a.x);
        if (area == 0.0f) {
            continue;
        }
        const float s = ((x - a.x) * (c.z - a.z) - (z - a.z) * (c.x - a.x)) / area;
        const float t = ((b.x - a.x) * (z - a.z) - (b.z - a.z) * (x - a.x)) / area;
        if (s >= 0.0f && t >= 0.0f && s + t <= 1.0f) {
            const float y = a.y + (b.y - a.y) * s + (c.y - a.y) * t;
            if (y < below) {
                highest = std::max(highest, y);
            }
        }
    }
    return highest;
}

// Where a pool spills over, the outer corners of its shape hang over the water below. One that does so right beside a
// rock would stick out past it as a loose triangle in the air: it goes to the rock's side.
void TuckIntoRock(const CollisionHeader* scene, std::vector<std::array<float, 4>>& shape) {
    float lowest = 1e9f;
    for (const auto& corner : shape) {
        lowest = std::min(lowest, corner[1]);
    }
    std::map<std::array<float, 3>, std::array<float, 3>> moved; // the same corner is in several triangles
    for (auto& corner : shape) {
        const std::array<float, 3> was = { corner[0], corner[1], corner[2] };
        if (was[1] < lowest + 5.0f) {
            continue; // nothing is below the lowest water
        }
        const auto [found, added] = moved.insert({ was, was });
        if (!added) {
            std::copy(found->second.begin(), found->second.end(), corner.begin());
            continue;
        }
        const std::vector<int> floors = FloorsNear(scene, was[0], was[2], 15.0f);
        if (GroundAt(scene, floors, was[0], was[2], was[1] + 60.0f) < lowest) {
            for (int step = 1; step <= 28 && found->second == was; step++) {
                for (int turn = 0; turn < 32; turn++) {
                    const float angle = turn * (float)M_PI / 16.0f, far = step * 0.5f;
                    const float x = was[0] + cosf(angle) * far, z = was[2] + sinf(angle) * far;
                    if (GroundAt(scene, floors, x, z, was[1] + 60.0f) > was[1]) {
                        found->second = { x, was[1], z };
                        SPDLOG_INFO("Water: the corner at {}, {}, {} goes {} into the rock", was[0], was[1], was[2], far);
                        break;
                    }
                }
            }
        }
        std::copy(found->second.begin(), found->second.end(), corner.begin());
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
    if (scene == nullptr || scene->waterBoxes == nullptr) {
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
    static std::string sShapeScene;
    const char* sceneName = play->loadedScene != nullptr ? play->loadedScene->segment.fileName : nullptr;
    if (sceneName != nullptr && sShapeScene != sceneName) {
        sShapeScene = sceneName;
        LoadShape(sceneName, field.shape);
        TuckIntoRock(scene, field.shape);
    }
    field.plain = !CVarGetInteger(CVAR_WATER(""), 0);
    if (field.plain && field.shape.empty()) {
        // The game's own water is left as it is, but much of it can't be seen from below.
        const Vec3f& eye = play->view.eye;
        if (std::none_of(field.areas.begin(), field.areas.end(), [&](const Fast::WaterArea& area) {
                return eye.x > area.left && eye.x < area.right && eye.z > area.back && eye.z < area.front &&
                       eye.y < area.surface + 20.0f;
            })) {
            field.areas.clear();
            return;
        }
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
    field.mist = Amount(CVAR_WATER("Mist"), 0.5f);
    field.foam = Amount(CVAR_WATER("Foam"), standard.foam);
    field.painted = Amount(CVAR_WATER("Painted"), standard.painted);
    // Where the palm trees are.
    field.tropical = play->sceneId == SCENE_30GYOSON || play->sceneId == SCENE_31MISAKI;
    field.poison = Poison(play);
    // Only the sea washes up the shore; pools, ponds and rivers lie still at their edges.
    field.waves = field.tropical;
    if (field.plain) {
        field.darkness = standard.darkness;
        field.ripples = 0.3f;
        field.reflections = field.glints = field.mist = field.foam = field.painted = 0.0f;
        field.waves = false;
    }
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
    if (!field.plain) {
        AddMistOverWater(play, field);
    }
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
