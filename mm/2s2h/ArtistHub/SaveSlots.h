#ifndef ARTIST_HUB_SAVE_SLOTS_H
#define ARTIST_HUB_SAVE_SLOTS_H

// Saves like modern games make them: each playthrough (save file) keeps its newest kKeptSaves saves, each with a
// picture of the game, the date and time it was made, and where Link was. Saving also updates the game's own save,
// and opening the file later starts at that save. Loading puts Link back there without leaving the game. Older saves
// go to a Trash folder beside them, which the player empties. The game's autosave is on the list too, one at a time:
// each takes the place of the last.
//
// On disk, in the game's saves folder: "Artist Hub Saves/File N/<date and time>/" holds save.bin (the game's state),
// info.json (what the save list shows) and picture.png.

#ifdef __cplusplus
#include <filesystem>
#include <string>
#include <vector>

namespace SaveSlots {

struct Slot {
    std::filesystem::path folder;
    std::string location; // the scene's name, such as "Clock Town (South)"
    std::string savedAt;  // the date and time it was made, as the player reads it
    int day = 0;          // the game's day (1 to 3) and time of day, in minutes since midnight
    int minutes = 0;
    bool autosave = false;
    std::filesystem::path picture; // empty when there's none
};

/// This playthrough's saves, newest first.
std::vector<Slot> List();
/// Why a save can't be made now ("Can't save while talking"), or nullptr when it can.
const char* WhyNot();
/// True when a save can be made now (not in cutscenes, nor where the game itself won't save).
bool CanSave();
/// Makes a save now, and updates the game's own save. False when it couldn't.
bool Save();
/// The game's autosave (AutoSave.cpp, which has checked that the game can save): the same, without a sign to the player.
void Autosave();
/// Puts Link back where this save was made, with everything as it was then. Happens once the pause screen is closed.
void Load(const Slot& slot);
/// The folder the older saves go to.
std::filesystem::path TrashFolder();

} // namespace SaveSlots

extern "C" {
#endif

/// Why a save can't be made now, or NULL (SaveSlots::WhyNot).
const char* SaveSlots_WhyNot(void);
/// Saves now (true when it worked); loads the save at `index` (0 is the newest).
int SaveSlots_Save(void);
void SaveSlots_Load(int index);

#ifdef __cplusplus
}
#endif

#endif
