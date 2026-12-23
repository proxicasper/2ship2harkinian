// 2S2H [Artist Hub] The save and load page (PAUSE_SAVE): the pause screen's fifth side.
// Left quarter: a Save button above a Load button. Saving shows a spinner, then whether it worked, on the right.
// Load lists the newest saves on the right; choosing one asks "Load this save?" before loading it.

#include "z_kaleido_scope.h"
#include "2s2h/ArtistHub/PauseTitles.h"
#include "2s2h/ArtistHub/SaveList.h"
#include "2s2h/ArtistHub/SavePagePictures.h"
#include "2s2h/ArtistHub/SaveSlots.h"
#include "2s2h/Enhancements/FrameInterpolation/FrameInterpolation.h"

// ---- Layout, in the page's own units (the page is 240 x 160, centred; y goes up) ----------------------------------

typedef struct {
    s16 x, y; // the centre
} SavePagePoint;

typedef enum {
    SAVE_PAGE_BUTTON_SAVE,
    SAVE_PAGE_BUTTON_LOAD,
    SAVE_PAGE_BUTTON_MAX,
} SavePageButton;

typedef struct {
    const char* word;
    SavePagePoint at;
} SavePageButtonLook;

static const SavePageButtonLook sButtons[SAVE_PAGE_BUTTON_MAX] = {
    { "Save", { -72, 24 } },
    { "Load", { -72, -4 } },
};

#define SAVE_PAGE_WORD_WIDTH 48     // a button's word, IA4
#define SAVE_PAGE_MESSAGE_WIDTH 176 // "Saving", "Saved successfully", why it couldn't, IA4
static const SavePagePoint sMessageAt = { 34, 0 }; // the right side's middle
static const SavePagePoint sSpinnerAt = { 34, 20 };

// The list of saves: rows from the top down, each a picture with two lines beside it (where, then when).
#define SAVE_LIST_CENTRE_X 30
#define SAVE_LIST_TOP_Y 40
#define SAVE_LIST_ROW_STEP 22
#define SAVE_LIST_PICTURE_X -21   // the picture's centre
#define SAVE_LIST_TEXT_LEFT -2    // where the lines start
#define SAVE_LIST_TEXT_WIDTH 128  // a line's picture, IA4; drawn smaller
#define SAVE_LIST_TEXT_SCALE 0.62f
#define SAVE_LIST_PLACE_RISE 4    // the lines, above and below the row's middle
#define SAVE_LIST_WHEN_DROP 5
static const char* const sNoSaves = "No saves yet";

// "Load this save?" with Yes and No under it, in place of the list.
static const SavePagePoint sQuestionAt = { 34, 16 };
static const SavePageButtonLook sAnswers[] = {
    { "Yes", { 10, -12 } },
    { "No", { 58, -12 } },
};
#define SAVE_PAGE_ANSWER_YES 0
#define SAVE_PAGE_ANSWER_NO 1

// ---- Timing, in game updates (20 a second) ------------------------------------------------------------------------

#define SAVE_PAGE_SAVING_TIME 30      // the spinner shows at least this long, so saving is seen
#define SAVE_PAGE_RESULT_TIME 50      // then whether it worked
// The "Saving" spinner: dots in a ring that stay put, each fading out and back in turn, so the brightest one goes
// round clockwise.
#define SAVE_PAGE_SPINNER_DOTS 8
#define SAVE_PAGE_SPINNER_RING 10.0f // the ring's radius, in page units
#define SAVE_PAGE_SPINNER_DOT 4.5f   // a dot's width at its normal size
#define SAVE_PAGE_SPINNER_PULSE 20   // updates for one dot to fade in and out (1 second)
#define SAVE_PAGE_DOT_FAINTEST 0.15f // a dot's least opacity
#define SAVE_PAGE_DOT_SMALLEST 1.0f  // its size when faintest and when brightest (the same: only its opacity changes)
#define SAVE_PAGE_DOT_LARGEST 1.0f
#define SAVE_PAGE_BREATH_STEP (0x10000 / 50) // the box breathes in and out once every 50 updates (2.5 seconds)
#define SAVE_PAGE_BREATH_LOWEST 0.45f       // how faint it gets, of fully opaque

