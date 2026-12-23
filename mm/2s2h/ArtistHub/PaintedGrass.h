#ifndef ARTIST_HUB_PAINTED_GRASS_H
#define ARTIST_HUB_PAINTED_GRASS_H

#define CVAR_PAINTED_GRASS "gArtistHub.PaintedGrass"
#define CVAR_GRASS_WIND "gArtistHub.GrassWind"
#define CVAR_GRASS_WIND_DIRECTION "gArtistHub.GrassWindDirection"
#define CVAR_GRASS_GUST_SIZE "gArtistHub.GrassGustSize"
#define CVAR_GRASS_WIND_SHINE "gArtistHub.GrassWindShine"
#define CVAR_GRASS_CONTRAST "gArtistHub.GrassContrast"
#define CVAR_GRASS_SATURATION "gArtistHub.GrassSaturation"
#define GRASS_WIND_DEFAULT 0.51f
#define CVAR_GRASS_WIND_SPEED "gArtistHub.GrassWindSpeed"
#define GRASS_WIND_SPEED_DEFAULT 0.77f
#define GRASS_WIND_DIRECTION_DEFAULT 290.0f
#define GRASS_GUST_SIZE_DEFAULT 235.0f
#define GRASS_WIND_SHINE_DEFAULT 0.41f
#define GRASS_CONTRAST_DEFAULT 1.0f
#define GRASS_CONTRAST_LOWEST 0.5f
#define GRASS_CONTRAST_HIGHEST 2.0f
#define GRASS_SATURATION_DEFAULT 1.0f
#define GRASS_SATURATION_HIGHEST 2.0f
#define CVAR_GRASS_LOOSE "gArtistHub.GrassLooseness"
#define GRASS_LOOSE_DEFAULT 1.5f

#ifdef __cplusplus
extern "C" {
#endif

#include "z64.h"

// Right before the scenery is drawn: draws the grass a mod has painted for this scene, if any.
void PaintedGrass_Draw(PlayState* play);
// Reads the scene's grass again before it's drawn next, as its file has changed.
void PaintedGrass_Reload(void);

#ifdef __cplusplus
}
#endif

#endif
