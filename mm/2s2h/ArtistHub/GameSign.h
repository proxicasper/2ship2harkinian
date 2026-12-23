#ifndef ARTIST_HUB_GAME_SIGN_H
#define ARTIST_HUB_GAME_SIGN_H

#include <atomic>
#include <imgui.h>
#include <ship/window/gui/GuiWindow.h>

// What the small signs over the game share ("Autosave" in AutosaveSign.cpp, "Use LT to lock on first" in
// TatlSign.cpp): coming and going, their lettering, and sizes that follow the picture. Signs aren't in photos, videos or
// the pictures of saves. A new sign is a Timer, a Window that draws it, and a line in BenGui.cpp.

namespace GameSign {

/// When a sign shows, and how far it has faded in or out.
class Timer {
  public:
    /// `shown` seconds in all, of which `fade` to come and `fade` to go.
    Timer(double shown, double fade);
    void Start();
    /// Seconds since Start().
    double Time() const;
    /// 0 while the sign is away, 1 while it's fully there.
    float Opacity() const;

  private:
    double mShown, mFade;
    std::atomic<double> mStartedAt;
};

/// The game's picture on the screen, measured in the game's own units: it's 240 high.
struct Screen {
    ImVec2 topLeft;
    float width; // in units
    float unit;  // pixels in one unit

    ImVec2 At(float x, float y) const {
        return ImVec2(topLeft.x + x * unit, topLeft.y + y * unit);
    }
};
Screen GameScreen();

/// False while a menu or Photo Mode is open, or the lettering isn't there yet.
bool CanShow();

ImU32 Grey(float brightness, float opacity);

/// Words in the game's lettering with a dark edge, readable on bright ground. `height` in units, `leftMiddle` in pixels.
void DrawWords(ImDrawList* list, const Screen& screen, ImVec2 leftMiddle, float height, const char* words,
               float opacity);
/// How wide those words are, in units.
float WordsWidth(float height, const char* words);

/// The dark edge around words and dots: units, and how dark.
constexpr float kEdge = 0.4f;
constexpr float kEdgeOpacity = 0.55f;

/// Always there, but only draws while its sign shows.
class Window : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;

    void InitElement() override {
    }
    void DrawElement() override {
    }
    void UpdateElement() override {
    }
};

} // namespace GameSign

#endif