// Where the cursor is while it's on the page (not on a side arrow).
typedef enum {
    SAVE_PAGE_ON_BUTTONS,
    SAVE_PAGE_ON_LIST,
    SAVE_PAGE_ON_QUESTION,
} SavePagePlace;

typedef enum {
    SAVE_PAGE_IDLE,
    SAVE_PAGE_SAVING,
    SAVE_PAGE_SAVED,
    SAVE_PAGE_NOT_SAVED,
} SavePageActivity;

static SavePageButton sChosen = SAVE_PAGE_BUTTON_SAVE;
static SavePageActivity sActivity = SAVE_PAGE_IDLE;
static s16 sActivityTimer = 0;
static s16 sSpinnerTime = 0; // updates since saving started
static const char* sWhyNotSaved = NULL;
static s16 sBreath = 0;
static s32 sSaveWorked = false;
static SavePagePlace sPlace = SAVE_PAGE_ON_BUTTONS;
static s32 sListOpen = false; // from pressing Load until saving
static s32 sListChosen = 0;
static s32 sAnswer = SAVE_PAGE_ANSWER_NO;

// ---- Drawing --------------------------------------------------------------------------------------------------------

// A quad `w` x `h` centred on `at`, its texture drawn at its own size.
static void KaleidoScope_SetSaveQuad(Vtx* vtx, SavePagePoint at, s16 w, s16 h, s16 offsetY, u8 alpha) {
    s32 i;

    for (i = 0; i < 4; i++) {
        vtx[i].v.ob[0] = at.x - w / 2 + ((i & 1) ? w : 0);
        vtx[i].v.ob[1] = at.y + offsetY + h / 2 - ((i & 2) ? h : 0);
        vtx[i].v.ob[2] = 0;
        vtx[i].v.flag = 0;
        vtx[i].v.tc[0] = (i & 1) ? (w << 5) : 0;
        vtx[i].v.tc[1] = (i & 2) ? (h << 5) : 0;
        vtx[i].v.cn[0] = vtx[i].v.cn[1] = vtx[i].v.cn[2] = 255;
        vtx[i].v.cn[3] = alpha;
    }
}

static Gfx* KaleidoScope_DrawSaveQuadIA4(Gfx* gfx, GraphicsContext* gfxCtx, const void* texture, SavePagePoint at,
                                         s16 w, s16 h, s16 offsetY, u8 alpha) {
    Vtx* vtx = GRAPH_ALLOC(gfxCtx, 4 * sizeof(Vtx));

    KaleidoScope_SetSaveQuad(vtx, at, w, h, offsetY, alpha);
    gSPVertex(gfx++, vtx, 4, 0);
    return Gfx_DrawTexQuad4b(gfx, (TexturePtr)texture, G_IM_FMT_IA, w, h, 0);
}

static Gfx* KaleidoScope_DrawSaveQuadIA8(Gfx* gfx, GraphicsContext* gfxCtx, const void* texture, SavePagePoint at,
                                         s16 w, s16 h, s16 offsetY, u8 alpha) {
    Vtx* vtx = GRAPH_ALLOC(gfxCtx, 4 * sizeof(Vtx));

    KaleidoScope_SetSaveQuad(vtx, at, w, h, offsetY, alpha);
    gSPVertex(gfx++, vtx, 4, 0);
    return Gfx_DrawTexQuadIA8(gfx, (TexturePtr)texture, w, h, 0);
}

// The chosen button has a white box around it while the cursor is on the buttons, slowly fading in and out.
static u8 KaleidoScope_SaveFrameAlpha(u8 alpha) {
    const f32 breath = (1.0f - Math_CosS(sBreath)) * 0.5f; // 0 to 1 and back, easing at both ends

    return alpha * (SAVE_PAGE_BREATH_LOWEST + (1.0f - SAVE_PAGE_BREATH_LOWEST) * (1.0f - breath));
}

