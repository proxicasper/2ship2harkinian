#include "PhotoMode.h"
#include "PhotoAlbum.h"
#include "VideoRecorder.h"
#include "QuickItems.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <numbers>
#include <span>
#include <unordered_set>
#include <SDL2/SDL.h>
#include <imgui_internal.h>
#include <libultraship/libultraship.h>
#include <fast/Fast3dWindow.h>
#include <fast/Picture.h>
#include <fast/PostFx.h>
#include "2s2h/BenPort.h"
#include "2s2h/GameInteractor/GameInteractor.h"
#include "2s2h/ShipInit.hpp"

extern "C" {
#include "macros.h"
#include "variables.h"
#include "functions.h"
#include "z64shrink_window.h"
}

namespace {

constexpr float kDegrees = std::numbers::pi_v<float> / 180.0f;
constexpr float kOrbitPerPixel = 0.4f; // degrees, Blender's default
constexpr float kOrbitStep = 15.0f;    // degrees for one press of numpad 2, 4, 6 or 8
constexpr float kZoomStep = 1.2f;
constexpr float kLensStep = 1.1f;
constexpr float kDeadZone = 0.2f;    // how far a stick moves before it counts
constexpr float kStickTurn = 120.0f; // degrees a second, with the right stick held all the way
constexpr float kSteadyTurn = 25.0f; // the same for the steady camera
constexpr float kSteadyEase = 0.35f; // seconds; more is softer
constexpr float kFlySpeed = 250.0f; // game units a second; 100 are a metre in Blender
constexpr float kSmoothView = 0.2f; // seconds to turn to a numpad view

struct Vec {
    float x, y, z;
    Vec operator+(const Vec& v) const {
        return { x + v.x, y + v.y, z + v.z };
    }
    Vec operator-(const Vec& v) const {
        return { x - v.x, y - v.y, z - v.z };
    }
    Vec operator*(float f) const {
        return { x * f, y * f, z * f };
    }
    float Dot(const Vec& v) const {
        return x * v.x + y * v.y + z * v.z;
    }
};

// Blender's way of holding a view: a point to look at, how far from it, and the angles.
struct Pose {
    Vec pivot = { 0.0f, 0.0f, 0.0f };
    float distance = 200.0f;
    float yaw = 0.0f;   // degrees; 0 looks from the game's +Z, which is Blender's front view
    float pitch = 0.0f; // degrees; above 0 looks down
    float roll = 0.0f;

    Vec Back() const { // from the pivot to the eye
        const float y = yaw * kDegrees, p = pitch * kDegrees;
        return { sinf(y) * cosf(p), sinf(p), cosf(y) * cosf(p) };
    }
    Vec Right() const {
        const Vec right = FlatRight(), up = FlatUp();
        return right * cosf(roll * kDegrees) + up * sinf(roll * kDegrees);
    }
    Vec Up() const {
        const Vec right = FlatRight(), up = FlatUp();
        return up * cosf(roll * kDegrees) - right * sinf(roll * kDegrees);
    }
    Vec Eye() const {
        return pivot + Back() * distance;
    }

  private:
    Vec FlatRight() const {
        return { cosf(yaw * kDegrees), 0.0f, -sinf(yaw * kDegrees) };
    }
    Vec FlatUp() const {
        const float y = yaw * kDegrees, p = pitch * kDegrees;
        return { -sinf(y) * sinf(p), cosf(p), -cosf(y) * sinf(p) };
    }
};

// Degrees a second. A steady camera follows the stick twice over: the speed goes after a goal that itself eases to
// where the stick is held. So the camera never starts, stops or changes direction with a jerk.
struct StickSpeed {
    float goal = 0.0f, speed = 0.0f;

