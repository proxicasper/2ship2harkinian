#include "QuickItems.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include <libultraship/bridge/consolevariablebridge.h>

extern "C" {
#include "macros.h"
#include "variables.h"
#include "functions.h"
extern u8 gPlayerFormSlotRestrictions[PLAYER_FORM_MAX][ITEM_NUM_SLOTS];
extern u8 gMaskPlayerFormSlotRestrictions[PLAYER_FORM_MAX][MASK_NUM_SLOTS];
}

namespace {

struct Entry {
    u8 item; // as equipped
    u8 slot; // inventory slot, as stored beside an equipped item
    u8 icon;
    u8 name;
    s16 ammo;
};

constexpr int kItemsPage = 0, kMasksPage = 1;
constexpr int kFirstRepeat = 8, kNextRepeat = 3; // game frames

bool sOpen = false;
bool sClosing = false; // closed this frame: the press that did it mustn't also swing the sword
int sButton = EQUIP_SLOT_C_LEFT;
int sPage = kItemsPage;
int sSelected = 0;
int sRepeat = 0, sLastMove = 0;
u16 sHeldButton = 0;
std::vector<Entry> sEntries;
QuickItemsView sView;

bool Enabled() {
    // D-pad items use the same buttons.
    return CVarGetInteger("gArtistHub.Hud.QuickItems", 0) && !CVarGetInteger("gEnhancements.Dpad.DpadEquips", 0);
}

s16 AmmoOf(u8 item) {
    switch (item) {
        case ITEM_BOW:
        case ITEM_BOMB:
        case ITEM_BOMBCHU:
        case ITEM_DEKU_STICK:
        case ITEM_DEKU_NUT:
        case ITEM_MAGIC_BEANS:
        case ITEM_POWDER_KEG:
            return AMMO(item);
        case ITEM_ARROW_FIRE:
        case ITEM_ARROW_ICE:
        case ITEM_ARROW_LIGHT:
            return AMMO(ITEM_BOW);
        default:
            return -1;
    }
}

// Everything Link has on a page that this form can use, in the pause screen's order.
std::vector<Entry> Entries(int page) {
    std::vector<Entry> entries;
    const auto& items = gSaveContext.save.saveInfo.inventory.items;
    const int form = GET_PLAYER_FORM;
    for (int i = 0; i < ITEM_NUM_SLOTS; i++) {
        const int slot = page == kMasksPage ? i + ITEM_NUM_SLOTS : i;
        const u8 item = items[slot];
        if (item == ITEM_NONE ||
            !(page == kMasksPage ? gMaskPlayerFormSlotRestrictions[form][i] : gPlayerFormSlotRestrictions[form][i])) {
            continue;
        }
        Entry entry = { item, (u8)slot, item, item, AmmoOf(item) };
        if (item >= ITEM_ARROW_FIRE && item <= ITEM_ARROW_LIGHT) {
            // Magic arrows are equipped as the bow loaded with them.
            if (items[SLOT_BOW] != ITEM_BOW) {
                continue;
            }
            entry.item = entry.icon = ITEM_BOW_FIRE + (item - ITEM_ARROW_FIRE);
            entry.slot = SLOT_BOW;
        }
        entries.push_back(entry);
    }
    return entries;
}

// The item that puts Link in his current form, or that he's wearing, can't leave its button.
bool ButtonIsLocked(PlayState* play, int button) {
    static const u8 sFormItems[PLAYER_FORM_MAX] = { ITEM_MASK_FIERCE_DEITY, ITEM_MASK_GORON, ITEM_MASK_ZORA,
                                                    ITEM_MASK_DEKU, ITEM_NONE };
    const u8 item = BUTTON_ITEM_EQUIP(0, button);
    if (item == ITEM_NONE) {
        return false;
    }
    return item == sFormItems[GET_PLAYER_FORM] || item == Player_GetCurMaskItemId(play);
}

void LoadPage(int page) {
    sPage = page;
    sEntries = Entries(page);
    sSelected = 0;
    for (size_t i = 0; i < sEntries.size(); i++) {
        if (sEntries[i].item == BUTTON_ITEM_EQUIP(0, sButton) && sEntries[i].slot == C_SLOT_EQUIP(0, sButton)) {
            sSelected = (int)i;
        }
    }
    sView.slide = 0.0f;
}

// Puts the chosen item on the button. If it's on another button, the two trade places.
void Equip(PlayState* play, const Entry& entry) {
    if (BUTTON_ITEM_EQUIP(0, sButton) == entry.item && C_SLOT_EQUIP(0, sButton) == entry.slot) {
        return;
    }
    for (int other = EQUIP_SLOT_C_LEFT; other <= EQUIP_SLOT_C_RIGHT; other++) {
        if (other != sButton && BUTTON_ITEM_EQUIP(0, other) != ITEM_NONE && C_SLOT_EQUIP(0, other) == entry.slot) {
            BUTTON_ITEM_EQUIP(0, other) = BUTTON_ITEM_EQUIP(0, sButton);
            C_SLOT_EQUIP(0, other) = C_SLOT_EQUIP(0, sButton);
            if (BUTTON_ITEM_EQUIP(0, other) != ITEM_NONE) {
                Interface_LoadItemIcon(play, other);
            }
        }
    }
    BUTTON_ITEM_EQUIP(0, sButton) = entry.item;
    C_SLOT_EQUIP(0, sButton) = entry.slot;
    Interface_LoadItemIcon(play, sButton);
}

// The same moments the pause screen can be opened in.
bool MayOpen(PlayState* play) {
    const Player* player = GET_PLAYER(play);
    return gSaveContext.gameMode == GAMEMODE_NORMAL && !IS_PAUSED(&play->pauseCtx) &&
           play->gameOverCtx.state == GAMEOVER_INACTIVE && play->transitionTrigger == TRANS_TRIGGER_OFF &&
           play->transitionMode == TRANS_MODE_OFF && gSaveContext.save.cutsceneIndex < 0xFFF0 &&
           gSaveContext.nextCutsceneIndex < 0xFFF0 && play->msgCtx.msgMode == MSGMODE_NONE && !Play_InCsMode(play) &&
           play->bButtonAmmoPlusOne < 2 && gSaveContext.magicState != MAGIC_STATE_STEP_CAPACITY &&
           gSaveContext.magicState != MAGIC_STATE_FILL && !CHECK_EVENTINF(EVENTINF_17) &&
           !(player->stateFlags1 & PLAYER_STATE1_20) && !play->actorCtx.isOverrideInputOn &&
           !(play->actorCtx.flags & (ACTORCTX_FLAG_TELESCOPE_ON | ACTORCTX_FLAG_PICTO_BOX_ON)) &&
           gSaveContext.minigameStatus != MINIGAME_STATUS_ACTIVE;
}

// -1, 0 or 1: one step when pushed, then repeating while held.
int Step(int direction) {
    if (direction != sLastMove) {
        sLastMove = direction;
        sRepeat = kFirstRepeat;
        return direction;
    }
    if (direction == 0 || --sRepeat > 0) {
        return 0;
    }
    sRepeat = kNextRepeat;
    return direction;
}

void Move(int by) {
    const int count = (int)sEntries.size(), to = (sSelected + by + count) % count;
    if (to == sSelected) {
        return;
    }
    const bool wrapped = to != sSelected + by;
    sSelected = to;
    sView.slide = wrapped || CVarGetInteger("gSettings.Menu.ReduceMotion", 0) ? 0.0f : (f32)by;
    Audio_PlaySfx(NA_SE_SY_CURSOR);
}

void Close(PlayState* play, bool equip) {
    sOpen = false;
    sClosing = true;
    if (equip && sSelected < (int)sEntries.size()) {
        Equip(play, sEntries[sSelected]);
        Audio_PlaySfx(NA_SE_SY_DECIDE);
    } else {
        Audio_PlaySfx(NA_SE_SY_CANCEL);
    }
}

void FillView() {
    sView.button = sButton;
    sView.count = (s32)std::min<size_t>(sEntries.size(), ARRAY_COUNT(sView.icons));
    sView.selected = sSelected;
    sView.otherPage = !Entries(1 - sPage).empty();
    for (int i = 0; i < sView.count; i++) {
        sView.icons[i] = sEntries[i].icon;
        sView.names[i] = sEntries[i].name;
        sView.ammo[i] = sEntries[i].ammo;
    }
}

} // namespace

