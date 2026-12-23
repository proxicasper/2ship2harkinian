#include "AutosaveSign.h"

#include <cmath>
#include <numbers>
#include "SaveSpinner.h"

namespace {

// ---- What's easy to change ------------------------------------------------------------------------------------

constexpr const char* kWords = "Autosave";
constexpr double kShown = 3.0; // seconds, fades included
constexpr double kFade = 0.35; // seconds to come, and to go

// Sizes and places in the game's own units: the picture is 240 high.
constexpr float kLeft = 12.0f;    // from the picture's left edge to the spinner
constexpr float kMiddle = 229.0f; // the sign's middle, from the top: under the rupees
constexpr float kRing = 4.2f;     // the spinner's radius
constexpr float kGap = 4.0f;      // between the spinner and the words
constexpr float kLetters = 9.0f;  // the words' height

// ---------------------------------------------------------------------------------------------------------------

GameSign::Timer sTimer(kShown, kFade);

// Each dot, clockwise from the top, is a little behind the one before it.
void DrawSpinner(ImDrawList* list, ImVec2 middle, float unit, double time, float opacity) {
    constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
    const float ring = kRing * unit, dot = ring * SAVE_SPINNER_DOT * 0.5f;
    for (int i = 0; i < SAVE_SPINNER_DOTS; i++) {
        const float share = (float)i / SAVE_SPINNER_DOTS;
        const float fade = (1.0f - std::cos(((float)(time / SAVE_SPINNER_PULSE) - share) * kTurn)) * 0.5f;
        const float dotOpacity = opacity * (1.0f - (1.0f - SAVE_SPINNER_FAINTEST) * fade);
        const ImVec2 at(middle.x + std::sin(share * kTurn) * ring, middle.y - std::cos(share * kTurn) * ring);
        list->AddCircleFilled(at, dot + GameSign::kEdge * unit,
                              GameSign::Grey(0.0f, dotOpacity * GameSign::kEdgeOpacity));
        list->AddCircleFilled(at, dot, GameSign::Grey(1.0f, dotOpacity));
    }
}

} // namespace

void AutosaveSign::Show() {
    sTimer.Start();
}

void AutosaveSign::Window::Draw() {
    const float opacity = sTimer.Opacity();
    if (opacity <= 0.0f || !GameSign::CanShow()) {
        return;
    }
    const GameSign::Screen screen = GameSign::GameScreen();
    ImDrawList* list = ImGui::GetForegroundDrawList(ImGui::GetMainViewport());
    DrawSpinner(list, screen.At(kLeft + kRing, kMiddle), screen.unit, sTimer.Time(), opacity);
    GameSign::DrawWords(list, screen, screen.At(kLeft + 2.0f * kRing + kGap, kMiddle), kLetters, kWords, opacity);
}
