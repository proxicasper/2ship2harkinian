#ifndef ARTIST_HUB_SAVE_PAGE_PICTURES_H
#define ARTIST_HUB_SAVE_PAGE_PICTURES_H

// Pictures for the pause screen's Save page (z_kaleido_save.c), drawn with code and made once.

#ifdef __cplusplus
extern "C" {
#endif

#define SAVE_PAGE_DOT_SIZE 16 // one of the "Saving" spinner's dots: a white disc, IA8
// The box around the chosen button: a thin rounded outline with a soft glow, IA8. The picture has room for the glow
// around the box itself.
#define SAVE_PAGE_FRAME_WIDTH 56
#define SAVE_PAGE_FRAME_HEIGHT 28
#define SAVE_PAGE_FRAME_GLOW_ROOM 4
// The same box around the chosen save in the list.
#define SAVE_PAGE_ROW_FRAME_WIDTH 144
#define SAVE_PAGE_ROW_FRAME_HEIGHT 30

const void* SavePagePictures_Dot(void);
const void* SavePagePictures_Frame(void);
const void* SavePagePictures_RowFrame(void);

#ifdef __cplusplus
}
#endif

#endif
