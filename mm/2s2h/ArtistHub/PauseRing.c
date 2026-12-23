#include "PauseRing.h"

#include <math.h>

// The pages in the order the camera turns to them going right. To add a page, put it here (and give it a row in the
// pause screen's page table, sPages in z_kaleido_scope_NES.c).
static const PauseMenuPage kRing[] = { PAUSE_ITEM, PAUSE_MAP, PAUSE_QUEST, PAUSE_MASK, PAUSE_SAVE };
#define RING_COUNT ((int)(sizeof(kRing) / sizeof(kRing[0])))

// The game's box: each page stands 93 units out, so half a page is 93 wide, and the camera stands 64 units back
// from the middle on the other side, 157 from the page it looks at.
static const float kHalfPageWidth = 93.0f;
static const float kCameraToPage = 157.0f;

static const float kPi = 3.14159265f;

static int Place(PauseMenuPage page) {
    for (int i = 0; i < RING_COUNT; i++) {
        if (kRing[i] == page) {
            return i;
        }
    }
    return 0; // not in the ring (the world map is the map page seen closer): treat it as the first
}

int PauseRing_Count(void) {
    return RING_COUNT;
}

PauseMenuPage PauseRing_Neighbour(PauseMenuPage page, int steps) {
    return kRing[((Place(page) + steps) % RING_COUNT + RING_COUNT) % RING_COUNT];
}

int PauseRing_AreNeighbours(PauseMenuPage page, PauseMenuPage other) {
    return PauseRing_Neighbour(page, 1) == other || PauseRing_Neighbour(page, -1) == other;
}

float PauseRing_Yaw(PauseMenuPage page) {
    return -2.0f * kPi * Place(page) / RING_COUNT;
}

float PauseRing_Distance(void) {
    return kHalfPageWidth / tanf(kPi / RING_COUNT);
}

void PauseRing_Eye(PauseMenuPage page, float* x, float* z) {
    // The page faces the camera from (-sin yaw, -cos yaw); the camera stands behind the middle, opposite it.
    const float yaw = PauseRing_Yaw(page);
    const float back = kCameraToPage - PauseRing_Distance();
    *x = back * sinf(yaw);
    *z = back * cosf(yaw);
}