    float Follow(float wanted, float seconds, bool steady) {
        const float share = steady ? 1.0f - expf(-seconds / kSteadyEase) : 1.0f;
        goal += (wanted - goal) * share;
        speed += (goal - speed) * share;
        return speed;
    }
};

enum class Drag { None, Orbit, Pan, Zoom };

bool sOpen = false;
bool sToggle = false; // asked for, waiting for the next game frame
int sClosing = 0;     // game frames left to stand still, so the press that closed it doesn't reach Link
bool sShowHelp = true;
PlayState* sPlay = nullptr;
Camera sGameCamera; // as it was, to put back
bool sLive = false; // the world moves while photo mode is open
bool sToggleLive = false;
double sLiveShown = -10.0;

// The right stick while the world moves.
float sStickX = 0.0f, sStickY = 0.0f; // where it's held, -1 to 1
StickSpeed sYawSpeed, sPitchSpeed;    // how fast it turns the camera
bool sSteady = false;                 // clicked: slow, and easing in and out
bool sFollowing = false;              // the camera goes wherever Link goes
double sSteadyShown = -10.0, sFollowShown = -10.0;
int sLetterbox = 0, sLetterboxTarget = 0;

Pose sPose, sFrom, sTo;
float sTurning = 1.0f; // 0..1 from sFrom to sTo
float sFov = 60.0f;

bool sChangingLens = false; // F was pressed: the wheel changes the lens
Pose sBeforeLens;
float sLensBefore = PHOTO_LENS_DEFAULT;

Drag sDrag = Drag::None;
ImGuiMouseButton sDragButton = ImGuiMouseButton_Middle;
float sOrbitSign = 1.0f;
bool sFlying = false;
bool sSpinning = false;
bool sSettingSpin = false; // the wheel was clicked while spinning: turning it changes the speed
float sSpinBefore = PHOTO_SPIN_DEFAULT;
float sDragged = 0.0f; // how far the mouse went since the button went down, in pixels
bool sSkipMouse = false; // the first movement after the mouse is held is the jump there
Pose sBeforeFlying;
float sFlySpeed = kFlySpeed;

// What's in focus: a place in the world, so it stays in focus while the camera moves.
Vec sFocus = { 0.0f, 0.0f, 0.0f };
double sFocusShown = -10.0; // when the mark was put on it
std::atomic<bool> sStartPressed = false; // Start was pressed, which does nothing here
double sStartShown = -10.0;
ImVec2 sFocusMark;

enum class Shutter { Ready, Pressed, Open };
Shutter sShutter = Shutter::Ready;
double sFlash = -10.0;

// The height of the view one unit away, halved.
float HalfHeight(float fov) {
    return tanf(fov * 0.5f * kDegrees);
}

float Reach() {
    return HalfHeight(60.0f) / HalfHeight(sFov);
}

Vec ToVec(const Vec3f& v) {
    return { v.x, v.y, v.z };
}

Vec3f ToGame(const Vec& v) {
    return { v.x, v.y, v.z };
}

Vec Link() {
    return ToVec(GET_PLAYER(sPlay)->actor.focus.pos);
}

// The moments there is a world to look at, cutscenes and conversations included.
bool MayOpen(PlayState* play) {
    return gSaveContext.gameMode == GAMEMODE_NORMAL && !IS_PAUSED(&play->pauseCtx) &&
           play->gameOverCtx.state == GAMEOVER_INACTIVE && play->transitionTrigger == TRANS_TRIGGER_OFF &&
           play->transitionMode == TRANS_MODE_OFF && GET_PLAYER(play) != nullptr && !QuickItems_IsOpen();
}

std::shared_ptr<Ship::Window> GameWindow() {
    return Ship::Context::GetRawInstance()->GetWindow();
}

void Open(PlayState* play) {
    sPlay = play;
    sGameCamera = *GET_ACTIVE_CAM(play);
    sLetterbox = ShrinkWindow_Letterbox_GetSize();
    sLetterboxTarget = ShrinkWindow_Letterbox_GetSizeTarget();
    ShrinkWindow_Letterbox_SetSizeTarget(0);
    ShrinkWindow_Letterbox_SetSize(0);

    // Start from what's on screen, turning around the point in front of the camera that's level with Link.
    const Vec eye = ToVec(play->view.eye), ahead = ToVec(play->view.at) - eye;
    const float length = std::max(sqrtf(ahead.Dot(ahead)), 0.001f);
    const Vec back = ahead * (-1.0f / length);
    sPose = Pose();
    sPose.pitch = asinf(std::clamp(back.y, -1.0f, 1.0f)) / kDegrees;
    sPose.yaw = atan2f(back.x, back.z) / kDegrees;
    sPose.distance = std::clamp(-(Link() - eye).Dot(back), 50.0f, 3000.0f);
    sPose.pivot = eye - sPose.Back() * sPose.distance;
    sFov = play->view.fovy;
    CVarSetFloat(CVAR_PHOTO_LENS, 12.0f / HalfHeight(sFov));
    sChangingLens = false;
    sFocus = Link();
    sTurning = 1.0f;
    sDrag = Drag::None;
    sFlying = sSpinning = sSettingSpin = false;
    sLive = sToggleLive = sSteady = sFollowing = false;
    sLiveShown = sSteadyShown = sFollowShown = -10.0;
    sYawSpeed = sPitchSpeed = {};
    sFlySpeed = kFlySpeed;
    sOpen = true;
}

void ForgetPicture() {
    VideoRecorder::Stop();
    sShutter = Shutter::Ready;
    Fast::GetPictureRequest() = {};
}

void Close() {
    sOpen = sLive = false;
    ForgetPicture();
    sClosing = 2;
    *GET_ACTIVE_CAM(sPlay) = sGameCamera;
    ShrinkWindow_Letterbox_SetSize(sLetterbox);
    ShrinkWindow_Letterbox_SetSizeTarget(sLetterboxTarget);
    Vec3f eye = sGameCamera.eye, at = sGameCamera.at, up = sGameCamera.up;
    View_LookAt(&sPlay->view, &eye, &at, &up);
    sPlay->view.fovy = sGameCamera.fov;
    sPlay->view.zNear = 10.0f;
    GameWindow()->GetMouseStateManager()->UpdateMouseCapture();
}

// The angle nearest to `from` that is the same direction as `to`.
float Nearest(float from, float to) {
    return from + std::remainder(to - from, 360.0f);
}

void TurnTo(Pose to) {
    to.yaw = Nearest(sPose.yaw, to.yaw);
    to.pitch = Nearest(sPose.pitch, to.pitch);
    to.roll = Nearest(sPose.roll, to.roll);
    sFrom = sPose;
    sTo = to;
    sTurning = 0.0f;
    if (CVarGetInteger("gSettings.Menu.ReduceMotion", 0)) {
        sPose = sTo;
        sTurning = 1.0f;
    }
}

void StopTurning() {
    sTurning = 1.0f;
}

void Turn(float seconds) {
    if (sTurning >= 1.0f) {
        return;
    }
    sTurning = std::min(sTurning + seconds / kSmoothView, 1.0f);
    const float t = sTurning * sTurning * (3.0f - 2.0f * sTurning);
    auto mix = [t](float a, float b) { return a + (b - a) * t; };
    sPose.pivot = sFrom.pivot + (sTo.pivot - sFrom.pivot) * t;
    sPose.distance = mix(sFrom.distance, sTo.distance);
    sPose.yaw = mix(sFrom.yaw, sTo.yaw);
    sPose.pitch = mix(sFrom.pitch, sTo.pitch);
    sPose.roll = mix(sFrom.roll, sTo.roll);
}

float SpinSeconds() {
    return std::clamp(CVarGetFloat(CVAR_PHOTO_SPIN_SECONDS, PHOTO_SPIN_DEFAULT), PHOTO_SPIN_MIN, PHOTO_SPIN_MAX);
}

// As ChangeLens: the wheel turns it (up is faster), another click keeps it and a right click puts it back.
void ChangeSpin(float wheel) {
    if (wheel != 0.0f) {
        CVarSetFloat(CVAR_PHOTO_SPIN_SECONDS,
                     std::clamp(SpinSeconds() * powf(1.1f, -wheel), PHOTO_SPIN_MIN, PHOTO_SPIN_MAX));
    }
    const bool back = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if (back) {
        CVarSetFloat(CVAR_PHOTO_SPIN_SECONDS, sSpinBefore);
    }
    if (back || !sSpinning || ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
        ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
        sSettingSpin = false;
        GameWindow()->GetGui()->SaveConsoleVariablesNextFrame();
    }
}

// Every game frame the same bit further, so it's even however fast pictures are drawn.
void Spin() {
    if (!sSpinning || sFlying) {
        return;
    }
    const float seconds = SpinSeconds();
    const float way = CVarGetInteger(CVAR_PHOTO_SPIN_LEFT, 0) ? -1.0f : 1.0f;
    const float step = way * 360.0f / seconds * R_UPDATE_RATE / 60.0f;
    sPose.yaw += step;
    sFrom.yaw += step; // and what a turn to another view is on its way between
    sTo.yaw += step;
}

// Upside down, left and right trade places, as in Blender.
float OrbitSign() {
    return cosf(sPose.pitch * kDegrees) < 0.0f ? -1.0f : 1.0f;
}

void Zoom(float factor) {
    sPose.distance = std::clamp(sPose.distance * factor, 1.0f, 20000.0f);
}

// Moves the view by this much of its height.
void Pan(float right, float up) {
    const float height = 2.0f * sPose.distance * tanf(sFov * 0.5f * kDegrees);
    sPose.pivot = sPose.pivot + sPose.Right() * (right * height) + sPose.Up() * (up * height);
}

// Turns the head: the eye stays where it is.
void Look(float yaw, float pitch) {
    const Vec eye = sPose.Eye();
    sPose.yaw += yaw;
    sPose.pitch = std::clamp(sPose.pitch + pitch, -89.9f, 89.9f);
    sPose.pivot = eye - sPose.Back() * sPose.distance;
}

void ToggleSteady() {
    sSteady = !sSteady;
    sSteadyShown = ImGui::GetTime();
}

void CenterOnLink();

void ToggleFollow() {
    sFollowing = !sFollowing;
    sFollowShown = ImGui::GetTime();
    if (sFollowing) {
        CenterOnLink();
    }
}

// The controller button chosen in the menu for ToggleFollow, or -1 for none.
int FollowButton() {
    const int button = CVarGetInteger(CVAR_PHOTO_FOLLOW_BUTTON, PHOTO_FOLLOW_BUTTON_DEFAULT);
    return PhotoMode::FollowButtons().contains(button) ? button : -1;
}

// While the world moves: the right stick looks around, or goes around Link while the camera spins or follows him. Every game frame,
// as Spin, so it's even however fast pictures are drawn.
void TurnWithStick() {
    const float seconds = R_UPDATE_RATE / 60.0f, fastest = sSteady ? kSteadyTurn : kStickTurn;
    const float yaw = sYawSpeed.Follow(-sStickX * fastest, seconds, sSteady) * seconds;
    const float pitch = sPitchSpeed.Follow(sStickY * fastest, seconds, sSteady) * seconds;
    if (fabsf(yaw) + fabsf(pitch) < 0.0001f || sFlying) {
        return;
    }
    StopTurning();
    if (sSpinning || sFollowing) {
        sPose.yaw += yaw;
        sPose.pitch = std::clamp(sPose.pitch + pitch, -89.9f, 89.9f);
    } else {
        Look(yaw, pitch);
    }
}

// Takes over the focal length from the slider. The camera moves closer or further away, so what's in focus keeps its
// size in the picture and everything around it changes.
void UseLens() {
    const float lens = std::clamp(CVarGetFloat(CVAR_PHOTO_LENS, PHOTO_LENS_DEFAULT), PHOTO_LENS_MIN, PHOTO_LENS_MAX);
    const float fov = 2.0f * atanf(12.0f / lens) / kDegrees;
    if (fabsf(fov - sFov) < 0.001f) {
        return;
    }
    StopTurning();
    // The middle of the view instead, when the focus is out of the picture or as far away as the hills.
    const Vec toFocus = sFocus - sPose.Eye();
    float subject = -toFocus.Dot(sPose.Back());
    const float edge = subject * HalfHeight(sFov);
    if (subject < 1.0f || subject > 3000.0f * Reach() || fabsf(toFocus.Dot(sPose.Up())) > edge ||
        fabsf(toFocus.Dot(sPose.Right())) > edge * 2.0f) {
        subject = sPose.distance;
    }
    const Vec eye = sPose.Eye() + sPose.Back() * (subject * (HalfHeight(sFov) / HalfHeight(fov) - 1.0f));
    sPose.distance = std::clamp((eye - sPose.pivot).Dot(sPose.Back()), 1.0f, 20000.0f);
    sPose.pivot = eye - sPose.Back() * sPose.distance;
    sFov = fov;
}

// F, as Blender changes a brush: the wheel turns it, a click keeps it and a right click puts it back.
void ChangeLens(float wheel) {
    const float lens = CVarGetFloat(CVAR_PHOTO_LENS, PHOTO_LENS_DEFAULT) * powf(kLensStep, wheel);
    CVarSetFloat(CVAR_PHOTO_LENS, std::clamp(lens, PHOTO_LENS_MIN, PHOTO_LENS_MAX));
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
        ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
        sChangingLens = false;
    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        sChangingLens = false;
        CVarSetFloat(CVAR_PHOTO_LENS, sLensBefore);
        UseLens();
        sPose = sBeforeLens;
    }
}