static void KaleidoScope_DrawSaveButtons(PlayState* play) {
    PauseContext* pauseCtx = &play->pauseCtx;
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    s32 i;

    OPEN_DISPS(gfxCtx);
    for (i = 0; i < SAVE_PAGE_BUTTON_MAX; i++) {
        gDPPipeSync(POLY_OPA_DISP++);
        gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, 255, 255, 255, pauseCtx->alpha);
        if ((pauseCtx->cursorSpecialPos == 0) && (sPlace == SAVE_PAGE_ON_BUTTONS) && (i == (s32)sChosen)) {
            gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, 255, 255, 255, KaleidoScope_SaveFrameAlpha(pauseCtx->alpha));
            POLY_OPA_DISP = KaleidoScope_DrawSaveQuadIA8(POLY_OPA_DISP, gfxCtx, SavePagePictures_Frame(), sButtons[i].at,
                                                         SAVE_PAGE_FRAME_WIDTH, SAVE_PAGE_FRAME_HEIGHT,
                                                         pauseCtx->offsetY, pauseCtx->alpha);
            gDPPipeSync(POLY_OPA_DISP++);
            gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, 255, 255, 255, pauseCtx->alpha);
        }
        POLY_OPA_DISP = KaleidoScope_DrawSaveQuadIA4(POLY_OPA_DISP, gfxCtx,
                                                     PauseTitles_Word(sButtons[i].word, SAVE_PAGE_WORD_WIDTH),
                                                     sButtons[i].at, SAVE_PAGE_WORD_WIDTH, 16, pauseCtx->offsetY,
                                                     pauseCtx->alpha);
    }
    CLOSE_DISPS(gfxCtx);
}

static Gfx* KaleidoScope_DrawSaveQuadRGBA32(Gfx* gfx, GraphicsContext* gfxCtx, const void* texture,
                                            SavePagePoint at, s16 w, s16 h, s16 offsetY, u8 alpha) {
    Vtx* vtx = GRAPH_ALLOC(gfxCtx, 4 * sizeof(Vtx));

    KaleidoScope_SetSaveQuad(vtx, at, w, h, offsetY, alpha);
    gSPVertex(gfx++, vtx, 4, 0);
    gDPLoadTextureBlock(gfx++, texture, G_IM_FMT_RGBA, G_IM_SIZ_32b, w, h, 0, G_TX_NOMIRROR | G_TX_CLAMP,
                        G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
    gSP1Quadrangle(gfx++, 0, 2, 3, 1, 0);
    return gfx;
}

// The chosen thing has a box around it that breathes; `frame` and its size say which box.
static void KaleidoScope_DrawSaveFrame(PlayState* play, const void* frame, SavePagePoint at, s16 w, s16 h) {
    PauseContext* pauseCtx = &play->pauseCtx;
    GraphicsContext* gfxCtx = play->state.gfxCtx;

    OPEN_DISPS(gfxCtx);
    gDPPipeSync(POLY_OPA_DISP++);
    gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, 255, 255, 255, KaleidoScope_SaveFrameAlpha(pauseCtx->alpha));
    POLY_OPA_DISP = KaleidoScope_DrawSaveQuadIA8(POLY_OPA_DISP, gfxCtx, frame, at, w, h, pauseCtx->offsetY,
                                                 pauseCtx->alpha);
    gDPPipeSync(POLY_OPA_DISP++);
    gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, 255, 255, 255, pauseCtx->alpha);
    CLOSE_DISPS(gfxCtx);
}

