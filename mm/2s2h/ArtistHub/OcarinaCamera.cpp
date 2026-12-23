// The camera while Link plays his ocarina (or another form its instrument): it looks down on him from above, out of tall
// grass, starting at the front of his right side and going round him very slowly, with what is behind him out of focus.
// Everything to adjust is in kView and kLens.

#include "OcarinaCamera.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <fast/PostFx.h>
#include <libultraship/bridge/consolevariablebridge.h>
#include "2s2h/GameInteractor/GameInteractor.h"
#include "2s2h/ShipInit.hpp"
#include "2s2h/Enhancements/Camera/CameraUtils.h"
#include "PhotoMode.h"

extern "C" {
#include "macros.h"
#include "variables.h"
#include "functions.h"
#include "z64shrink_window.h"
extern CameraSetting sCameraSettings[];
extern s32 (*sCameraUpdateHandlers[])(Camera*);
}

namespace {

struct View {
    float startAngle;     // where it starts, in degrees from straight in front of him towards his right
    float secondsPerTurn; // how long once round him takes
    float height;         // how steeply it looks down, in degrees
    float distance;       // from what it looks at, as many times his height
    float lookAt;         // how far up him it looks, 0 (feet) to 1 (top of the head)
    float fov;            // in degrees
};
constexpr View kView = { 38.0f, 600.0f, 22.0f, 1.55f, 0.53f, 65.0f };

struct Lens {
    float blur;   // how far something very far away spreads, in screen heights
    float sharp;  // how far in front of and behind him it's still sharp, as many times his height
    float easeIn; // how long the blur takes to come, in seconds
};
constexpr Lens kLens = { 0.02f, 0.5f, 1.5f };

constexpr float kFramesPerSecond = 20.0f; // the game's own frames
constexpr float kFollow = 0.08f;           // how much of the way to his middle it moves each frame
constexpr float kOffWalls = 4.0f;         // how far it stays from a wall behind it, in game units

float Radians(float degrees) {
    return degrees * std::numbers::pi_v<float> / 180.0f;
}

// Only what Link plays by himself: a song someone teaches him, or a gossip stone, has a camera of its own.
bool IsForOcarina(const Camera* camera) {
    const PlayState* play = camera->play;
    const s16 csId = play->playerCsIds[PLAYER_CS_ID_ITEM_OCARINA];
    return csId != CS_ID_NONE && CutsceneManager_GetCurrentCsId() == csId &&
           CutsceneManager_GetCurrentSubCamId(csId) == camera->camId &&
           (GET_PLAYER(play)->stateFlags2 & PLAYER_STATE2_USING_OCARINA);
}

// The middle of his body from above. He leans back to play, so that's not over his feet.
Vec3f MiddleOf(const Player* player) {
    const Vec3f &waist = player->bodyPartsPos[PLAYER_BODYPART_WAIST], &head = player->bodyPartsPos[PLAYER_BODYPART_HEAD];
    return { (waist.x + head.x) * 0.5f, player->actor.world.pos.y, (waist.z + head.z) * 0.5f };
}

// One time he plays. The way he faced at the start is kept, so the camera doesn't follow him if he turns.
struct Performance {
    u32 lastFrame = 0;
    u32 frames = 0;
    float facing = 0.0f;
    Vec3f middle = {};
};
Performance sNow;

void Advance(const Player* player) {
    const u32 frame = gPlayState->gameplayFrames;
    const Vec3f middle = MiddleOf(player);
    if (sNow.frames == 0 || frame - sNow.lastFrame > 1) { // he has just begun
        sNow = { frame, 0, Radians(BINANG_TO_DEG(player->actor.shape.rot.y)), middle };
    }
    sNow.lastFrame = frame;
    sNow.frames++;
    // Gently, so the picture doesn't sway with him.
    sNow.middle.x += (middle.x - sNow.middle.x) * kFollow;
    sNow.middle.y += (middle.y - sNow.middle.y) * kFollow;
    sNow.middle.z += (middle.z - sNow.middle.z) * kFollow;
}

// How far round it is by now, in radians.
float AngleNow() {
    const float turned = 360.0f * (sNow.frames - 1) / (kView.secondsPerTurn * kFramesPerSecond);
    return sNow.facing + Radians(turned - kView.startAngle);
}

// Moves the eye in front of anything between it and what it looks at.
void KeepOutOfWalls(Camera* camera) {
    Vec3f hit;
    CollisionPoly* poly = nullptr;
    s32 bgId;
    if (BgCheck_CameraLineTest1(&camera->play->colCtx, &camera->at, &camera->eye, &hit, &poly, true, true, true, -1,
                                &bgId)) {
        camera->eye = { hit.x + COLPOLY_GET_NORMAL(poly->normal.x) * kOffWalls,
                        hit.y + COLPOLY_GET_NORMAL(poly->normal.y) * kOffWalls,
                        hit.z + COLPOLY_GET_NORMAL(poly->normal.z) * kOffWalls };
    }
}

void LookFromAbove(Camera* camera) {
    Player* player = GET_PLAYER(camera->play);
    const float tall = Player_GetHeight(player), away = tall * kView.distance;
    Advance(player);
    const float angle = AngleNow(), up = Radians(kView.height);
    camera->at = { sNow.middle.x, sNow.middle.y + tall * kView.lookAt, sNow.middle.z };
    camera->eye = { camera->at.x + std::sin(angle) * std::cos(up) * away, camera->at.y + std::sin(up) * away,
                    camera->at.z + std::cos(angle) * std::cos(up) * away };
    camera->fov = kView.fov;
    camera->roll = 0;
    KeepOutOfWalls(camera);
    camera->dist = Math_Vec3f_DistXYZ(&camera->at, &camera->eye);
}

// The height of each black bar, in screen heights.
float BlackBars() {
    const bool none = GameInteractor_Should(VB_DISABLE_LETTERBOX, false);
    return none ? 0.0f : (float)ShrinkWindow_Letterbox_GetSize() / SCREEN_HEIGHT;
}

bool IsPlaying() {
    return gPlayState != nullptr && sNow.frames > 0 && gPlayState->gameplayFrames - sNow.lastFrame <= 1;
}

// Every frame, so it also ends when he stops or leaves. Photo mode has a blur of its own.
void BlurBackground() {
    static bool sBlurring = false;
    if (PhotoMode_IsOpen()) {
        return;
    }
    Fast::PostFxSettings& fx = Fast::GetPostFxSettings();
    if (!IsPlaying()) {
        if (sBlurring) {
            fx.depthOfField = sBlurring = false;
        }
        return;
    }
    const Camera* camera = GET_ACTIVE_CAM(gPlayState);
    fx.depthOfField = sBlurring = true;
    fx.dofFocus = std::max(camera->dist, 1.0f);
    fx.dofRange = Player_GetHeight(GET_PLAYER(gPlayState)) * kLens.sharp;
    fx.dofBlur = kLens.blur * std::min(sNow.frames / (kLens.easeIn * kFramesPerSecond), 1.0f);
    fx.dofNear = gPlayState->view.zNear;
    fx.dofFar = gPlayState->view.zFar;
    fx.dofBars = BlackBars();
}

void RegisterOcarinaCamera() {
    COND_HOOK(OnGameStateUpdate, true, BlurBackground);
    COND_VB_SHOULD(VB_USE_CUSTOM_CAMERA, CVarGetInteger(CVAR_OCARINA_CAMERA, 1), {
        Camera* camera = va_arg(args, Camera*);
        if (*should && IsForOcarina(camera)) {
            // The game's own camera first, for the black bars and the HUD that go with it.
            sCameraUpdateHandlers[sCameraSettings[camera->setting].cameraModes[camera->mode].funcId](camera);
            LookFromAbove(camera);
            *should = false;
        }
    });
}

RegisterShipInitFunc sInit(RegisterOcarinaCamera, { CVAR_OCARINA_CAMERA });

} // namespace
