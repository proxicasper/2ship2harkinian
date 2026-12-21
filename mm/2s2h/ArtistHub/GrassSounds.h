#ifndef ARTIST_HUB_GRASS_SOUNDS_H
#define ARTIST_HUB_GRASS_SOUNDS_H

// The sounds a mod brings along for its painted grass, mixed into the game's own right before they're played.

#define CVAR_GRASS_BRUSH_VOLUME "gArtistHub.GrassBrushVolume"
#define GRASS_BRUSH_VOLUME_DEFAULT 1.0f
#define CVAR_GRASS_RUSTLE_VOLUME "gArtistHub.GrassRustleVolume"
#define GRASS_RUSTLE_VOLUME_DEFAULT 0.91f

#ifdef __cplusplus
// The sounds for a scene's grass, or none. Right after its grass is loaded.
void GrassSounds_Load(const char* scene);
// Every frame the grass is there: how loud it rustles in the wind, after the wind has been set.
void GrassSounds_Rustle(const float eye[3], const float at[3]);

extern "C" {
#endif

#include "z64.h"

// A step of Link's: where painted grass is tall, it brushes against him, on top of the game's footstep. `speed` as for
// the game's own footsteps: 6 and up is a full run.
void GrassSounds_Step(const Vec3f* foot, const Vec3f* projected, f32 speed);

// On the audio thread: adds what is playing to `frames` pairs of samples.
void GrassSounds_Mix(s16* samples, u32 frames);

#ifdef __cplusplus
}
#endif

#endif
