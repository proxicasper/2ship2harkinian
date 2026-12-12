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

#ifdef __cplusplus
}
#endif

#endif