// A line of small text starting at `left`, its middle at height `y`.
static void KaleidoScope_DrawSaveLine(PlayState* play, const char* text, s16 left, s16 y) {
    PauseContext* pauseCtx = &play->pauseCtx;
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    const SavePagePoint middle = { 0, 0 };

    OPEN_DISPS(gfxCtx);
    Matrix_Push();
    Matrix_Translate(left + SAVE_LIST_TEXT_WIDTH * SAVE_LIST_TEXT_SCALE * 0.5f, y + pauseCtx->offsetY, 0.0f,
                     MTXMODE_APPLY);
    Matrix_Scale(SAVE_LIST_TEXT_SCALE, SAVE_LIST_TEXT_SCALE, 1.0f, MTXMODE_APPLY);
    MATRIX_FINALIZE_AND_LOAD(POLY_OPA_DISP++, gfxCtx);
    POLY_OPA_DISP = KaleidoScope_DrawSaveQuadIA4(POLY_OPA_DISP, gfxCtx, PauseTitles_LeftWord(text, SAVE_LIST_TEXT_WIDTH),
                                                 middle, SAVE_LIST_TEXT_WIDTH, 16, 0, pauseCtx->alpha);
    Matrix_Pop();
    MATRIX_FINALIZE_AND_LOAD(POLY_OPA_DISP++, gfxCtx); // what comes next is drawn in the page's own space again
    CLOSE_DISPS(gfxCtx);
}

static SavePagePoint KaleidoScope_SaveRowAt(s32 row) {
    SavePagePoint at = { SAVE_LIST_CENTRE_X, SAVE_LIST_TOP_Y - row * SAVE_LIST_ROW_STEP };
    return at;
}

static void KaleidoScope_DrawSaveRow(PlayState* play, s32 row) {
    PauseContext* pauseCtx = &play->pauseCtx;
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    const SavePagePoint at = KaleidoScope_SaveRowAt(row);
    const SavePagePoint pictureAt = { SAVE_LIST_PICTURE_X, at.y };
    const void* picture = SaveList_Picture(row);

    if ((pauseCtx->cursorSpecialPos == 0) && (sPlace == SAVE_PAGE_ON_LIST) && (row == sListChosen)) {
        KaleidoScope_DrawSaveFrame(play, SavePagePictures_RowFrame(), at, SAVE_PAGE_ROW_FRAME_WIDTH,
                                   SAVE_PAGE_ROW_FRAME_HEIGHT);
    }
    if (picture != NULL) {
        OPEN_DISPS(gfxCtx);
        POLY_OPA_DISP = KaleidoScope_DrawSaveQuadRGBA32(POLY_OPA_DISP, gfxCtx, picture, pictureAt,
                                                        SAVE_LIST_PICTURE_WIDTH, SAVE_LIST_PICTURE_HEIGHT,
                                                        pauseCtx->offsetY, pauseCtx->alpha);
        CLOSE_DISPS(gfxCtx);
    }
    KaleidoScope_DrawSaveLine(play, SaveList_Place(row), SAVE_LIST_TEXT_LEFT, at.y + SAVE_LIST_PLACE_RISE);
    KaleidoScope_DrawSaveLine(play, SaveList_When(row), SAVE_LIST_TEXT_LEFT, at.y - SAVE_LIST_WHEN_DROP);
}

static void KaleidoScope_DrawSaveQuestion(PlayState* play) {
    PauseContext* pauseCtx = &play->pauseCtx;
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    s32 i;

    OPEN_DISPS(gfxCtx);
    POLY_OPA_DISP =
        KaleidoScope_DrawSaveQuadIA4(POLY_OPA_DISP, gfxCtx, PauseTitles_Word("Load this save?", SAVE_PAGE_MESSAGE_WIDTH),
                                     sQuestionAt, SAVE_PAGE_MESSAGE_WIDTH, 16, pauseCtx->offsetY, pauseCtx->alpha);
    CLOSE_DISPS(gfxCtx);
    for (i = 0; i < ARRAY_COUNT(sAnswers); i++) {
        if ((pauseCtx->cursorSpecialPos == 0) && (i == sAnswer)) {
            KaleidoScope_DrawSaveFrame(play, SavePagePictures_Frame(), sAnswers[i].at, SAVE_PAGE_FRAME_WIDTH,
                                       SAVE_PAGE_FRAME_HEIGHT);
        }
        OPEN_DISPS(gfxCtx);
        POLY_OPA_DISP = KaleidoScope_DrawSaveQuadIA4(POLY_OPA_DISP, gfxCtx,
                                                     PauseTitles_Word(sAnswers[i].word, SAVE_PAGE_WORD_WIDTH),
                                                     sAnswers[i].at, SAVE_PAGE_WORD_WIDTH, 16, pauseCtx->offsetY,
                                                     pauseCtx->alpha);
        CLOSE_DISPS(gfxCtx);
    }
}

