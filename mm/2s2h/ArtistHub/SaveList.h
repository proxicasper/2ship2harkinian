#ifndef ARTIST_HUB_SAVE_LIST_H
#define ARTIST_HUB_SAVE_LIST_H

// The Save page's list of recent saves (z_kaleido_save.c): each with a small picture of the game, where Link was and
// when it was saved. Read from SaveSlots when the list opens, so drawing it every frame touches no files.

#ifdef __cplusplus
extern "C" {
#endif

#define SAVE_LIST_MOST 5            // how many saves the list shows, newest first
#define SAVE_LIST_PICTURE_WIDTH 32  // a save's picture, in page units (RGBA32; sharper underneath)
#define SAVE_LIST_PICTURE_HEIGHT 18

/// Reads the newest saves again; how many there are (up to SAVE_LIST_MOST).
int SaveList_Refresh(void);
/// From the last refresh. `index` 0 is the newest.
int SaveList_Count(void);
const char* SaveList_Place(int index);
const char* SaveList_When(int index);
/// The save's picture (SAVE_LIST_PICTURE_WIDTH x HEIGHT, RGBA32), or NULL when it has none.
const void* SaveList_Picture(int index);

#ifdef __cplusplus
}
#endif

#endif
