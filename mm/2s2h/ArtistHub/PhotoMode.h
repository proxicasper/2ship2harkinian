#ifndef ARTIST_HUB_PHOTO_MODE_H
#define ARTIST_HUB_PHOTO_MODE_H

// Photo mode: the world stands still and the camera flies free, with Blender's viewport controls.
// "Artist Hub" > "Photo Mode", or F3. Space takes a picture, into the album (PhotoAlbum.h).

#define CVAR_PHOTO_DOF "gArtistHub.Photo.DepthOfField"
#define CVAR_PHOTO_BLUR "gArtistHub.Photo.Blur"
#define CVAR_PHOTO_SHARP "gArtistHub.Photo.SharpRange"
#define CVAR_PHOTO_LENS "gArtistHub.Photo.FocalLength"
#define CVAR_PHOTO_HIDE_ENEMIES "gArtistHub.Photo.HideEnemies"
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
/// True while photo mode is open: the HUD and text boxes aren't drawn.
s32 PhotoMode_IsOpen(void);
/// How many times nearer than the game's own view the lens makes things look; 1 for wider lenses and outside photo
/// mode. What's left out or simplified because it's far away has to ask.
f32 PhotoMode_LensReach(void);
/// True for enemies while Hide Enemies is on, in or out of photo mode: they stay where they are, but aren't drawn, don't
/// move or hurt, and can't be targeted. They are back as soon as it's off.
s32 PhotoMode_HidesActor(Actor* actor);

#ifdef __cplusplus
}

#include <ship/window/gui/GuiWindow.h>

namespace PhotoMode {

/// Opens or closes photo mode at the next game frame.
void Toggle();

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