// The right side while the list is open: the saves, the question about one of them, or that there are none.
static void KaleidoScope_DrawSaveList(PlayState* play) {
    PauseContext* pauseCtx = &play->pauseCtx;
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    s32 row;

    if (!sListOpen || (sActivity != SAVE_PAGE_IDLE)) {
        return;
    }
    if (sPlace == SAVE_PAGE_ON_QUESTION) {
        KaleidoScope_DrawSaveQuestion(play);
        return;
    }
    if (SaveList_Count() == 0) {
        OPEN_DISPS(gfxCtx);
        POLY_OPA_DISP =
            KaleidoScope_DrawSaveQuadIA4(POLY_OPA_DISP, gfxCtx, PauseTitles_Word(sNoSaves, SAVE_PAGE_MESSAGE_WIDTH),
                                         sMessageAt, SAVE_PAGE_MESSAGE_WIDTH, 16, pauseCtx->offsetY, pauseCtx->alpha);
        CLOSE_DISPS(gfxCtx);
        return;
    }
    OPEN_DISPS(gfxCtx);
    FrameInterpolation_RecordOpenChild("Save page list", 0);
    for (row = 0; row < SaveList_Count(); row++) {
        KaleidoScope_DrawSaveRow(play, row);
    }
    MATRIX_FINALIZE_AND_LOAD(POLY_OPA_DISP++, gfxCtx);
    FrameInterpolation_RecordCloseChild();
    CLOSE_DISPS(gfxCtx);
}

static const char* KaleidoScope_SaveMessage(void) {
    switch (sActivity) {
        case SAVE_PAGE_SAVING:
            return "Saving";
        case SAVE_PAGE_SAVED:
            return "Saved successfully";
        case SAVE_PAGE_NOT_SAVED:
            return (sWhyNotSaved != NULL) ? sWhyNotSaved : "Couldn't save";
        default:
            return NULL;
    }
}

// Each dot, clockwise from the top, is an eighth of a pulse behind the one before it.
static void KaleidoScope_DrawSaveSpinner(PlayState* play) {
    PauseContext* pauseCtx = &play->pauseCtx;
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    const SavePagePoint middle = { 0, 0 };
    s32 i;

    OPEN_DISPS(gfxCtx);
    FrameInterpolation_RecordOpenChild("Save page spinner", 0); // sizes change smoothly between the game's updates
    for (i = 0; i < SAVE_PAGE_SPINNER_DOTS; i++) {
        const s32 lag = i * SAVE_PAGE_SPINNER_PULSE / SAVE_PAGE_SPINNER_DOTS;
        const s32 time = (sSpinnerTime - lag + SAVE_PAGE_SPINNER_PULSE * SAVE_PAGE_SPINNER_DOTS) % SAVE_PAGE_SPINNER_PULSE;
        const f32 fade = (1.0f - Math_CosS((s16)(time * 0x10000 / SAVE_PAGE_SPINNER_PULSE))) * 0.5f; // 0, 1, 0
        const f32 size = SAVE_PAGE_DOT_LARGEST + (SAVE_PAGE_DOT_SMALLEST - SAVE_PAGE_DOT_LARGEST) * fade;
        const f32 opacity = 1.0f - (1.0f - SAVE_PAGE_DOT_FAINTEST) * fade;
        const s16 around = (s16)(i * 0x10000 / SAVE_PAGE_SPINNER_DOTS);

        Matrix_Push();
        Matrix_Translate(sSpinnerAt.x + Math_SinS(around) * SAVE_PAGE_SPINNER_RING,
                         sSpinnerAt.y + pauseCtx->offsetY + Math_CosS(around) * SAVE_PAGE_SPINNER_RING, 0.0f,
                         MTXMODE_APPLY);
        Matrix_Scale(size * SAVE_PAGE_SPINNER_DOT / SAVE_PAGE_DOT_SIZE, size * SAVE_PAGE_SPINNER_DOT / SAVE_PAGE_DOT_SIZE,
                     1.0f, MTXMODE_APPLY);
        MATRIX_FINALIZE_AND_LOAD(POLY_OPA_DISP++, gfxCtx);
        gDPPipeSync(POLY_OPA_DISP++);
        gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, 255, 255, 255, (u8)(pauseCtx->alpha * opacity));
        POLY_OPA_DISP = KaleidoScope_DrawSaveQuadIA8(POLY_OPA_DISP, gfxCtx, SavePagePictures_Dot(), middle,
                                                     SAVE_PAGE_DOT_SIZE, SAVE_PAGE_DOT_SIZE, 0, pauseCtx->alpha);
        Matrix_Pop();
    }
    MATRIX_FINALIZE_AND_LOAD(POLY_OPA_DISP++, gfxCtx);
    FrameInterpolation_RecordCloseChild();
    CLOSE_DISPS(gfxCtx);
}

