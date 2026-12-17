#ifndef ARTIST_HUB_EFFECTS_H
#define ARTIST_HUB_EFFECTS_H

// Artist Hub screen effects (bloom, ambient occlusion, haze, colour grading). Settings
// live in the "Artist Hub" menu; everything is off by default.

#ifdef __cplusplus
extern "C" {
#endif

#include "z64.h"

/// Called once the world is drawn, before the HUD: snapshots the world so the HUD can be
/// left out of the effects, and passes this frame's settings to the renderer.
void ArtistHubEffects_OnWorldDrawn(PlayState* play);
// Call right after the skybox is drawn, before any scenery.
void ArtistHubEffects_OnSkyDrawn(PlayState* play);
// True when the effects draw the sky this frame, with its own sun and stars (the game then
// skips drawing its own).
int ArtistHubEffects_DrawsSky(void);
// Right before the scenery is drawn: starts Godlight's shadows when they are on.
void ArtistHubEffects_BeginWorld(PlayState* play);
// How much is left of the game's own round shadows, 1 (all) to 0.
float ArtistHubEffects_FakeShadows(void);
// The way to a light, as a unit vector. The sun and the moon exactly: the game rounds theirs, so light that follows them
// moves in steps.
void ArtistHubEffects_LightDirection(const LightParams* light, float to[3]);

// The colours of the sky right now, straight up and at the horizon. 0 under a ceiling.
int ArtistHubEffects_SkyColors(PlayState* play, float zenith[3], float horizon[3]);

#ifdef __cplusplus
}
#endif

#endif
