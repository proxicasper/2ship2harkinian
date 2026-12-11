#ifndef EXTRA_BONES_H
#define EXTRA_BONES_H

// Extra bones: moving parts added to a character by a mod (a tail, extra joints),
// stored next to the game's own resources so the original skeleton and animations
// are unchanged and stock builds simply ignore them.
//
// <skeleton path>_extra (Blob): "XBN1", u32 count, then per bone:
//   s16 parent    (>= 0: game limb index, 0 = root limb; < 0: extra bone -(parent + 1))
//   s16 pos[3]    joint position relative to the parent
//   s16 rest[3]   rotation (x, y, z) used when the animation has no data for it
//   u32 length + display-list path (may be empty)
//   Bones are listed parents first.
// <animation path>_extra (Blob): "XBA1", u16 bone count, u16 frame count, then
//   s16 rotation[frame][bone][3].

#ifdef __cplusplus
extern "C" {
#endif

#include "z64.h"

/// Number of extra bones the skeleton draws (0 if it has none); begins a draw.
s32 ExtraBones_Begin(void** skeleton, Actor* actor);
/// Draws the extra bones attached to game limb `limb` (0 = root) at the current matrix.
void ExtraBones_DrawChildren(PlayState* play, void** skeleton, s32 limb);
/// Sets the matrix slots for the extra bones (after the skeleton's own slots).
void ExtraBones_SetMatrices(Mtx* extraMatrices);
/// Ends the draw started by ExtraBones_Begin.
void ExtraBones_End(void);

// The new bones follow the game's own pose operations on frame tables: a loaded animation
// frame, a copy, a blend (base = lerp(base, mod, weight)) and a copy through a limb map.
void ExtraBones_OnLoadFrame(const char* animationPath, s32 frame, Vec3s* frameTable);
void ExtraBones_OnCopy(Vec3s* dest, Vec3s* src);
void ExtraBones_OnInterp(Vec3s* base, Vec3s* mod, f32 weight);
void ExtraBones_OnCopyUsingMap(Vec3s* dest, Vec3s* src, u8* limbCopyMap, s32 vecCount, s32 inverted);

#ifdef __cplusplus
}
#endif

#endif
