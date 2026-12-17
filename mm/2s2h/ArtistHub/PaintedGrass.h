#ifndef ARTIST_HUB_PAINTED_GRASS_H
#define ARTIST_HUB_PAINTED_GRASS_H

#define CVAR_PAINTED_GRASS "gArtistHub.PaintedGrass"
#define CVAR_GRASS_WIND "gArtistHub.GrassWind"
#define CVAR_GRASS_WIND_DIRECTION "gArtistHub.GrassWindDirection"
#define CVAR_GRASS_GUST_SIZE "gArtistHub.GrassGustSize"
#define CVAR_GRASS_WIND_SHINE "gArtistHub.GrassWindShine"
#define GRASS_WIND_DEFAULT 0.5f
#define CVAR_GRASS_WIND_SPEED "gArtistHub.GrassWindSpeed"
#define GRASS_WIND_SPEED_DEFAULT 1.0f
#define GRASS_WIND_DIRECTION_DEFAULT 45.0f
#define GRASS_GUST_SIZE_DEFAULT 1200.0f
#define GRASS_WIND_SHINE_DEFAULT 0.4f

#ifdef __cplusplus
extern "C" {
#endif

#include "z64.h"

// Right before the scenery is drawn: draws the grass a mod has painted for this scene, if any.
void PaintedGrass_Draw(PlayState* play);

#ifdef __cplusplus
}
#endif

#endif