static void KaleidoScope_DrawSaveActivity(PlayState* play) {
    PauseContext* pauseCtx = &play->pauseCtx;
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    const char* message = KaleidoScope_SaveMessage();

    if (message == NULL) {
        return;
    }

    OPEN_DISPS(gfxCtx);
    gDPPipeSync(POLY_OPA_DISP++);
    gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, 255, 255, 255, pauseCtx->alpha);
    POLY_OPA_DISP =
        KaleidoScope_DrawSaveQuadIA4(POLY_OPA_DISP, gfxCtx, PauseTitles_Word(message, SAVE_PAGE_MESSAGE_WIDTH),
                                     sMessageAt, SAVE_PAGE_MESSAGE_WIDTH, 16, pauseCtx->offsetY, pauseCtx->alpha);

    CLOSE_DISPS(gfxCtx);

    if (sActivity == SAVE_PAGE_SAVING) {
        KaleidoScope_DrawSaveSpinner(play);
    }
}

// The page's contents, drawn in the page's own space after its background.
void KaleidoScope_DrawSavePage(PlayState* play) {
    GraphicsContext* gfxCtx = play->state.gfxCtx;

    OPEN_DISPS(gfxCtx);
    Gfx_SetupDL42_Opa(gfxCtx);
    gDPSetCombineMode(POLY_OPA_DISP++, G_CC_MODULATEIA_PRIM, G_CC_MODULATEIA_PRIM);
    CLOSE_DISPS(gfxCtx);

    KaleidoScope_DrawSaveButtons(play);
    KaleidoScope_DrawSaveActivity(play);
    KaleidoScope_DrawSaveList(play);
}

// ---- The cursor and buttons -------------------------------------------------------------------------------------

static void KaleidoScope_StartSaving(void) {
    Audio_PlaySfx(NA_SE_SY_DECIDE);
    sListOpen = false;
    sWhyNotSaved = SaveSlots_WhyNot();
    sSaveWorked = SaveSlots_Save();
    sActivity = SAVE_PAGE_SAVING;
    sSpinnerTime = 0;
    sActivityTimer = SAVE_PAGE_SAVING_TIME;
}

static void KaleidoScope_UpdateSaveActivity(void) {
    sSpinnerTime++;
    sBreath += SAVE_PAGE_BREATH_STEP;
    if ((sActivity == SAVE_PAGE_IDLE) || (DECR(sActivityTimer) != 0)) {
        return;
    }
    if (sActivity == SAVE_PAGE_SAVING) {
        sActivity = sSaveWorked ? SAVE_PAGE_SAVED : SAVE_PAGE_NOT_SAVED;
        sActivityTimer = SAVE_PAGE_RESULT_TIME;
        Audio_PlaySfx(sSaveWorked ? NA_SE_SY_PIECE_OF_HEART : NA_SE_SY_OCARINA_ERROR);
    } else {
        sActivity = SAVE_PAGE_IDLE;
    }
}