extern "C" void QuickItems_Update(PlayState* play) {
    const Input* input = CONTROLLER1(&play->state);
    const bool stayOpen = CVarGetInteger("gArtistHub.Hud.QuickItemsStayOpen", 0) != 0;
    sClosing = false;

    if (!sOpen) {
        if (!Enabled() || !MayOpen(play)) {
            return;
        }
        constexpr struct {
            u16 dpad;
            int button;
        } kOpeners[] = { { BTN_DLEFT, EQUIP_SLOT_C_LEFT }, { BTN_DDOWN, EQUIP_SLOT_C_DOWN }, { BTN_DRIGHT, EQUIP_SLOT_C_RIGHT } };
        for (const auto& opener : kOpeners) {
            if (!CHECK_BTN_ALL(input->press.button, opener.dpad)) {
                continue;
            }
            sButton = opener.button;
            sHeldButton = opener.dpad;
            const bool onMask = C_SLOT_EQUIP(0, sButton) >= ITEM_NUM_SLOTS && C_SLOT_EQUIP(0, sButton) != SLOT_NONE &&
                                BUTTON_ITEM_EQUIP(0, sButton) != ITEM_NONE;
            LoadPage(onMask ? kMasksPage : kItemsPage);
            if (sEntries.empty()) {
                LoadPage(1 - sPage);
            }
            if (sEntries.empty() || ButtonIsLocked(play, sButton)) {
                Audio_PlaySfx(NA_SE_SY_ERROR);
                return;
            }
            sOpen = true;
            sLastMove = 0;
            Audio_PlaySfx(NA_SE_SY_CURSOR);
            FillView();
            return;
        }
        return;
    }

    // A scene change or the like got in first.
    if (!Enabled() || !MayOpen(play)) {
        sOpen = false;
        return;
    }
    if (CHECK_BTN_ALL(input->press.button, BTN_B)) {
        Close(play, false);
        return;
    }
    const bool chosen = stayOpen ? CHECK_BTN_ANY(input->press.button, BTN_A | sHeldButton) != 0
                                 : !CHECK_BTN_ALL(input->cur.button, sHeldButton);
    if (chosen) {
        Close(play, true);
        return;
    }

    sView.slide *= 0.45f;
    if (std::fabs(sView.slide) < 0.03f) {
        sView.slide = 0.0f;
    }
    // Either stick: the item buttons are the right one unless they've been moved.
    const u16 held = input->cur.button;
    const int x = input->rel.stick_x, y = input->rel.stick_y;
    const int across = (x > 30 || (held & BTN_CRIGHT)) ? 1 : (x < -30 || (held & BTN_CLEFT)) ? -1 : 0;
    const int along = (y > 30 || (held & BTN_CUP)) ? 1 : (y < -30 || (held & BTN_CDOWN)) ? -1 : 0;
    // 2 stands for up or down, which turn to the other page once per push.
    const int step = Step(across != 0 ? across : along != 0 ? 2 : 0);
    if (step == 2) {
        sRepeat = 1 << 20;
        if (sView.otherPage) {
            LoadPage(1 - sPage);
            Audio_PlaySfx(NA_SE_SY_CURSOR);
        }
    } else if (step != 0) {
        Move(step);
    }
    FillView();
}

extern "C" s32 QuickItems_IsOpen(void) {
    return sOpen || sClosing;
}

extern "C" const QuickItemsView* QuickItems_View(void) {
    return sOpen ? &sView : nullptr;
}
