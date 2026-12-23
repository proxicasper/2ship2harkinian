#ifndef ARTIST_HUB_PHOTO_MODE_H
#define ARTIST_HUB_PHOTO_MODE_H

// Photo mode: the world stands still and the camera flies free, with Blender's viewport controls.
// "Artist Hub" > "Photo Mode", or F3. Space takes a picture, Shift + Space a video, into the album
// (PhotoAlbum.h). Ctrl + Space lets the world move: controllers then play the game, and the mouse, the keyboard and the
// right stick keep the camera. Clicking the right stick makes it steady: slow, and easing in and out. L, or the
// controller button chosen in the menu, makes it follow Link. F10 films outside photo mode as well.

#define CVAR_PHOTO_DOF "gArtistHub.Photo.DepthOfField"
#define CVAR_PHOTO_BLUR "gArtistHub.Photo.Blur"
#define CVAR_PHOTO_SHARP "gArtistHub.Photo.SharpRange"
#define CVAR_PHOTO_LENS "gArtistHub.Photo.FocalLength"
#define CVAR_PHOTO_HIDE_ENEMIES "gArtistHub.Photo.HideEnemies"
#define CVAR_PHOTO_SPIN_SECONDS "gArtistHub.Photo.SpinSeconds"
#define CVAR_PHOTO_SPIN_LEFT "gArtistHub.Photo.SpinLeft"
#define CVAR_PHOTO_FOLLOW_BUTTON "gArtistHub.Photo.FollowButton" // an SDL_GameControllerButton, or -1 for none
#define PHOTO_FOLLOW_BUTTON_DEFAULT 4                              // SDL_CONTROLLER_BUTTON_BACK
#define PHOTO_SPIN_DEFAULT 24.0f // seconds for once around
#define PHOTO_SPIN_MIN 4.0f
#define PHOTO_SPIN_MAX 600.0f
#define PHOTO_LENS_MIN 12.0f // millimetres, on a full-frame camera (24 mm high)
#define PHOTO_LENS_MAX 200.0f
#define PHOTO_LENS_DEFAULT 20.8f // the game's own 60 degrees
#define PHOTO_BLUR_DEFAULT 0.5f
#define PHOTO_SHARP_DEFAULT 20.0f

#ifdef __cplusplus
extern "C" {
#endif

#include "z64.h"

/// Once per game frame, before the world moves. Opens and closes photo mode and places its camera.
/// True while the world should stand still.
s32 PhotoMode_Update(PlayState* play);
/// Once per game frame, after the world moved: puts photo mode's camera back if the world moves while it's open.
void PhotoMode_AfterUpdate(PlayState* play);
/// True while photo mode is open: the HUD isn't drawn.
s32 PhotoMode_IsOpen(void);
/// False while photo mode holds the world still. When the world moves, Link may be spoken to.
s32 PhotoMode_ShowsText(void);
/// How many times nearer than the game's own view the lens makes things look; 1 for wider lenses and outside photo
/// mode. What's left out or simplified because it's far away has to ask.
f32 PhotoMode_LensReach(void);
/// True for enemies while Hide Enemies is on, in or out of photo mode: they stay where they are, but aren't drawn, don't
/// move or hurt, and can't be targeted. They are back as soon as it's off.
s32 PhotoMode_HidesActor(Actor* actor);

#ifdef __cplusplus
}

#include <ship/window/gui/GuiWindow.h>
#include <unordered_map>

namespace PhotoMode {

/// Opens or closes photo mode at the next game frame.
void Toggle();
/// The camera going around Link by itself, or around what's in the middle when he isn't in the picture.
void ToggleSpin();
bool IsSpinning();
/// Starts or stops a video (VideoRecorder.h). Leaving photo mode stops it too.
void ToggleRecording();
/// The controller buttons that may be chosen to make the camera follow Link, and their names.
const std::unordered_map<int32_t, const char*>& FollowButtons();

/// Always there, but only draws the list of controls. Runs once per picture, so it's also where the mouse,
/// keyboard and controller are read.
class Window : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;

    void InitElement() override {
    }
    void DrawElement() override {
    }
    void UpdateElement() override {
    }
    void Draw() override;
};

} // namespace PhotoMode
#endif

#endif
