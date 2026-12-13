#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Whether shaders are still being built for the start of the game.
int ArtistHubLoading_Busy(void);

// How far along that is, 0 to 1, or below 0 while there's no need for a loading bar.
float ArtistHubLoading_Progress(void);

#ifdef __cplusplus
}
#endif