// The D-pad steers like the stick while the stick is left alone, here and when turning the page from an arrow.
#define SAVE_PAGE_DPAD_PUSH 60

static void KaleidoScope_SaveDpadAsStick(PauseContext* pauseCtx, Input* input) {
    if ((pauseCtx->stickAdjX != 0) || (pauseCtx->stickAdjY != 0)) {
        return;
    }
    if (CHECK_BTN_ALL(input->cur.button, BTN_DLEFT)) {
        pauseCtx->stickAdjX = -SAVE_PAGE_DPAD_PUSH;
    } else if (CHECK_BTN_ALL(input->cur.button, BTN_DRIGHT)) {
        pauseCtx->stickAdjX = SAVE_PAGE_DPAD_PUSH;
    } else if (CHECK_BTN_ALL(input->cur.button, BTN_DUP)) {
        pauseCtx->stickAdjY = SAVE_PAGE_DPAD_PUSH;
    } else if (CHECK_BTN_ALL(input->cur.button, BTN_DDOWN)) {
        pauseCtx->stickAdjY = -SAVE_PAGE_DPAD_PUSH;
    }
}

static void KaleidoScope_OpenSaveList(void) {
    sListOpen = true;
    sListChosen = 0;
    if (SaveList_Refresh() == 0) {
        Audio_PlaySfx(NA_SE_SY_ERROR);
        return;
    }
    Audio_PlaySfx(NA_SE_SY_DECIDE);
    sPlace = SAVE_PAGE_ON_LIST;
}

static s32 KaleidoScope_SaveListUsable(void) {
    return sListOpen && (SaveList_Count() > 0);
}

// Where the cursor lands coming in from a side arrow.
static SavePagePlace KaleidoScope_SavePlaceFromArrow(s16 arrow) {
    return ((arrow == PAUSE_CURSOR_PAGE_RIGHT) && KaleidoScope_SaveListUsable()) ? SAVE_PAGE_ON_LIST
                                                                                 : SAVE_PAGE_ON_BUTTONS;
}

static void KaleidoScope_UpdateSaveButtons(PauseContext* pauseCtx, Input* input) {
    if (pauseCtx->stickAdjX < -30) {
        pauseCtx->cursorSpecialPos = PAUSE_CURSOR_PAGE_LEFT;
    } else if (pauseCtx->stickAdjX > 30) {
        if (KaleidoScope_SaveListUsable()) {
            sPlace = SAVE_PAGE_ON_LIST;
        } else {
            pauseCtx->cursorSpecialPos = PAUSE_CURSOR_PAGE_RIGHT;
        }
    } else if ((pauseCtx->stickAdjY > 30) && (sChosen > 0)) {
        sChosen--;
    } else if ((pauseCtx->stickAdjY < -30) && (sChosen < SAVE_PAGE_BUTTON_MAX - 1)) {
        sChosen++;
    } else if (CHECK_BTN_ALL(input->press.button, BTN_A) && (sActivity != SAVE_PAGE_SAVING)) {
        if (sChosen == SAVE_PAGE_BUTTON_SAVE) {
            KaleidoScope_StartSaving();
        } else {
            KaleidoScope_OpenSaveList();
        }
    }
}

static void KaleidoScope_UpdateSaveListCursor(PauseContext* pauseCtx, Input* input) {
    if (pauseCtx->stickAdjX < -30) {
        sPlace = SAVE_PAGE_ON_BUTTONS;
        sChosen = SAVE_PAGE_BUTTON_LOAD;
    } else if (pauseCtx->stickAdjX > 30) {
        pauseCtx->cursorSpecialPos = PAUSE_CURSOR_PAGE_RIGHT;
    } else if ((pauseCtx->stickAdjY > 30) && (sListChosen > 0)) {
        sListChosen--;
    } else if ((pauseCtx->stickAdjY < -30) && (sListChosen < SaveList_Count() - 1)) {
        sListChosen++;
    } else if (CHECK_BTN_ALL(input->press.button, BTN_A)) {
        Audio_PlaySfx(NA_SE_SY_DECIDE);
        sPlace = SAVE_PAGE_ON_QUESTION;
        sAnswer = SAVE_PAGE_ANSWER_NO;
    }
}

