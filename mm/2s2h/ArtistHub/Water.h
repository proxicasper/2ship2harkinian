#ifndef ARTIST_HUB_WATER_H
#define ARTIST_HUB_WATER_H

#define CVAR_WATER(name) "gArtistHub.Water" name

#ifdef __cplusplus
extern "C" {
#endif

#include "z64.h"

// Around the drawing of the rooms: finds the water they draw, then lays Better Water over it.
void ArtistHubWater_Begin(PlayState* play);
void ArtistHubWater_Draw(PlayState* play);

// Mist around something, standing on `foot`, instead of the game's own. 0 while it's off.
int ArtistHubMist_Add(PlayState* play, const Vec3f* foot, float radius, float height, const u8 color[3]);
// Draws the mist, once everything in the world is drawn.
void ArtistHubMist_Draw(PlayState* play);

#ifdef __cplusplus
}
#endif

#endif
