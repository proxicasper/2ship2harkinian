#ifndef ARTIST_HUB_QUICK_ITEMS_H
#define ARTIST_HUB_QUICK_ITEMS_H

// Quick item switching: hold the Quick Items button (Settings > Controls) and the world stops while
// you pick an item with the stick and put it on an item button. "Artist Hub" > "HUD".

#ifdef __cplusplus
extern "C" {
#endif

#include "z64.h"

/// What the row shows this frame.
typedef struct {
    s32 count;
    s32 selected; // index into the lists below
    f32 slide;    // how far, in tiles, the row still has to move to settle
    s32 otherPage; // the other list (masks or items) has something in it
    u8 icons[24]; // item ids, for the icon
    u8 names[24]; // item ids, for the name
    u8 on[24];    // the item button it's on (EQUIP_SLOT_C_LEFT...), or 0
    s16 ammo[24]; // -1: doesn't run out
} QuickItemsView;

/// Once per game frame, before the pause menu is looked at. Opens, moves and closes the row.
void QuickItems_Update(PlayState* play);
/// True while the row is open and the world should stand still.
s32 QuickItems_IsOpen(void);
/// The open row, or NULL.
const QuickItemsView* QuickItems_View(void);
/// The item carousel (Modern Controls): puts the next (1) or previous (-1) item on the item button, without opening.
void QuickItems_Step(PlayState* play, s32 step);
/// Moves the open row one item that way (1 or -1), as the stick does.
void QuickItems_Browse(s32 step);
/// Where the item on the carousel's button is among the items (-1 when it's none of them), and how many there are.
void QuickItems_Position(s32* index, s32* count);

#ifdef __cplusplus
}
#endif

#endif