void NumpadViews(const ImGuiIO& io) {
    auto pressed = [](ImGuiKey key, bool repeat = false) { return ImGui::IsKeyPressed(key, repeat); };
    Pose to = sTurning < 1.0f ? sTo : sPose;
    const float opposite = io.KeyCtrl ? 180.0f : 0.0f;
    if (pressed(ImGuiKey_Keypad1)) {
        to.yaw = opposite;
        to.pitch = to.roll = 0.0f;
    } else if (pressed(ImGuiKey_Keypad3)) {
        to.yaw = 90.0f + opposite;
        to.pitch = to.roll = 0.0f;
    } else if (pressed(ImGuiKey_Keypad7)) {
        to.yaw = to.roll = 0.0f;
        to.pitch = io.KeyCtrl ? -90.0f : 90.0f;
    } else if (pressed(ImGuiKey_Keypad9)) {
        to.yaw += 180.0f;
        to.pitch = -to.pitch;
    } else if (pressed(ImGuiKey_KeypadDecimal) || pressed(ImGuiKey_Home)) {
        // Link, filling most of the view.
        const Player* player = GET_PLAYER(sPlay);
        const Vec feet = ToVec(player->actor.world.pos), head = Link();
        const float height = std::max(head.y - feet.y, 20.0f);
        to.pivot = { feet.x, feet.y + height * 0.6f, feet.z };
        sFocus = head;
        to.distance = height * 1.6f / (2.0f * tanf(sFov * 0.5f * kDegrees));
    } else if (pressed(ImGuiKey_KeypadAdd, true)) {
        StopTurning();
        Zoom(1.0f / kZoomStep);
        return;
    } else if (pressed(ImGuiKey_KeypadSubtract, true)) {
        StopTurning();
        Zoom(kZoomStep);
        return;
    } else {
        const int across = (int)pressed(ImGuiKey_Keypad6, true) - (int)pressed(ImGuiKey_Keypad4, true);
        const int along = (int)pressed(ImGuiKey_Keypad8, true) - (int)pressed(ImGuiKey_Keypad2, true);
        if (across == 0 && along == 0) {
            return;
        }
        if (io.KeyCtrl) {
            StopTurning();
            Pan(across * 0.1f, along * 0.1f);
            return;
        }
        if (io.KeyShift) {
            to.roll += across * kOrbitStep;
        } else {
            to.yaw += across * kOrbitStep * OrbitSign();
            to.pitch += along * kOrbitStep;
        }
    }
    TurnTo(to);
}

