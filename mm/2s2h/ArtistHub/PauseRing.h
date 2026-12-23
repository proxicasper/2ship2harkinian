#ifndef ARTIST_HUB_PAUSE_RING_H
#define ARTIST_HUB_PAUSE_RING_H

// The pause screen's pages stand in a ring around the camera, like the sides of a box seen from inside, and the
// camera turns from one to the next. This is where the ring is laid out: which pages, in what order, how far out and
// where the camera stands for each. With four pages it's the game's own box; more pages make more sides.

#include "z64pause_menu.h"

#ifdef __cplusplus
extern "C" {
#endif

/// How many pages stand in the ring.
int PauseRing_Count(void);
/// The page `steps` along from `page`: +1 is the next one to the right, -1 to the left.
PauseMenuPage PauseRing_Neighbour(PauseMenuPage page, int steps);
/// True when `page` is right beside `other` in the ring.
int PauseRing_AreNeighbours(PauseMenuPage page, PauseMenuPage other);
/// Which way the page faces the camera, in radians around the up axis.
float PauseRing_Yaw(PauseMenuPage page);
/// How far every page stands from the middle, so that neighbours meet at their edges.
float PauseRing_Distance(void);
/// Where the camera stands to look straight at `page`.
void PauseRing_Eye(PauseMenuPage page, float* x, float* z);

#ifdef __cplusplus
}
#endif

#endif
