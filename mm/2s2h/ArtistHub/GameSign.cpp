#include "GameSign.h"

#include <algorithm>
#include <chrono>
#include <fast/PostFx.h>
#include <libultraship/libultraship.h>
#include "2s2h/BenPort.h"
#include "PhotoMode.h"

namespace {

constexpr float kPictureHeight = 240.0f;

double Now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

ImFont* Lettering() {
    return OTRGlobals::Instance->fontGame;
}

} // namespace

GameSign::Timer::Timer(double shown, double fade) : mShown(shown), mFade(fade), mStartedAt(-shown) {
}

void GameSign::Timer::Start() {
    mStartedAt = Now();
}

double GameSign::Timer::Time() const {
    return Now() - mStartedAt;
}

float GameSign::Timer::Opacity() const {
    const double time = Time();
    return (float)std::clamp(std::min(time, mShown - time) / mFade, 0.0, 1.0);
}

GameSign::Screen GameSign::GameScreen() {
    const Fast::PostFxSettings& fx = Fast::GetPostFxSettings();
    const float unit = (fx.gameImageMax[1] - fx.gameImageMin[1]) / kPictureHeight;
    const float width = unit > 0.0f ? (fx.gameImageMax[0] - fx.gameImageMin[0]) / unit : 0.0f;
    return { ImVec2(fx.gameImageMin[0], fx.gameImageMin[1]), width, unit };
}

bool GameSign::CanShow() {
    return Lettering() != nullptr && !PhotoMode_IsOpen() &&
           !Ship::Context::GetRawInstance()->GetWindow()->GetGui()->GetMenuOrMenubarVisible();
}

ImU32 GameSign::Grey(float brightness, float opacity) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(brightness, brightness, brightness, opacity));
}

void GameSign::DrawWords(ImDrawList* list, const Screen& screen, ImVec2 leftMiddle, float height, const char* words,
                         float opacity) {
    const float size = height * screen.unit, edge = kEdge * screen.unit;
    const ImVec2 at(leftMiddle.x, leftMiddle.y - size * 0.5f);
    for (const ImVec2 way : { ImVec2(-1, 0), ImVec2(1, 0), ImVec2(0, -1), ImVec2(0, 1) }) {
        list->AddText(Lettering(), size, ImVec2(at.x + way.x * edge, at.y + way.y * edge),
                      Grey(0.0f, opacity * kEdgeOpacity), words);
    }
    list->AddText(Lettering(), size, at, Grey(1.0f, opacity), words);
}

float GameSign::WordsWidth(float height, const char* words) {
    return Lettering()->CalcTextSizeA(height, FLT_MAX, 0.0f, words).x;
}
