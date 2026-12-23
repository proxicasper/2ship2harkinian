#ifndef ARTIST_HUB_SWIM_DASH_H
#define ARTIST_HUB_SWIM_DASH_H

// Human Link's swim dash, as in Breath of the Wild: while swimming, one press of the jump button sends him forward in
// a straight burst that slows back to his usual speed while the dash animation plays once. It plays the animation in the dash
// slot (SWIM_DASH_ANIMATION in z_player.c, an animation the game never uses) when a mod in mods/ replaces it, otherwise
// the Artist Hub's own dash (assets/custom/objects/gameplay_keep/gPlayerAnim_artisthub_swim_dash, in 2ship.o2r), and
// without either his usual stroke, faster. Make one with the Blender extension: load an animation, set "Replaces:" to
// gPlayerAnim_link_magic_kaze1, and export.

#include "z64.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SWIM_DASH_SPEED 9.0f      // the burst; his usual stroke tops out near 3.5
#define SWIM_DASH_END_SPEED 3.5f  // what the burst slows down to
#define SWIM_DASH_SLOWDOWN 0.4f   // speed lost each game frame
// How fast the dash animation plays. At 1 the game moves it 1.5 frames each game frame: 30 a second, the speed the
// Blender extension previews at.
#define SWIM_DASH_PACE 1.0f
#define SWIM_DASH_STROKE_PACE 1.6f // how much faster his usual stroke plays when there's no dash animation

/// True while the dash is available: Modern Controls on, human Link swimming. For the HUD's "Dash".
int SwimDash_Available(void);
/// True when Link should start a dash: human and swimming, with the jump button pressed in the water a moment ago
/// (the press is used up, and presses are ignored until SwimDash_Ended: the caller starts the dash).
int SwimDash_Wanted(Player* player);
/// The dash has finished or was cut short, so the next press counts.
void SwimDash_Ended(void);
/// The dash animation to play: `slot` (a resource path) when a mod replaces it, else the Artist Hub's own, else NULL.
const char* SwimDash_Animation(const char* slot);

#ifdef __cplusplus
}
#endif

#endif