// The view moves over to Link, as near and as steep as it is now, if he's in the picture.
void CenterOnLink() {
    const Vec to = Link() - sPose.Eye();
    const float ahead = -to.Dot(sPose.Back()), edge = ahead * HalfHeight(sFov);
    if (ahead < 1.0f || fabsf(to.Dot(sPose.Up())) > edge || fabsf(to.Dot(sPose.Right())) > edge * 2.0f) {
        return; // he isn't in the picture
    }
    const Player* player = GET_PLAYER(sPlay);
    const Vec feet = ToVec(player->actor.world.pos), head = Link();
    Pose pose = sPose;
    pose.pivot = { feet.x, feet.y + std::max(head.y - feet.y, 20.0f) * 0.6f, feet.z };
    pose.distance = std::clamp(ahead, 1.0f, 20000.0f);
    TurnTo(pose);
}

// Around Link, so he stays in the middle.
void StartSpin() {
    sSpinning = true;
    CenterOnLink();
}

// Focuses on what's at this place in the picture, (0, 0) its top left corner.
void FocusOn(float u, float v) {
    const auto window = std::dynamic_pointer_cast<Fast::Fast3dWindow>(GameWindow());
    const auto interpreter = window != nullptr ? window->GetInterpreterWeak().lock() : nullptr;
    if (interpreter == nullptr) {
        return;
    }
    const float depth = interpreter->DepthAt(u, v), zNear = sPlay->view.zNear, zFar = sPlay->view.zFar;
    const float distance = zNear * zFar / (zFar - depth * (zFar - zNear));
    const float edge = tanf(sFov * 0.5f * kDegrees);
    const float aspect = (float)interpreter->mCurDimensions.width / std::max(interpreter->mCurDimensions.height, 1u);
    sFocus = sPose.Eye() + (sPose.Back() * -1.0f + sPose.Right() * ((u * 2.0f - 1.0f) * edge * aspect) +
                            sPose.Up() * ((1.0f - v * 2.0f) * edge)) * distance;
    CVarSetInteger(CVAR_PHOTO_DOF, 1);
    const Fast::PostFxSettings& fx = Fast::GetPostFxSettings();
    sFocusMark = ImVec2(fx.gameImageMin[0] + u * (fx.gameImageMax[0] - fx.gameImageMin[0]),
                        fx.gameImageMin[1] + v * (fx.gameImageMax[1] - fx.gameImageMin[1]));
    sFocusShown = ImGui::GetTime();
}

void FocusWithMouse(const ImGuiIO& io) {
    if (io.KeyAlt || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        return;
    }
    const Fast::PostFxSettings& fx = Fast::GetPostFxSettings();
    const float w = fx.gameImageMax[0] - fx.gameImageMin[0], h = fx.gameImageMax[1] - fx.gameImageMin[1];
    const float u = (io.MousePos.x - fx.gameImageMin[0]) / std::max(w, 1.0f);
    const float v = (io.MousePos.y - fx.gameImageMin[1]) / std::max(h, 1.0f);
    if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f) {
        FocusOn(u, v);
    }
}

void SetDepthOfField() {
    static bool sWasOpen = false;
    Fast::PostFxSettings& fx = Fast::GetPostFxSettings();
    if (sOpen || sWasOpen) { // otherwise the blur is someone else's (OcarinaCamera.cpp)
        fx.depthOfField = sOpen && CVarGetInteger(CVAR_PHOTO_DOF, 0) != 0;
    }
    sWasOpen = sOpen;
    if (!sOpen || !fx.depthOfField) {
        return;
    }
    fx.dofFocus = std::max((sFocus - sPose.Eye()).Dot(sPose.Back()) * -1.0f, 1.0f);
    fx.dofRange = std::max(CVarGetFloat(CVAR_PHOTO_SHARP, PHOTO_SHARP_DEFAULT), 0.0f);
    fx.dofBlur = std::clamp(CVarGetFloat(CVAR_PHOTO_BLUR, PHOTO_BLUR_DEFAULT), 0.0f, 1.0f) * 0.03f;
    // Longer lenses blur more, as on a real camera.
    fx.dofBlur = std::min(fx.dofBlur * Reach(), std::max(fx.dofBlur, 0.08f));
    fx.dofNear = sPlay->view.zNear;
    fx.dofFar = sPlay->view.zFar;
    fx.dofBars = 0.0f;
}

void PressShutter() {
    if (sShutter == Shutter::Ready) {
        sShutter = Shutter::Pressed;
    }
}

// The screen's own size, whatever the window or the resolution setting.
void ScreenSize(uint32_t& width, uint32_t& height) {
    const auto window = GameWindow();
    const Ship::WindowRect screen = window->GetPrimaryMonitorRect();
    const bool whole = window->IsFullscreen() || screen.Right <= screen.Left || screen.Bottom <= screen.Top;
    width = whole ? window->GetWidth() : (uint32_t)(screen.Right - screen.Left);
    height = whole ? window->GetHeight() : (uint32_t)(screen.Bottom - screen.Top);
}

// The game is drawn at the screen's own size for a moment, whatever the window or the resolution setting.
// The first game frame asks for it, so the second one's world is built for that shape.
void RunShutter() {
    Fast::PictureRequest& picture = Fast::GetPictureRequest();
    if (sShutter == Shutter::Pressed) {
        ScreenSize(picture.width, picture.height);
        picture.ready = false;
        picture.done = [](std::vector<uint8_t>&& rgba, uint32_t width, uint32_t height) {
            PhotoAlbum::Save(std::move(rgba), width, height);
        };
        Audio_PlaySfx(NA_SE_SY_CAMERA_SHUTTER);
        sFlash = ImGui::GetTime();
        sShutter = Shutter::Open;
    } else if (sShutter == Shutter::Open) {
        picture.ready = true;
        sShutter = Shutter::Ready;
    }
}

void StartDrag(const ImGuiIO& io) {
    const bool middle = ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
    // "Emulate 3 Button Mouse": Alt and the left button, for trackpads and pens.
    const bool left = io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    if (!middle && !left) {
        return;
    }
    StopTurning();
    sDragButton = middle ? ImGuiMouseButton_Middle : ImGuiMouseButton_Left;
    sDrag = io.KeyShift ? Drag::Pan : io.KeyCtrl ? Drag::Zoom : Drag::Orbit;
    sOrbitSign = OrbitSign();
    sDragged = 0.0f;
    sSkipMouse = true;
}

void DragBy(float x, float y, float viewHeight) {
    switch (sDrag) {
        case Drag::Orbit:
            sPose.yaw -= x * kOrbitPerPixel * sOrbitSign;
            sPose.pitch += y * kOrbitPerPixel;
            break;
        case Drag::Pan:
            Pan(-x / viewHeight, y / viewHeight);
            break;
        case Drag::Zoom:
            Zoom(expf(y * 0.005f));
            break;
        default:
            break;
    }
}

