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
// Reads the water drawn in Blender again, as its file has changed.
void ArtistHubWater_Reload(void);
s32 ArtistHubWater_FromObjects(PlayState* play);
// Whether this moving texture is the shine on the sand at the sea, which would show up to the edge, wherever the waves are.
s32 ArtistHubWater_StillSand(PlayState* play, s32 segment);
// Whether this place in the game's water is bare sand right now, as the wave is further out. depth: below the surface.
s32 ArtistHubWater_Dry(PlayState* play, const Vec3f* pos, f32 depth);
// A ring in the water. 1: Better Water draws it, only where there is water right now; 0: the game draws its own.
s32 ArtistHubWater_Ring(PlayState* play, const void* of, f32 x, f32 y, f32 z, f32 wide, f32 strong);
// After an actor is drawn. from: where what it drew see-through starts.
void ArtistHubWater_ActorDrawn(PlayState* play, Actor* actor, Gfx* from);

// Mist around something, standing on `foot`, instead of the game's own. 0 while it's off.
int ArtistHubMist_Add(PlayState* play, const Vec3f* foot, float radius, float height, const u8 color[3]);
// Draws the mist, once everything in the world is drawn.
void ArtistHubMist_Draw(PlayState* play);

#ifdef __cplusplus
}
#endif

#endif
