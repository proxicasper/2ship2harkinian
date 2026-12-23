#include "TatlSign.h"

#include "HudButtons.h"

namespace {

// ---- What's easy to change ------------------------------------------------------------------------------------

constexpr const char* kBefore = "Use";
constexpr const char* kAfter = "to lock on first";
constexpr uint32_t kLockOn = BTN_Z;
constexpr double kShown = 3.0;  // seconds, fades included
constexpr double kFade = 0.25; // seconds to come, and to go

// Sizes and places in the game's own units: the picture is 240 high.
constexpr float kMiddle = 24.0f;  // the sign's middle, from the top
constexpr float kHeight = 20.0f;  // the dark band behind it
constexpr float kPadding = 10.0f; // from the band's ends to the words
constexpr float kLetters = 11.0f; // the words' height
constexpr float kButton = 13.0f;  // the button's height
constexpr float kGap = 4.0f;      // on both sides of the button
constexpr float kBandOpacity = 0.5f;

// ---------------------------------------------------------------------------------------------------------------

GameSign::Timer sTimer(kShown, kFade);

} // namespace

extern "C" void TatlSign_Show(void) {
    sTimer.Start();
}

void TatlSign::Window::Draw() {
    const float opacity = sTimer.Opacity();
    if (opacity <= 0.0f || !GameSign::CanShow()) {
        return;
    }
    const GameSign::Screen screen = GameSign::GameScreen();
    ImVec2 button; // pixels
    const ImTextureID picture = HudButtons::ButtonPicture(kLockOn, (int)(kButton * screen.unit), button);
    if (picture == 0) {
        return; // nothing locks on: no button to name
    }

    const float before = GameSign::WordsWidth(kLetters, kBefore), after = GameSign::WordsWidth(kLetters, kAfter);
    const float buttonWidth = button.x / screen.unit;
    const float width = before + kGap + buttonWidth + kGap + after;
    const float left = (screen.width - width) * 0.5f, buttonLeft = left + before + kGap;

    ImDrawList* list = ImGui::GetForegroundDrawList(ImGui::GetMainViewport());
    list->AddRectFilled(screen.At(left - kPadding, kMiddle - kHeight * 0.5f),
                        screen.At(left + width + kPadding, kMiddle + kHeight * 0.5f),
                        GameSign::Grey(0.0f, opacity * kBandOpacity), kHeight * 0.5f * screen.unit);
    GameSign::DrawWords(list, screen, screen.At(left, kMiddle), kLetters, kBefore, opacity);
    const ImVec2 corner = screen.At(buttonLeft, kMiddle - button.y / screen.unit * 0.5f);
    list->AddImage(picture, corner, ImVec2(corner.x + button.x, corner.y + button.y), ImVec2(0, 0), ImVec2(1, 1),
                   GameSign::Grey(1.0f, opacity));
    GameSign::DrawWords(list, screen, screen.At(buttonLeft + buttonWidth + kGap, kMiddle), kLetters, kAfter, opacity);
}