void Fly(const ImGuiIO& io, float mouseX, float mouseY) {
    Look(-mouseX * 0.1f, mouseY * 0.1f);
    if (io.MouseWheel != 0.0f) {
        sFlySpeed = std::clamp(sFlySpeed * powf(kZoomStep, io.MouseWheel), 10.0f, 10000.0f);
    }
    auto held = [](ImGuiKey a, ImGuiKey b) { return (ImGui::IsKeyDown(a) || ImGui::IsKeyDown(b)) ? 1.0f : 0.0f; };
    const float ahead = held(ImGuiKey_W, ImGuiKey_UpArrow) - held(ImGuiKey_S, ImGuiKey_DownArrow);
    const float right = held(ImGuiKey_D, ImGuiKey_RightArrow) - held(ImGuiKey_A, ImGuiKey_LeftArrow);
    const float up = held(ImGuiKey_E, ImGuiKey_E) - held(ImGuiKey_Q, ImGuiKey_Q);
    const float step = sFlySpeed * (io.KeyShift ? 5.0f : io.KeyAlt ? 0.2f : 1.0f) * io.DeltaTime;
    sPose.pivot = sPose.pivot + (sPose.Back() * -ahead + sPose.Right() * right + Vec{ 0.0f, up, 0.0f }) * step;

    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
        ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
        sFlying = false;
    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        sFlying = false;
        sPose = sBeforeFlying;
    }
}

// What's held on any of the controllers, read straight from them: keys mapped to the N64 sticks shouldn't move the
// camera.
struct Pads {
    float leftX = 0.0f, leftY = 0.0f, rightX = 0.0f, rightY = 0.0f; // -1 to 1; right and down are above 0
    float leftTrigger = 0.0f, rightTrigger = 0.0f;                  // 0 to 1
    std::array<bool, SDL_CONTROLLER_BUTTON_MAX> held = {};
};

// Nothing for a stick at rest, and gentle near the middle.
float ReadAxis(SDL_GameController* pad, SDL_GameControllerAxis axis) {
    const float value = std::clamp(SDL_GameControllerGetAxis(pad, axis) / 32767.0f, -1.0f, 1.0f);
    const float past = std::max(fabsf(value) - kDeadZone, 0.0f) / (1.0f - kDeadZone);
    return std::copysign(past * past, value);
}

Pads ReadPads() {
    Pads pads;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        SDL_GameController* pad = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
        if (pad == nullptr) {
            continue;
        }
        auto furthest = [pad](float& value, SDL_GameControllerAxis axis) {
            const float read = ReadAxis(pad, axis);
            value = fabsf(read) > fabsf(value) ? read : value;
        };
        furthest(pads.leftX, SDL_CONTROLLER_AXIS_LEFTX);
        furthest(pads.leftY, SDL_CONTROLLER_AXIS_LEFTY);
        furthest(pads.rightX, SDL_CONTROLLER_AXIS_RIGHTX);
        furthest(pads.rightY, SDL_CONTROLLER_AXIS_RIGHTY);
        furthest(pads.leftTrigger, SDL_CONTROLLER_AXIS_TRIGGERLEFT);
        furthest(pads.rightTrigger, SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        for (int button = 0; button < SDL_CONTROLLER_BUTTON_MAX; button++) {
            pads.held[button] |= SDL_GameControllerGetButton(pad, (SDL_GameControllerButton)button) != 0;
        }
    }
    return pads;
}

// What the buttons do while the world stands still, and while it moves and the rest of the controller is Link's.
struct PadButton {
    SDL_GameControllerButton button;
    void (*press)();
};
const PadButton kStillButtons[] = {
    { SDL_CONTROLLER_BUTTON_A, PressShutter },
    { SDL_CONTROLLER_BUTTON_X, [] { FocusOn(0.5f, 0.5f); } },
    { SDL_CONTROLLER_BUTTON_Y, PhotoMode::ToggleSpin },
    { SDL_CONTROLLER_BUTTON_RIGHTSTICK, PhotoMode::ToggleRecording },
    { SDL_CONTROLLER_BUTTON_B, PhotoMode::Toggle },
};
const PadButton kLiveButtons[] = {
    { SDL_CONTROLLER_BUTTON_RIGHTSTICK, ToggleSteady },
};

// The left stick moves, the right stick looks, the triggers go down and up, the shoulder buttons change the speed.
void FlyWithPads(const Pads& pads, float seconds) {
    const float up = pads.rightTrigger - pads.leftTrigger;
    if (pads.leftX == 0.0f && pads.leftY == 0.0f && pads.rightX == 0.0f && pads.rightY == 0.0f && up == 0.0f) {
        return;
    }
    StopTurning();
    Look(-pads.rightX * kStickTurn * seconds, pads.rightY * kStickTurn * seconds);
    const bool slow = pads.held[SDL_CONTROLLER_BUTTON_LEFTSHOULDER];
    const bool fast = pads.held[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER];
    const float step = kFlySpeed * (fast ? 4.0f : slow ? 0.25f : 1.0f) * seconds;
    sPose.pivot = sPose.pivot + (sPose.Back() * pads.leftY + sPose.Right() * pads.leftX + Vec{ 0.0f, up, 0.0f }) * step;
}

void UseControllers(float seconds, bool menu) {
    static Pads sBefore;
    const Pads pads = ReadPads();
    const bool listen = sOpen && !menu;
    sStickX = listen && sLive ? pads.rightX : 0.0f; // for TurnWithStick
    sStickY = listen && sLive ? pads.rightY : 0.0f;
    if (listen) {
        if (!sLive) {
            FlyWithPads(pads, seconds);
        }
        const std::span<const PadButton> buttons =
            sLive ? std::span<const PadButton>(kLiveButtons) : std::span<const PadButton>(kStillButtons);
        auto pressed = [&pads](int button) { return pads.held[button] && !sBefore.held[button]; };
        for (const PadButton& entry : buttons) {
            if (pressed(entry.button)) {
                entry.press();
            }
        }
        if (sLive && FollowButton() >= 0 && pressed(FollowButton())) {
            ToggleFollow();
        }
    }
    sBefore = pads;
}

bool MouseOverGame() {
    const ImGuiWindow* over = ImGui::GetCurrentContext()->HoveredWindow;
    // The list of controls is only there to be read: the mouse goes through it.
    if (over == nullptr || strcmp(over->Name, "Photo Mode Controls") == 0) {
        return true;
    }
    const ImGuiWindow* game = ImGui::FindWindowByName("Main Game");
    return game != nullptr && over->RootWindowDockTree == game->RootWindowDockTree;
}