static void KaleidoScope_UpdateSaveQuestion(PlayState* play, PauseContext* pauseCtx, Input* input) {
    if ((pauseCtx->stickAdjX < -30) && (sAnswer > SAVE_PAGE_ANSWER_YES)) {
        sAnswer--;
    } else if ((pauseCtx->stickAdjX > 30) && (sAnswer < SAVE_PAGE_ANSWER_NO)) {
        sAnswer++;
    } else if (CHECK_BTN_ALL(input->press.button, BTN_A)) {
        if (sAnswer == SAVE_PAGE_ANSWER_YES) {
            SaveSlots_Load(sListChosen);
            sPlace = SAVE_PAGE_ON_BUTTONS;
            sListOpen = false;
            KaleidoScope_Close(play);
        } else {
            Audio_PlaySfx(NA_SE_SY_MESSAGE_PASS);
            sPlace = SAVE_PAGE_ON_LIST;
        }
    }
}

// The cursor moves between the side arrows, the buttons and the list: across with the stick, up and down within
// them. On the page the game's cursor hides (KaleidoScope_DrawCursor) and the chosen thing has a white box instead.
void KaleidoScope_UpdateSaveCursor(PlayState* play) {
    PauseContext* pauseCtx = &play->pauseCtx;
    Input* input = &play->state.input[0];
    const s16 oldSpecialPos = pauseCtx->cursorSpecialPos;
    const SavePageButton oldChosen = sChosen;
    const SavePagePlace oldPlace = sPlace;
    const s32 oldListChosen = sListChosen, oldAnswer = sAnswer;

    KaleidoScope_UpdateSaveActivity();
    if ((pauseCtx->state != PAUSE_STATE_MAIN) || (pauseCtx->mainState != PAUSE_MAIN_STATE_IDLE)) {
        return;
    }
    KaleidoScope_SaveDpadAsStick(pauseCtx, input);

    if (pauseCtx->cursorSpecialPos == PAUSE_CURSOR_PAGE_LEFT) {
        if (pauseCtx->stickAdjX > 30) {
            pauseCtx->cursorSpecialPos = 0; // onto the page
            sPlace = KaleidoScope_SavePlaceFromArrow(PAUSE_CURSOR_PAGE_LEFT);
        }
    } else if (pauseCtx->cursorSpecialPos == PAUSE_CURSOR_PAGE_RIGHT) {
        if (pauseCtx->stickAdjX < -30) {
            pauseCtx->cursorSpecialPos = 0;
            sPlace = KaleidoScope_SavePlaceFromArrow(PAUSE_CURSOR_PAGE_RIGHT);
        }
    } else if (sPlace == SAVE_PAGE_ON_QUESTION) {
        KaleidoScope_UpdateSaveQuestion(play, pauseCtx, input);
    } else if (sPlace == SAVE_PAGE_ON_LIST) {
        KaleidoScope_UpdateSaveListCursor(pauseCtx, input);
    } else {
        KaleidoScope_UpdateSaveButtons(pauseCtx, input);
    }

    if ((pauseCtx->cursorSpecialPos != oldSpecialPos) || (sChosen != oldChosen) || (sPlace != oldPlace) ||
        (sListChosen != oldListChosen) || (sAnswer != oldAnswer)) {
        pauseCtx->pageSwitchInputTimer = 0; // a second push turns the page
        if (!CHECK_BTN_ALL(input->press.button, BTN_A)) { // A plays its own sounds
            Audio_PlaySfx(NA_SE_SY_CURSOR);
        }
    }
}