void DrawHelp() {
    static const char* const kLines[][2] = {
        { "Space", "Take a photo" },
        { "Shift + Space", "Record a video. Again to stop" },
        { "Click", "Focus on what's under the mouse" },
        { "Ctrl + Space", "Let the world move, or stop it" },
        { "R", "Spin around Link. Again to stop" },
        { "Click the wheel", "While spinning: set the speed" },
        { "B", "Depth of field on or off" },
        { "F", "Change the focal length with the wheel. Click to stop" },
        { "Middle mouse", "Orbit" },
        { "Shift + middle mouse", "Pan" },
        { "Wheel", "Zoom" },
        { "Shift + `", "Fly with W A S D, Q and E. Click to stop" },
        { "Numpad 1 3 7", "Front, right and top view" },
        { "Numpad .", "Look at Link" },
        { "H", "Hide or show this list" },
        { "F3", "Leave" },
    };
    static const char* const kLiveLines[][2] = { // when there's a controller
        { "Right stick", "Turn the camera" },
        { "Click the right stick", "Steady camera on or off" },
    };
    const auto followName = PhotoMode::FollowButtons().find(FollowButton());
    const std::string followKeys = std::string("L") + (FollowButton() >= 0 ? std::string(" or ") + followName->second : "");
    const char* const followLine[2] = { followKeys.c_str(), "Follow Link, or stop" };
    static const char* const kFlyLines[][2] = {
        { "Space", "Take a photo" },  { "Shift + Space", "Record a video" }, { "W A S D", "Fly" },       { "E  Q", "Up and down" },     { "Shift  Alt", "Faster, slower" },
        { "Wheel", "Set the speed" }, { "Left click", "Stop here" }, { "Right click", "Go back" },
    };
    const ImGuiViewport* view = ImGui::GetMainViewport();
    ImGui::PushFont(OTRGlobals::Instance->fontStandardLargest);
    const float em = ImGui::GetFontSize();
    ImGui::SetNextWindowViewport(view->ID);
    ImGui::SetNextWindowPos(ImVec2(view->Pos.x + em, view->Pos.y + view->Size.y - em), ImGuiCond_Always,
                            ImVec2(0.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.05f, 0.05f, 0.06f, 0.82f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, em * 0.4f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 0.8f, em * 0.6f));
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(em * 0.5f, em * 0.15f));
    if (ImGui::Begin("Photo Mode Controls", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing) &&
        ImGui::BeginTable("controls", 2, ImGuiTableFlags_SizingFixedFit)) {
        auto line = [](const char* const* text) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(text[0]);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(text[1]);
        };
        if (sFlying) {
            std::for_each(std::begin(kFlyLines), std::end(kFlyLines), line);
        } else {
            std::for_each(std::begin(kLines), std::end(kLines), line);
            if (sLive && SDL_NumJoysticks() > 0) {
                std::for_each(std::begin(kLiveLines), std::end(kLiveLines), line);
            }
            if (sLive) {
                line(followLine);
            }
        }
        ImGui::EndTable();
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    ImGui::PopFont();
}

// What the camera has to say: the focus mark, the flash, and where the photo went. None of it is in the photo.
void DrawSigns() {
    ImDrawList* list = ImGui::GetForegroundDrawList(ImGui::GetMainViewport());
    const double now = ImGui::GetTime();
    const float em = ImGui::GetFontSize();
    if (const float left = 1.0f - (float)(now - sFocusShown) / 0.8f; left > 0.0f) {
        const float alpha = std::min(left * 2.0f, 1.0f);
        list->AddCircle(sFocusMark, em * 1.2f, IM_COL32(0, 0, 0, (int)(160 * alpha)), 0, 5.0f);
        list->AddCircle(sFocusMark, em * 1.2f, IM_COL32(255, 255, 255, (int)(255 * alpha)), 0, 2.0f);
    }
    if (const float left = 1.0f - (float)(now - sFlash) / 0.25f;
        left > 0.0f && !CVarGetInteger("gSettings.Menu.ReduceMotion", 0)) {
        const ImGuiViewport* view = ImGui::GetMainViewport();
        list->AddRectFilled(view->Pos, ImVec2(view->Pos.x + view->Size.x, view->Pos.y + view->Size.y),
                            IM_COL32(0, 0, 0, (int)(110 * left))); // dark, like a shutter: no bright flash
    }
    if (VideoRecorder::IsRecording()) {
        const int seconds = (int)VideoRecorder::Seconds();
        char time[16];
        snprintf(time, sizeof(time), "%d:%02d", seconds / 60, seconds % 60);
        ImFont* bold = OTRGlobals::Instance->fontStandardLargest;
        const float size = bold->FontSize * ImGui::GetIO().FontGlobalScale, pad = size * 0.5f, dot = size * 0.32f;
        const ImVec2 text = bold->CalcTextSizeA(size, FLT_MAX, 0.0f, time);
        const ImGuiViewport* view = ImGui::GetMainViewport();
        const ImVec2 at(std::floor(view->Pos.x + view->Size.x - text.x - size * 1.5f), std::floor(view->Pos.y + size * 1.5f));
        list->AddRectFilled(ImVec2(at.x - dot * 3.0f - pad, at.y - pad), ImVec2(at.x + text.x + pad, at.y + text.y + pad),
                            IM_COL32(13, 13, 15, 210), size * 0.4f);
        list->AddCircleFilled(ImVec2(at.x - dot * 1.6f, at.y + text.y * 0.5f), dot, IM_COL32(240, 60, 60, 255));
        list->AddText(bold, size, at, IM_COL32(255, 255, 255, 255), time);
    }
    std::string news = PhotoAlbum::News();
    ImFont* font = OTRGlobals::Instance->fontStandardLargest;
    // Not for Space, which many keyboards have as Start too.
    static double sSpaceDown = -10.0;
    if (ImGui::IsKeyDown(ImGuiKey_Space)) {
        sSpaceDown = now;
    }
    if (sStartPressed.exchange(false) && now - sSpaceDown > 0.3) {
        sStartShown = now;
    }
    if (sOpen && now - sStartShown < 2.5) {
        news = "Exit photo mode first";
        font = OTRGlobals::Instance->fontStandardBold;
    }
    if (sOpen && now - sLiveShown < 3.0) {
        news = !sLive                     ? "The world stands still"
               : SDL_NumJoysticks() > 0 ? "The world moves. Your controller moves Link, its right stick the camera"
                                          : "The world moves. Connect a controller to move Link";
        font = OTRGlobals::Instance->fontStandardBold;
    }
    if (sOpen && now - sFollowShown < 2.0) {
        news = sFollowing ? "Following Link" : "Not following Link";
        font = OTRGlobals::Instance->fontStandardBold;
    }
    if (sOpen && now - sSteadyShown < 2.0) {
        news = sSteady ? "Steady camera on" : "Steady camera off";
        font = OTRGlobals::Instance->fontStandardBold;
    }
    if (sOpen && sSettingSpin) {
        news = std::to_string((int)std::lround(SpinSeconds())) + " s for one turn";
    }
    if (sChangingLens) {
        news = std::to_string((int)std::lround(CVarGetFloat(CVAR_PHOTO_LENS, PHOTO_LENS_DEFAULT))) + " mm";
    }
    if (!news.empty()) {
        const float size = font->FontSize * ImGui::GetIO().FontGlobalScale, pad = size * 0.5f;
        const ImVec2 text = font->CalcTextSizeA(size, FLT_MAX, 0.0f, news.c_str());
        const ImGuiViewport* view = ImGui::GetMainViewport();
        const ImVec2 at(std::floor(view->Pos.x + (view->Size.x - text.x) * 0.5f), std::floor(view->Pos.y + size * 1.5f));
        list->AddRectFilled(ImVec2(at.x - pad, at.y - pad), ImVec2(at.x + text.x + pad, at.y + text.y + pad),
                            IM_COL32(13, 13, 15, 210), size * 0.4f);
        list->AddText(font, size, at, IM_COL32(255, 255, 255, 255), news.c_str());
    }
}

void RegisterPhotoMode() {
    // A loaded save or a reset replaces the world: what was remembered about the old one is gone.
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnSceneInit>([](s16, s8) {
        if (sOpen) {
            sOpen = sLive = false;
            ForgetPicture();
            ShrinkWindow_Letterbox_SetSizeTarget(sLetterboxTarget);
        }
        sToggle = false;
        sClosing = 0;
    });
}

RegisterShipInitFunc sInit(RegisterPhotoMode);

} // namespace

const std::unordered_map<int32_t, const char*>& PhotoMode::FollowButtons() {
    // Not Start, which the game keeps, nor clicking the right stick, which makes the camera steady.
    static const std::unordered_map<int32_t, const char*> kButtons = {
        { -1, "None" },
        { SDL_CONTROLLER_BUTTON_BACK, "Back / Select" },
        { SDL_CONTROLLER_BUTTON_LEFTSTICK, "Click the Left Stick" },
        { SDL_CONTROLLER_BUTTON_A, "A / Cross" },
        { SDL_CONTROLLER_BUTTON_B, "B / Circle" },
        { SDL_CONTROLLER_BUTTON_X, "X / Square" },
        { SDL_CONTROLLER_BUTTON_Y, "Y / Triangle" },
        { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, "Left Shoulder" },
        { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, "Right Shoulder" },
        { SDL_CONTROLLER_BUTTON_DPAD_UP, "D-Pad Up" },
        { SDL_CONTROLLER_BUTTON_DPAD_DOWN, "D-Pad Down" },
        { SDL_CONTROLLER_BUTTON_DPAD_LEFT, "D-Pad Left" },
        { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, "D-Pad Right" },
        { SDL_CONTROLLER_BUTTON_MISC1, "Share / Capture" },
        { SDL_CONTROLLER_BUTTON_PADDLE1, "Back Paddle 1" },
        { SDL_CONTROLLER_BUTTON_PADDLE2, "Back Paddle 2" },
        { SDL_CONTROLLER_BUTTON_PADDLE3, "Back Paddle 3" },
        { SDL_CONTROLLER_BUTTON_PADDLE4, "Back Paddle 4" },
        { SDL_CONTROLLER_BUTTON_TOUCHPAD, "Click the Touchpad" },
    };
    return kButtons;
}

void PhotoMode::Toggle() {
    sToggle = !sToggle;
}

void PhotoMode::ToggleSpin() {
    if (!sOpen) {
        return;
    }
    if (sSpinning) {
        sSpinning = false;
    } else {
        StartSpin();
    }
}

void PhotoMode::ToggleRecording() {
    if (VideoRecorder::IsRecording()) {
        VideoRecorder::Stop();
    } else if (gPlayState != nullptr) {
        uint32_t width = 0, height = 0;
        ScreenSize(width, height);
        VideoRecorder::Start(width, height);
    }
}

bool PhotoMode::IsSpinning() {
    return sOpen && sSpinning;
}

void PhotoMode::Window::Draw() {
    const ImGuiIO& io = ImGui::GetIO();
    const auto window = GameWindow();
    const bool menu = window->GetGui()->GetMenuOrMenubarVisible();
    if (!io.WantTextInput && gPlayState != nullptr && ImGui::IsKeyPressed(ImGuiKey_F3, false)) {
        Toggle();
    }
    if (!io.WantTextInput && gPlayState != nullptr && ImGui::IsKeyPressed(ImGuiKey_F10, false)) {
        ToggleRecording();
    }
    // While the world moves, controllers belong to the game except for the right stick, the keyboard and mouse to the
    // camera.
    Fast::Fast3dWindow::KeepKeysFromGame(sOpen && sLive);
    const bool live = sOpen && sLive;
    std::unordered_set<int32_t> kept;
    if (live) {
        kept = { SDL_CONTROLLER_BUTTON_RIGHTSTICK, FollowButton() };
    }
    Ship::Context::GetRawInstance()->GetControlDeck()->KeepFromGame(live, kept);
    if (!sOpen) {
        SetDepthOfField();
        UseControllers(0.0f, menu);
        if (!menu) {
            DrawSigns();
        }
        return;
    }

    if (menu) {
        sFlying = sChangingLens = false;
    }
    const bool typing = io.WantTextInput || menu;
    if (sDrag != Drag::None && !ImGui::IsMouseDown(sDragButton)) {
        // The wheel clicked rather than dragged.
        if (sDrag == Drag::Orbit && sDragButton == ImGuiMouseButton_Middle && sDragged < 5.0f && sSpinning) {
            sSettingSpin = !sSettingSpin;
            if (sSettingSpin) {
                sSpinBefore = SpinSeconds();
            } else {
                window->GetGui()->SaveConsoleVariablesNextFrame();
            }
        }
        sDrag = Drag::None;
    }
    if (sDrag == Drag::None && !sFlying && !sChangingLens) {
        if (MouseOverGame()) {
            StartDrag(io);
            if (!sSettingSpin) {
                FocusWithMouse(io);
            }
            if (io.MouseWheel != 0.0f && !sSettingSpin) {
                StopTurning();
                Zoom(powf(kZoomStep, -io.MouseWheel));
            }
        }
        if (!typing) {
            NumpadViews(io);
            if (ImGui::IsKeyPressed(ImGuiKey_B, false)) {
                CVarSetInteger(CVAR_PHOTO_DOF, !CVarGetInteger(CVAR_PHOTO_DOF, 0));
            }
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) {
                PhotoMode::ToggleSpin();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_L, false) && sLive) {
                ToggleFollow();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_H, false)) {
                sShowHelp = !sShowHelp;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_F, false) && sDrag == Drag::None) {
                StopTurning();
                sBeforeLens = sPose;
                sLensBefore = CVarGetFloat(CVAR_PHOTO_LENS, PHOTO_LENS_DEFAULT);
                sChangingLens = true;
            } else if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_GraveAccent, false)) {
                StopTurning();
                sBeforeFlying = sPose;
                sPose.roll = 0.0f;
                sFlying = sSkipMouse = true;
            }
        }
    }

    if (!typing && ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        if (io.KeyCtrl) {
            sToggleLive = true;
        } else if (io.KeyShift) {
            PhotoMode::ToggleRecording();
        } else {
            PressShutter();
        }
    }

    // While the mouse moves the camera it's held in place, so it never runs into the edge of the screen.
    const bool hold = sDrag != Drag::None || sFlying;
    if (window->IsMouseCaptured() != hold) {
        window->SetMouseCapture(hold);
    }
    if (hold) {
        const Ship::Coords moved = window->GetMouseDelta();
        const float x = sSkipMouse ? 0.0f : (float)moved.x, y = sSkipMouse ? 0.0f : (float)moved.y;
        sSkipMouse = false;
        sDragged += fabsf(x) + fabsf(y);
        if (sFlying) {
            Fly(io, x, y);
        } else {
            DragBy(x, y, std::max(ImGui::GetMainViewport()->Size.y, 1.0f));
        }
    }
    UseControllers(io.DeltaTime, menu);
    Turn(io.DeltaTime);
    if (sChangingLens) {
        ChangeLens(io.MouseWheel);
    } else if (sSettingSpin) {
        ChangeSpin(menu || sFlying ? 0.0f : io.MouseWheel);
    }
    UseLens();
    SetDepthOfField();
    if (!menu) {
        if (sShowHelp) {
            DrawHelp();
        }
        DrawSigns();
    }
}

static void PlaceCamera(PlayState* play) {
    Pose pose = sPose;
    // The game can't look exactly straight up or down.
    if (fabsf(cosf(pose.pitch * kDegrees)) < 0.0005f) {
        pose.pitch += 0.03f;
    }
    const Vec eye = pose.Eye();
    Vec3f gameEye = ToGame(eye), gameAt = ToGame(eye - pose.Back() * 100.0f), gameUp = ToGame(pose.Up());
    Camera* camera = GET_ACTIVE_CAM(play);
    // What's drawn facing the camera asks the game's own camera.
    camera->eye = camera->eyeNext = gameEye;
    camera->at = gameAt;
    camera->up = gameUp;
    camera->camDir.x = (s16)(s32)(pose.pitch / 360.0f * 65536.0f);
    camera->camDir.y = (s16)(s32)((pose.yaw + 180.0f) / 360.0f * 65536.0f);
    View_LookAt(&play->view, &gameEye, &gameAt, &gameUp);
    play->view.fovy = sFov;
}

extern "C" s32 PhotoMode_Update(PlayState* play) {
    if (sToggle) {
        sToggle = false;
        if (sOpen) {
            Close();
        } else if (MayOpen(play)) {
            Open(play);
        } else {
            Audio_PlaySfx(NA_SE_SY_ERROR);
        }
    }
    if (!sOpen) {
        return sClosing > 0 && sClosing-- > 0;
    }
    if (sToggleLive) {
        sToggleLive = false;
        // Not halfway through a door or the like.
        if (!sLive || MayOpen(play)) {
            sLive = !sLive;
            sYawSpeed = sPitchSpeed = {};
            sLiveShown = ImGui::GetTime();
        } else {
            Audio_PlaySfx(NA_SE_SY_ERROR);
        }
    }
    Input* input = CONTROLLER1(&play->state);
    if (CHECK_BTN_ALL(input->press.button, BTN_START)) {
        sStartPressed = true;
    }
    if (sLive && play->gameOverCtx.state != GAMEOVER_INACTIVE) {
        Close();
        return false;
    }
    RunShutter();
    if (sLive) {
        // Neither the pause screen nor the quick items could be seen.
        input->press.button &= ~BTN_START;
        input->cur.button &= ~(BTN_START | BTN_CUSTOM_QUICK_ITEMS);
        // The game goes on with its own camera, except that Link walks the way this one looks.
        Camera* camera = GET_ACTIVE_CAM(play);
        *camera = sGameCamera;
        camera->inputDir.y = (s16)(s32)((sPose.yaw + 180.0f) / 360.0f * 65536.0f);
        ShrinkWindow_Letterbox_SetSize(sLetterbox);
        ShrinkWindow_Letterbox_SetSizeTarget(sLetterboxTarget);
        return false;
    }
    Spin();
    PlaceCamera(play);
    return true;
}

extern "C" void PhotoMode_AfterUpdate(PlayState* play) {
    if (!sOpen || !sLive) {
        return;
    }
    sGameCamera = *GET_ACTIVE_CAM(play);
    sLetterbox = ShrinkWindow_Letterbox_GetSize();
    sLetterboxTarget = ShrinkWindow_Letterbox_GetSizeTarget();
    ShrinkWindow_Letterbox_SetSizeTarget(0);
    ShrinkWindow_Letterbox_SetSize(0);
    if ((sSpinning || sFollowing) && !sFlying && GET_PLAYER(play) != nullptr) {
        // Around Link wherever he goes.
        const Actor& link = GET_PLAYER(play)->actor;
        const Vec went = ToVec(link.world.pos) - ToVec(link.prevPos);
        sPose.pivot = sPose.pivot + went;
        sFrom.pivot = sFrom.pivot + went;
        sTo.pivot = sTo.pivot + went;
    }
    Spin();
    TurnWithStick();
    PlaceCamera(play);
}

extern "C" s32 PhotoMode_ShowsText(void) {
    return !sOpen || sLive;
}

extern "C" s32 PhotoMode_IsOpen(void) {
    return sOpen;
}

extern "C" s32 PhotoMode_HidesActor(Actor* actor) {
    return actor->category == ACTORCAT_ENEMY && CVarGetInteger(CVAR_PHOTO_HIDE_ENEMIES, 0) != 0;
}

extern "C" f32 PhotoMode_LensReach(void) {
    return sOpen ? std::max(Reach(), 1.0f) : 1.0f;
}
