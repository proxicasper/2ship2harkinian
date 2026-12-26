#include "ControllerView.h"
#include "ModernControls.h"
#include "ControllerDrawings.h"
#include "HudButtons.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <imgui.h>
#include <imgui_internal.h>
#include <libultraship/libultraship.h>
#include <fast/Fast3dGui.h>
#include "2s2h/BenPort.h"
#include "2s2h/BenGui/BenGui.hpp"
#include "2s2h/BenGui/UIWidgets.hpp"

namespace {

using ControllerDrawings::Drawing;
using UIWidgets::Colors;

constexpr const char* kPicture = "gArtistHub.ControllerPicture"; // a drawing's id, "None", or nothing for Automatic
constexpr const char* kShowN64 = "gArtistHub.ShowN64Controller";
constexpr const char* kSymbols = "gArtistHub.Hud.Symbols";
constexpr int kKeyboardSymbols = 4, kCustomSymbols = 5;

constexpr ImU32 kLine = IM_COL32(75, 108, 187, 255);    // reads on the dark menu and on the white controller
constexpr ImU32 kLineLit = IM_COL32(236, 72, 153, 255); // the button being pressed or pointed at

// ---------------------------------------------------------------------------------------------
// Drawing the controllers.

struct Outline {
    std::vector<std::vector<std::vector<ImVec2>>> paths; // of loops of points
    ImVec2 min{ 1e9f, 1e9f }, max{ -1e9f, -1e9f };
};

const Drawing* Find(const std::string& id) {
    for (const Drawing& drawing : ControllerDrawings::kAll) {
        if (id == drawing.id) {
            return &drawing;
        }
    }
    return nullptr;
}

// The lines and curves as points close enough together to look round at any size, in the places' units.
const Outline& OutlineOf(const Drawing& drawing) {
    static std::map<const Drawing*, Outline> sOutlines;
    auto [it, fresh] = sOutlines.try_emplace(&drawing);
    Outline& out = it->second;
    if (!fresh) {
        return out;
    }
    for (const char* s : drawing.paths) {
        auto& loops = out.paths.emplace_back();
        ImVec2 at(0.0f, 0.0f);
        auto point = [&] {
            char* end = nullptr;
            const float x = std::strtol(s, &end, 10) / 20.0f;
            s = end;
            const float y = std::strtol(s, &end, 10) / 20.0f;
            s = end;
            return ImVec2(x, y);
        };
        while (*s != 0) {
            const char command = *s++;
            if (command == 'M') {
                at = point();
                loops.push_back({ at });
            } else if (command == 'L') {
                at = point();
                loops.back().push_back(at);
            } else if (command == 'C') {
                const ImVec2 from = at, a = point(), b = point();
                at = point();
                for (int i = 1; i <= 16; i++) {
                    const float t = i / 16.0f, u = 1.0f - t;
                    const float k0 = u * u * u, k1 = 3.0f * u * u * t, k2 = 3.0f * u * t * t, k3 = t * t * t;
                    loops.back().push_back(ImVec2(k0 * from.x + k1 * a.x + k2 * b.x + k3 * at.x,
                                                  k0 * from.y + k1 * a.y + k2 * b.y + k3 * at.y));
                }
            }
        }
        for (const auto& loop : loops) {
            for (const ImVec2& p : loop) {
                out.min = ImMin(out.min, p);
                out.max = ImMax(out.max, p);
            }
        }
    }
    return out;
}

// White on nothing, with smooth edges: eight lines of samples per pixel, each measured exactly across.
std::vector<uint8_t> Draw(const Outline& shape, int w, int h) {
    constexpr int kLines = 8;
    const float sx = w / (shape.max.x - shape.min.x), sy = h / (shape.max.y - shape.min.y);
    std::vector<std::vector<ImVec2>> spans((size_t)h * kLines); // from and to
    for (const auto& path : shape.paths) {
        std::vector<std::vector<std::pair<float, int>>> crossings(spans.size());
        for (const auto& loop : path) {
            for (size_t i = 0; i < loop.size(); i++) {
                ImVec2 a = loop[i], b = loop[(i + 1) % loop.size()];
                a = ImVec2((a.x - shape.min.x) * sx, (a.y - shape.min.y) * sy * kLines - 0.5f);
                b = ImVec2((b.x - shape.min.x) * sx, (b.y - shape.min.y) * sy * kLines - 0.5f);
                const int turn = a.y > b.y ? -1 : 1;
                if (turn < 0) {
                    std::swap(a, b);
                }
                const int end = std::min((int)std::ceil(b.y), h * kLines);
                for (int y = std::max((int)std::ceil(a.y), 0); y < end; y++) {
                    crossings[y].push_back({ a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y), turn });
                }
            }
        }
        for (size_t y = 0; y < crossings.size(); y++) {
            std::sort(crossings[y].begin(), crossings[y].end());
            int inside = 0;
            for (size_t i = 0; i + 1 < crossings[y].size(); i++) {
                inside += crossings[y][i].second;
                if (inside != 0) {
                    spans[y].push_back(ImVec2(crossings[y][i].first, crossings[y][i + 1].first));
                }
            }
        }
    }
    std::vector<uint8_t> out((size_t)w * h * 4, 255);
    std::vector<float> cover(w);
    for (int y = 0; y < h; y++) {
        std::fill(cover.begin(), cover.end(), 0.0f);
        for (int l = 0; l < kLines; l++) {
            auto& line = spans[(size_t)y * kLines + l];
            std::sort(line.begin(), line.end(), [](const ImVec2& a, const ImVec2& b) { return a.x < b.x; });
            float done = 0.0f; // paths over one another count once
            for (const ImVec2& span : line) {
                const float from = std::max(span.x, done), to = std::min(span.y, (float)w);
                for (int x = (int)from; x < w && x < to; x++) {
                    cover[x] += std::max(0.0f, std::min(to, x + 1.0f) - std::max(from, (float)x));
                }
                done = std::max(done, to);
            }
        }
        for (int x = 0; x < w; x++) {
            out[((size_t)y * w + x) * 4 + 3] = (uint8_t)std::lround(255.0f * std::min(cover[x] / kLines, 1.0f));
        }
    }
    return out;
}

// Drawn again at the exact size it covers, once that stops changing.
ImTextureID Texture(const std::string& view, const Drawing& drawing, int w, int h) {
    struct State {
        const Drawing* drawing = nullptr;
        int w = 0, h = 0, wantW = 0, wantH = 0;
        double since = 0.0;
    };
    static std::map<std::string, State> sStates;
    State& state = sStates[view];
    auto gui = std::dynamic_pointer_cast<Fast::Fast3dGui>(Ship::Context::GetRawInstance()->GetWindow()->GetGui());
    if (gui == nullptr) {
        return 0;
    }
    if (w != state.wantW || h != state.wantH) {
        state.wantW = w;
        state.wantH = h;
        state.since = ImGui::GetTime();
    }
    const std::string name = "ArtistHub.Controller." + view;
    if (state.drawing != &drawing || ((state.w != w || state.h != h) && ImGui::GetTime() - state.since > 0.15)) {
        state.drawing = &drawing;
        state.w = w;
        state.h = h;
        gui->LoadTextureFromRgba(name, Draw(OutlineOf(drawing), w, h).data(), w, h);
    }
    return gui->GetTextureByName(name);
}

// A drawing in a box on the screen, as large as fits.
struct Shown {
    ImVec2 at, size, min;
    float scale = 1.0f;
    ImVec2 On(ImVec2 p) const {
        return ImVec2(at.x + (p.x - min.x) * scale, at.y + (p.y - min.y) * scale);
    }
};

ImVec2 Fitting(const Drawing& drawing, float w, float h) {
    const Outline& shape = OutlineOf(drawing);
    const ImVec2 units(shape.max.x - shape.min.x, shape.max.y - shape.min.y);
    const float scale = std::min(w / units.x, h / units.y);
    return ImVec2(std::max(std::floor(units.x * scale), 8.0f), std::max(std::floor(units.y * scale), 8.0f));
}

Shown Place(const char* view, const Drawing& drawing, ImVec2 at, ImVec2 size, float alpha = 1.0f) {
    const Outline& shape = OutlineOf(drawing);
    Shown shown{ ImVec2(std::floor(at.x), std::floor(at.y)), size, shape.min, size.x / (shape.max.x - shape.min.x) };
    if (ImTextureID picture = Texture(view, drawing, (int)size.x, (int)size.y); picture != 0) {
        ImGui::GetWindowDrawList()->AddImage(picture, shown.at, ImVec2(shown.at.x + size.x, shown.at.y + size.y),
                                             ImVec2(0, 0), ImVec2(1, 1), ImGui::GetColorU32(ImVec4(1, 1, 1, alpha)));
    }
    return shown;
}

// Where a button is on a drawing. False when that controller hasn't got it.
bool Where(const Drawing& drawing, const std::string& place, ImVec2& at) {
    if (place == "Dpad") {
        ImVec2 up, down;
        if (Where(drawing, "DpadUp", up) && Where(drawing, "DpadDown", down)) {
            at = ImVec2((up.x + down.x) * 0.5f, (up.y + down.y) * 0.5f);
            return true;
        }
        return false;
    }
    for (const auto& one : drawing.places) {
        if (place == one.id) {
            at = one.at;
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// Shared by both pages.

void SaveChoices() {
    Ship::Context::GetRawInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
}

// The controller in use, as the kind chosen under Button Symbols.
const Drawing* InUse(int port) {
    return Find(HudButtons::PadDrawing(port));
}

const Drawing* Chosen(int port) {
    const std::string choice = CVarGetString(kPicture, "");
    return choice == "None" ? nullptr : Find(choice.empty() ? HudButtons::PadDrawing(port) : choice);
}

void PictureChoice(int port, float width) {
    const std::string choice = CVarGetString(kPicture, "");
    const Drawing* chosen = Find(choice);
    const Drawing* sensed = InUse(port);
    const std::string automatic = std::string("Automatic") + (sensed != nullptr ? std::string(" (") + sensed->title + ")" : "");
    UIWidgets::PushStyleCombobox(THEME_COLOR);
    ImGui::SetNextItemWidth(UIWidgets::WidthInWindow(width));
    UIWidgets::KeepPopupInWindow();
    const std::string shown = choice == "None" ? "No Picture" : chosen != nullptr ? chosen->title : automatic;
    if (ImGui::BeginCombo("##picture", shown.c_str(), ImGuiComboFlags_HeightLarge)) {
        auto item = [&](const std::string& id, const char* title) {
            if (ImGui::Selectable(title, id == choice)) {
                if (id.empty()) {
                    CVarClear(kPicture);
                } else {
                    CVarSetString(kPicture, id.c_str());
                }
                SaveChoices();
            }
        };
        item("", automatic.c_str());
        for (const Drawing& drawing : ControllerDrawings::kAll) {
            item(drawing.id, drawing.title);
        }
        item("None", "No Picture");
        ImGui::EndCombo();
    } else if (ImGui::IsItemHovered()) {
        UIWidgets::ShowTooltip("Which controller the picture shows. Automatic follows the one you plug in; pick one "
                               "yourself if yours isn't recognized.");
    }
    UIWidgets::PopStyleCombobox();
}

void DrawBadge(ImTextureID picture, ImVec2 size, ImVec2 pos, float width, float height) {
    if (picture == 0) {
        return;
    }
    const float fit = std::min({ 1.0f, width / size.x, height / size.y });
    size = ImVec2(size.x * fit, size.y * fit);
    const ImVec2 at(std::floor(pos.x + (width - size.x) * 0.5f), std::floor(pos.y + (height - size.y) * 0.5f));
    ImGui::GetWindowDrawList()->AddImage(picture, at, ImVec2(at.x + size.x, at.y + size.y));
}

ImU32 Faded(ImU32 colour, float alpha) {
    const int a = (int)std::lround(((colour >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
    return (colour & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT);
}

// A line that reads on white and on dark alike.
void DrawLine(ImVec2 from, ImVec2 bend, ImVec2 to, ImU32 colour, bool lit, bool dark) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float em = ImGui::GetFontSize(), thin = std::max(1.0f, std::round(em * 0.1f)) * (lit ? 2.0f : 1.0f);
    const float dot = em * (lit ? 0.32f : 0.22f);
    const ImVec2 points[] = { from, bend, to };
    if (dark) {
        const ImU32 edge = IM_COL32(18, 18, 30, 200);
        draw->AddPolyline(points, 3, edge, 0, thin + 2.0f);
        draw->AddCircleFilled(to, dot + 1.0f, edge);
    }
    draw->AddPolyline(points, 3, colour, 0, thin);
    draw->AddCircleFilled(to, dot, colour);
}

// ---------------------------------------------------------------------------------------------
// One controller with labels on both sides.

struct Label {
    std::string place;
    ImVec2 at; // on the drawing
    float width;
    std::function<bool(ImVec2 pos, float width)> draw; // true while it's pointed at
    ImVec2 pos, target;                                // on the screen
};

// Whether two labels on one side would have their lines cross the other way round less.
bool Cross(const Label& a, const Label& b) {
    auto turn = [](ImVec2 p, ImVec2 q, ImVec2 r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
    return turn(a.pos, a.target, b.pos) * turn(a.pos, a.target, b.target) < 0.0f &&
           turn(b.pos, b.target, a.pos) * turn(b.pos, b.target, a.target) < 0.0f;
}

// Returns the height it took.
float DrawLabelled(const char* view, const Drawing& drawing, std::vector<Label> labels, ImVec2 origin, float room,
                   float rowHeight, int port, float alpha = 1.0f) {
    const float em = ImGui::GetFontSize(), lead = std::floor(em * 1.6f), gap = std::floor(em * 0.4f);
    const Outline& shape = OutlineOf(drawing);
    const float centre = (shape.min.x + shape.max.x) * 0.5f;
    std::vector<Label> sides[2];
    // Buttons in the middle go to the side with fewer.
    std::stable_sort(labels.begin(), labels.end(), [&](const Label& a, const Label& b) {
        return std::abs(a.at.x - centre) > std::abs(b.at.x - centre);
    });
    for (Label& label : labels) {
        const bool middle = std::abs(label.at.x - centre) < 12.0f;
        const int side = middle ? (sides[1].size() < sides[0].size() ? 1 : 0) : (label.at.x > centre ? 1 : 0);
        sides[side].push_back(std::move(label));
    }
    float column[2] = { 0.0f, 0.0f };
    size_t most = 1;
    for (int s = 0; s < 2; s++) {
        for (const Label& label : sides[s]) {
            column[s] = std::max(column[s], label.width);
        }
        most = std::max(most, sides[s].size());
    }
    const float pitch = rowHeight + gap, least = pitch * most;
    const float forPicture = std::clamp(room - column[0] - column[1] - lead * 2.0f, em * 6.0f, em * 24.0f);
    const ImVec2 size = Fitting(drawing, forPicture, std::max(least, em * 14.0f));
    const float height = std::max(least, size.y);
    const float total = column[0] + column[1] + lead * 2.0f + size.x;
    const float left = std::floor(origin.x + std::max(0.0f, (room - total) * 0.5f));
    const Shown shown = Place(view, drawing,
                              ImVec2(left + column[0] + lead, origin.y + std::floor((height - size.y) * 0.5f)), size,
                              alpha);
    const ImU32 line = Faded(kLine, alpha), lineLit = Faded(kLineLit, alpha);

    for (int s = 0; s < 2; s++) {
        auto& side = sides[s];
        std::stable_sort(side.begin(), side.end(), [](const Label& a, const Label& b) { return a.at.y < b.at.y; });
        const float spread = side.empty() ? pitch : std::min(height / side.size(), pitch * 1.5f);
        const float top = origin.y + (height - spread * side.size()) * 0.5f;
        auto put = [&] {
            for (size_t i = 0; i < side.size(); i++) {
                side[i].pos = ImVec2(s == 0 ? left + column[0] : left + total - column[1],
                                     std::floor(top + spread * (i + 0.5f)) + 0.5f);
                side[i].target = shown.On(side[i].at);
            }
        };
        put();
        for (int pass = 0; pass < 12; pass++) {
            bool swapped = false;
            for (size_t i = 0; i + 1 < side.size(); i++) {
                if (Cross(side[i], side[i + 1])) {
                    std::swap(side[i], side[i + 1]);
                    put();
                    swapped = true;
                }
            }
            if (!swapped) {
                break;
            }
        }
    }
    std::vector<std::pair<const Label*, int>> lit;
    for (int s = 0; s < 2; s++) {
        for (const Label& label : sides[s]) {
            const float x = s == 0 ? label.pos.x - label.width : label.pos.x;
            const bool on = label.draw(ImVec2(x, std::floor(label.pos.y - rowHeight * 0.5f)), label.width) ||
                            HudButtons::IsHeld(label.place, port);
            if (on) {
                lit.push_back({ &label, s });
            } else {
                const ImVec2 bend(label.pos.x + (s == 0 ? lead : -lead) * 0.5f, label.pos.y);
                DrawLine(label.pos, bend, label.target, line, false, false);
            }
        }
    }
    for (const auto& [label, s] : lit) { // on top
        DrawLine(label->pos, ImVec2(label->pos.x + (s == 0 ? lead : -lead) * 0.5f, label->pos.y), label->target, lineLit,
                 true, false);
    }
    return height;
}

// ---------------------------------------------------------------------------------------------
// The HUD page.

struct Named {
    const char* id;
    const char* title;
};
const std::vector<Named> kPlaces = {
    { "LT", "Left Trigger" },      { "LB", "Left Bumper" },     { "Dpad", "D-Pad" },
    { "DpadUp", "D-Pad Up" },      { "DpadLeft", "D-Pad Left" }, { "DpadRight", "D-Pad Right" },
    { "DpadDown", "D-Pad Down" },  { "View", "View" },          { "LS", "Left Stick Press" },
    { "LeftStick", "Left Stick" }, { "RT", "Right Trigger" },   { "RB", "Right Bumper" },
    { "Y", "Top Button" },         { "B", "Right Button" },     { "X", "Left Button" },
    { "A", "Bottom Button" },      { "Menu", "Menu" },          { "RS", "Right Stick Press" },
    { "RightStick", "Right Stick" },
};

// A dropdown that shows only the symbol. True while it's pointed at or open.
bool SymbolChoice(const Named& place, ImVec2 pos, float width) {
    constexpr const char* kOwnText = "Custom";
    const float em = ImGui::GetFontSize(), gap = std::floor(em * 0.4f), height = ImGui::GetFrameHeight();
    const std::string symbolCVar = HudButtons::SymbolCVar(place.id), textCVar = HudButtons::TextCVar(place.id);
    const std::string choice = CVarGetString(symbolCVar.c_str(), "");
    const int face = (int)std::lround(em * 1.15f);
    ImGui::PushID(place.id);
    ImGui::SetCursorScreenPos(pos);
    ImGui::SetNextItemWidth(width);
    ImGui::SetNextWindowSizeConstraints(ImVec2(em * 12.0f, 0.0f), ImVec2(FLT_MAX, em * 22.0f));
    UIWidgets::KeepPopupInWindow();
    const bool open = ImGui::BeginCombo("##symbol", "", ImGuiComboFlags_HeightLargest);
    if (!open) {
        ImVec2 size;
        ImTextureID picture = HudButtons::PlacePicture(place.id, face, size);
        DrawBadge(picture, size, pos, width - height, height);
        const bool active = ImGui::IsItemHovered() ||
                            (ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible); // reached with keys
        if (active) {
            UIWidgets::ShowTooltip(std::string(place.title) + ": the symbol the HUD shows for it.");
        }
        ImGui::PopID();
        return active;
    }
    auto choose = [&](const std::string& name) {
        if (name.empty()) {
            CVarClear(symbolCVar.c_str());
        } else {
            CVarSetString(symbolCVar.c_str(), name.c_str());
        }
        SaveChoices();
    };
    ImGui::TextDisabled("%s", place.title);
    char text[5] = {};
    const std::string saved = CVarGetString(textCVar.c_str(), "");
    std::copy_n(saved.begin(), std::min<size_t>(saved.size(), 4), text);
    // Only what the badges' font is drawn with.
    auto plain = [](ImGuiInputTextCallbackData* data) { return data->EventChar < 32 || data->EventChar > 126 ? 1 : 0; };
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::InputTextWithHint("##text", "Your own, like L2", text, sizeof(text), ImGuiInputTextFlags_CallbackCharFilter,
                                 plain)) {
        CVarSetString(textCVar.c_str(), text);
        choose(text[0] != 0 ? kOwnText : "");
    }
    const float row = std::ceil(em * 1.5f);
    auto item = [&](const std::string& name, const char* label, bool badge) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable(("##" + name).c_str(), name == choice, 0, ImVec2(0.0f, row))) {
            choose(name);
        }
        if (badge) {
            ImVec2 size;
            ImTextureID picture = HudButtons::SymbolPicture(name, face, size);
            DrawBadge(picture, size, at, std::floor(em * 2.8f), row);
        }
        ImGui::GetWindowDrawList()->AddText(
            ImVec2(at.x + (badge ? std::floor(em * 3.2f) : gap), at.y + std::floor((row - em) * 0.5f)),
            ImGui::GetColorU32(ImGuiCol_Text), label);
    };
    item("", "Automatic", false);
    for (const auto& group : HudButtons::Symbols()) {
        ImGui::SeparatorText(group.title.c_str());
        for (const auto& name : group.names) {
            item(name, name.c_str(), true);
        }
    }
    ImGui::EndCombo();
    ImGui::PopID();
    return true;
}

// ---------------------------------------------------------------------------------------------
// The Controls page.

struct N64Button {
    uint32_t mask;
    const char* text;
    const char* title;
    Colors colour;
    ImVec2 at; // on the N64's drawing
};
constexpr uint32_t kAllC = BTN_CUP | BTN_CDOWN | BTN_CLEFT | BTN_CRIGHT;
constexpr uint32_t kAllD = BTN_DUP | BTN_DDOWN | BTN_DLEFT | BTN_DRIGHT;
const std::vector<N64Button> kN64 = {
    { BTN_A, "A", "A", Colors::Blue, { 360, 203 } },
    { BTN_B, "B", "B", Colors::Green, { 328, 168 } },
    { BTN_START, "Start", "Start", Colors::Red, { 240, 172 } },
    { BTN_L, "L", "L", Colors::LightGray, { 75, 58 } },
    { BTN_R, "R", "R", Colors::LightGray, { 405, 58 } },
    { BTN_Z, "Z", "Z (underneath)", Colors::LightGray, { 240, 400 } },
    { BTN_CUP, "C " ICON_FA_ARROW_UP, "C Up", Colors::Yellow, { 397, 110 } },
    { BTN_CDOWN, "C " ICON_FA_ARROW_DOWN, "C Down", Colors::Yellow, { 397, 165 } },
    { BTN_CLEFT, "C " ICON_FA_ARROW_LEFT, "C Left", Colors::Yellow, { 369, 138 } },
    { BTN_CRIGHT, "C " ICON_FA_ARROW_RIGHT, "C Right", Colors::Yellow, { 425, 138 } },
    { BTN_DUP, "D " ICON_FA_ARROW_UP, "D-Pad Up", Colors::Violet, { 92, 126 } },
    { BTN_DDOWN, "D " ICON_FA_ARROW_DOWN, "D-Pad Down", Colors::Violet, { 92, 176 } },
    { BTN_DLEFT, "D " ICON_FA_ARROW_LEFT, "D-Pad Left", Colors::Violet, { 66, 151 } },
    { BTN_DRIGHT, "D " ICON_FA_ARROW_RIGHT, "D-Pad Right", Colors::Violet, { 118, 151 } },
    { HudButtons::kStickInput, "Stick", "Stick", Colors::Pink, { 240, 266 } },
};
const N64Button kWholeC = { kAllC, "C", "All C buttons", Colors::Yellow, { 397, 138 } };
const N64Button kWholeD = { kAllD, "D-Pad", "Whole D-pad", Colors::Violet, { 92, 151 } };

struct Mapped {
    const N64Button* button;
    uint32_t picture; // the mask whose symbol stands for it
    std::vector<std::string> places;
};

// What's mapped, with the C buttons or the D-pad as one when they're all in the same single place.
// The game itself never uses the N64's D-pad: only 2Ship's D-Pad Equips does.
bool DpadUnused(const N64Button& button) {
    return button.colour == Colors::Violet && !CVarGetInteger("gEnhancements.Dpad.DpadEquips", 0);
}

std::vector<Mapped> Mappings(int port) {
    std::vector<Mapped> all;
    for (const N64Button& button : kN64) {
        all.push_back({ &button, button.mask, HudButtons::PlacesFor(button.mask, port) });
    }
    auto together = [&](uint32_t masks, const N64Button& whole, bool dpad) {
        std::vector<std::string> places;
        bool same = true, first = true;
        for (const Mapped& m : all) {
            if (m.button->mask == HudButtons::kStickInput || !(m.button->mask & masks)) {
                continue;
            }
            std::vector<std::string> here = m.places;
            if (dpad) {
                const std::string own = m.button->mask == BTN_DUP     ? "DpadUp"
                                        : m.button->mask == BTN_DDOWN ? "DpadDown"
                                        : m.button->mask == BTN_DLEFT ? "DpadLeft"
                                                                      : "DpadRight";
                here = here == std::vector<std::string>{ own } ? std::vector<std::string>{ "Dpad" } : here;
            }
            same = same && here.size() == 1 && (first || here == places);
            places = here;
            first = false;
        }
        if (!same || places.empty() || (dpad && places[0] != "Dpad")) {
            return;
        }
        std::erase_if(all, [&](const Mapped& m) {
            return m.button->mask != HudButtons::kStickInput && (m.button->mask & masks) != 0;
        });
        all.push_back({ &whole, 0, places });
    };
    together(kAllC, kWholeC, false);
    together(kAllD, kWholeD, true);
    return all;
}

float ChipWidth(const N64Button& button) {
    return std::ceil(ImGui::CalcTextSize(button.text).x + ImGui::GetFontSize() * 0.8f);
}

void DrawChip(const N64Button& button, ImVec2 pos, float width, float height, bool lit) {
    const ImVec4 fill = UIWidgets::ColorValues.at(button.colour);
    const ImVec2 size = ImGui::CalcTextSize(button.text), max(pos.x + width, pos.y + height);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float round = height * 0.3f;
    draw->AddRectFilled(pos, max, ImGui::GetColorU32(fill), round);
    if (lit) {
        draw->AddRect(pos, max, kLineLit, round, 0, std::max(2.0f, std::round(ImGui::GetFontSize() * 0.15f)));
    }
    draw->AddText(ImVec2(std::floor(pos.x + (width - size.x) * 0.5f), std::floor(pos.y + (height - size.y) * 0.5f)),
                  ImGui::GetColorU32(UIWidgets::TextOn(fill)), button.text);
}

// The player's controller, with what each button does. Buttons that do nothing are left out.
float DrawWhatButtonsDo(const Drawing& drawing, int port, ImVec2 origin, float room) {
    const float em = ImGui::GetFontSize(), row = std::floor(em * 1.5f), gap = std::floor(em * 0.25f);
    std::map<std::string, std::vector<const N64Button*>> does;
    for (const Mapped& m : Mappings(port)) {
        for (const std::string& place : m.places) {
            does[place].push_back(m.button);
        }
    }
    std::vector<Label> labels;
    for (const Named& place : kPlaces) {
        auto it = does.find(place.id);
        ImVec2 at;
        if (it == does.end() || !Where(drawing, place.id, at)) {
            continue;
        }
        float width = -gap;
        std::string title = std::string(place.title) + ": ";
        for (const N64Button* button : it->second) {
            width += ChipWidth(*button) + gap;
            title += (button == it->second.front() ? "" : ", ") + std::string(button->title);
        }
        labels.push_back({ place.id, at, width, [=, buttons = it->second](ImVec2 pos, float) {
                              const bool over =
                                  ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(pos, ImVec2(pos.x + width, pos.y + row));
                              for (const N64Button* button : buttons) {
                                  const float w = ChipWidth(*button);
                                  DrawChip(*button, pos, w, row, over || HudButtons::IsHeld(place.id, port));
                                  pos.x += w + gap;
                              }
                              if (over) {
                                  UIWidgets::ShowTooltip(title);
                              }
                              return over;
                          } });
    }
    return DrawLabelled(("Controls" + std::to_string(port)).c_str(), drawing, std::move(labels), origin, room, row, port);
}

// The N64's controller, a list of its buttons, and the player's: a line runs from each button through the list to the
// one it's mapped to.
float DrawN64(const Drawing* drawing, int port, ImVec2 origin, float room) {
    const Drawing& n64 = *Find("N64");
    const float em = ImGui::GetFontSize(), row = std::floor(em * 1.5f), gap = std::floor(em * 0.4f);
    const bool keys = drawing == nullptr;
    const int face = (int)std::lround(em * 1.1f);
    struct Row {
        Mapped mapped;
        ImTextureID picture = 0;
        ImVec2 size{ 0, 0 };
        std::vector<ImVec2> to; // on the player's drawing
        float order = 0.0f;
    };
    std::vector<Row> rows;
    float chips = 0.0f, badges = 0.0f;
    const Outline& a = OutlineOf(n64);
    for (Mapped& m : Mappings(port)) {
        if (keys && m.picture == 0) { // keys are told apart one by one
            for (const N64Button& button : kN64) {
                if (button.mask != HudButtons::kStickInput && (button.mask & m.button->mask)) {
                    rows.push_back({ { &button, button.mask, {} } });
                }
            }
        } else {
            rows.push_back({ std::move(m) });
        }
    }
    for (Row& r : rows) {
        r.picture = !keys && r.mapped.picture == 0 ? HudButtons::PlacePicture(r.mapped.places[0], face, r.size)
                                                   : HudButtons::InputPicture(r.mapped.picture, port, keys, face, r.size);
        // As high up as its two ends are together.
        r.order = (r.mapped.button->at.y - a.min.y) / (a.max.y - a.min.y);
        if (!keys) {
            const Outline& b = OutlineOf(*drawing);
            float sum = 0.0f;
            for (const std::string& place : r.mapped.places) {
                if (ImVec2 at; Where(*drawing, place, at)) {
                    r.to.push_back(at);
                    sum += (at.y - b.min.y) / (b.max.y - b.min.y);
                }
            }
            r.order = r.to.empty() ? r.order : (r.order + sum / r.to.size()) * 0.5f;
        }
    }
    std::erase_if(rows, [&](const Row& r) { return r.picture == 0 || (!keys && r.to.empty()); });
    for (const Row& r : rows) {
        chips = std::max(chips, ChipWidth(*r.mapped.button));
        badges = std::max(badges, r.size.x);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& x, const Row& y) { return x.order < y.order; });

    const float arrow = std::floor(em * 1.4f), middle = chips + arrow + badges;
    const float lead = std::floor(std::clamp(room * 0.06f, em, em * 2.5f));
    const float pitch = row + std::floor(em * 0.2f), least = pitch * std::max<size_t>(rows.size(), 1);
    const int pictures = keys ? 1 : 2;
    const float each = std::clamp((room - middle - lead * pictures) / pictures, em * 5.0f, em * 22.0f);
    const float tall = std::max(least, em * 15.0f);
    const ImVec2 sizeA = Fitting(n64, each, tall), sizeB = keys ? ImVec2(0, 0) : Fitting(*drawing, each, tall);
    const float height = std::max({ least, sizeA.y, sizeB.y });
    const float total = sizeA.x + lead + middle + (keys ? 0.0f : lead + sizeB.x);
    const float left = std::floor(origin.x + std::max(0.0f, (room - total) * 0.5f));
    const Shown shownA = Place(("N64" + std::to_string(port)).c_str(), n64,
                               ImVec2(left, origin.y + (height - sizeA.y) * 0.5f), sizeA);
    Shown shownB;
    if (!keys) {
        shownB = Place(("Controls" + std::to_string(port)).c_str(), *drawing,
                       ImVec2(left + total - sizeB.x, origin.y + (height - sizeB.y) * 0.5f), sizeB);
    }

    const float from = left + sizeA.x + lead, top = origin.y + (height - least) * 0.5f;
    const ImVec2 mouse = ImGui::GetMousePos();
    const bool inWindow = ImGui::IsWindowHovered();
    auto pointsAt = [&](ImVec2 p) {
        return inWindow && std::hypot(mouse.x - p.x, mouse.y - p.y) < em * 0.6f;
    };
    std::vector<bool> lit(rows.size());
    bool any = false;
    for (size_t i = 0; i < rows.size(); i++) {
        const float y = top + pitch * i;
        bool over = inWindow && ImGui::IsMouseHoveringRect(ImVec2(from, y), ImVec2(from + middle, y + pitch));
        over = over || pointsAt(shownA.On(rows[i].mapped.button->at));
        std::string where;
        for (size_t p = 0; p < rows[i].to.size(); p++) {
            over = over || pointsAt(shownB.On(rows[i].to[p]));
        }
        for (const std::string& place : rows[i].mapped.places) {
            lit[i] = lit[i] || (!keys && HudButtons::IsHeld(place, port));
            for (const Named& named : kPlaces) {
                where += place == named.id ? (where.empty() ? "" : ", ") + std::string(named.title) : "";
            }
        }
        if (over && !any) {
            UIWidgets::ShowTooltip(std::string("N64 ") + rows[i].mapped.button->title + (where.empty() ? "" : ": " + where) +
                                   (DpadUnused(*rows[i].mapped.button)
                                        ? "\nOnly used with D-Pad Equips (Enhancements)."
                                        : ""));
        }
        lit[i] = lit[i] || (over && !any);
        any = any || lit[i];
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (const bool now : { false, true }) { // the lit ones last, on top
        for (size_t i = 0; i < rows.size(); i++) {
            if (lit[i] != now) {
                continue;
            }
            const Row& r = rows[i];
            const float y = std::floor(top + pitch * i + pitch * 0.5f);
            ImVec4 colour = UIWidgets::ColorValues.at(r.mapped.button->colour);
            colour.w = any && !now ? 0.35f : DpadUnused(*r.mapped.button) && !now ? 0.3f : 1.0f;
            const ImU32 line = ImGui::GetColorU32(colour);
            DrawLine(ImVec2(from, y), ImVec2(from - lead * 0.5f, y), shownA.On(r.mapped.button->at), line, now, true);
            for (const ImVec2& to : r.to) {
                DrawLine(ImVec2(from + middle, y), ImVec2(from + middle + lead * 0.5f, y), shownB.On(to), line, now, true);
            }
        }
    }
    for (size_t i = 0; i < rows.size(); i++) {
        const float y = std::floor(top + pitch * i + pitch * 0.5f), alongFrom = from + chips + gap * 0.5f;
        const float alongTo = from + middle - badges - gap * 0.5f;
        const bool faded = DpadUnused(*rows[i].mapped.button) && !lit[i];
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, faded ? 0.4f : ImGui::GetStyle().Alpha);
        DrawChip(*rows[i].mapped.button, ImVec2(from, std::floor(y - row * 0.5f)), chips, row, lit[i]);
        const ImU32 text = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        const float tip = em * 0.22f;
        draw->AddLine(ImVec2(alongFrom, y), ImVec2(alongTo - tip, y), text, std::max(1.0f, em * 0.08f));
        draw->AddTriangleFilled(ImVec2(alongTo, y), ImVec2(alongTo - tip * 1.6f, y - tip), ImVec2(alongTo - tip * 1.6f, y + tip),
                                text);
        DrawBadge(rows[i].picture, rows[i].size, ImVec2(from + middle - badges, std::floor(y - row * 0.5f)), badges, row);
        ImGui::PopStyleVar();
    }
    float note = 0.0f;
    for (const Row& r : rows) {
        if (DpadUnused(*r.mapped.button)) {
            const char* text = "Faded: the D-pad, only used with D-Pad Equips (Enhancements).";
            const float width = std::min(room, ImGui::CalcTextSize(text).x);
            const ImVec2 size = ImGui::CalcTextSize(text, nullptr, false, width);
            draw->AddText(nullptr, 0.0f, ImVec2(origin.x, origin.y + height + gap), ImGui::GetColorU32(ImGuiCol_TextDisabled),
                          text, nullptr, width);
            note = size.y + gap;
            break;
        }
    }
    return height + note;
}

} // namespace

void ControllerView::DrawSymbols() {
    const int symbols = CVarGetInteger(kSymbols, 0);
    if (symbols == kKeyboardSymbols) {
        return;
    }
    const float em = ImGui::GetFontSize(), gap = std::floor(em * 0.4f), room = ImGui::GetContentRegionAvail().x;
    const bool custom = symbols == kCustomSymbols;
    ImGui::PushID("ControllerView");
    const Drawing* drawing = InUse(0);
    if (drawing == nullptr && custom) {
        drawing = Find("Generic"); // the choices need a picture
    }
    if (drawing != nullptr) {
        UIWidgets::PushStyleCombobox(THEME_COLOR);
        const float row = custom ? ImGui::GetFrameHeight() : std::floor(em * 1.5f);
        std::vector<Label> labels;
        for (const Named& place : kPlaces) {
            const std::string id = place.id;
            ImVec2 at;
            // Plain: the D-pad as one, and no stick presses. Custom: every button on its own.
            const bool only = custom ? id == "Dpad" : (id.rfind("Dpad", 0) == 0 && id != "Dpad") || id == "LS" || id == "RS";
            if (only || !Where(*drawing, id, at)) {
                continue;
            }
            if (custom) {
                labels.push_back({ id, at, std::floor(em * 2.4f) + row,
                                   [&place](ImVec2 pos, float width) { return SymbolChoice(place, pos, width); } });
                continue;
            }
            const int face = (int)std::lround(em * 1.25f);
            ImVec2 size(0, 0);
            ImTextureID picture = HudButtons::PlacePicture(id, face, size);
            labels.push_back({ id, at, size.x + gap, [=, &place](ImVec2 pos, float width) {
                                  DrawBadge(picture, size, pos, width, row);
                                  const bool over = ImGui::IsWindowHovered() &&
                                                    ImGui::IsMouseHoveringRect(pos, ImVec2(pos.x + width, pos.y + row));
                                  if (over) {
                                      UIWidgets::ShowTooltip(place.title);
                                  }
                                  return over;
                              } });
        }
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float height = DrawLabelled("Hud", *drawing, std::move(labels), origin, room, row, 0);
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(room, height + gap));
        UIWidgets::PopStyleCombobox();
    }
    if (custom) {
        const char* const reset = "Set All to Automatic";
        if (UIWidgets::Button(reset, UIWidgets::ButtonOptions()
                                         .Color(Colors::Gray)
                                         .Size(UIWidgets::Sizes::Inline)
                                         .Padding(ImVec2(10.0f, 6.0f))
                                         .Tooltip("Every button goes back to the symbols of the controller you're using."))) {
            for (const Named& place : kPlaces) {
                CVarClear(HudButtons::SymbolCVar(place.id).c_str());
                CVarClear(HudButtons::TextCVar(place.id).c_str());
            }
            SaveChoices();
        }
    }
    ImGui::PopID();
}

void ControllerView::DrawModernControls() {
    constexpr float kFadedWhenOff = 0.35f;
    const Drawing* drawing = InUse(0);
    if (drawing == nullptr) {
        drawing = Find("Generic");
    }
    if (drawing == nullptr) {
        return;
    }
    const float alpha = ModernControls_On() ? 1.0f : kFadedWhenOff;
    const float em = ImGui::GetFontSize(), row = std::floor(em * 1.5f), gap = std::floor(em * 0.4f);
    const float room = ImGui::GetContentRegionAvail().x;
    std::vector<Label> labels;
    for (const ModernControls::ButtonJob& job : ModernControls::WhatButtonsDo()) {
        ImVec2 at;
        if (!Where(*drawing, job.place, at)) {
            continue;
        }
        const float width = ImGui::CalcTextSize(job.does.c_str()).x;
        labels.push_back({ job.place, at, width, [=, text = job.does](ImVec2 pos, float w) {
                              const ImVec2 size = ImGui::CalcTextSize(text.c_str());
                              ImGui::GetWindowDrawList()->AddText(
                                  ImVec2(pos.x, std::floor(pos.y + (row - size.y) * 0.5f)),
                                  Faded(ImGui::GetColorU32(ImGuiCol_Text), alpha), text.c_str());
                              return false;
                          } });
    }
    ImGui::PushID("ModernControlsView");
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float height = DrawLabelled("Modern", *drawing, std::move(labels), origin, room, row, 0, alpha);
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(room, height + gap));
    ImGui::PopID();
}

void ControllerView::DrawMappings(int port) {
    const float em = ImGui::GetFontSize(), gap = std::floor(em * 0.4f), room = ImGui::GetContentRegionAvail().x;
    ImGui::PushID("ControllerView");
    const std::string choice = CVarGetString(kPicture, "");
    const Drawing* drawing = Chosen(port);
    PictureChoice(port, em * 17.0f);
    const char* const compare = "Compare with N64";
    UIWidgets::SameLineIfRoom(UIWidgets::CheckboxWidth(compare) + ImGui::GetFrameHeight());
    UIWidgets::CVarCheckbox(compare, kShowN64,
                            UIWidgets::CheckboxOptions().Switch().DefaultValue(true).Tooltip(
                                "Shows the N64's controller too, with a line from each of its buttons to the one on yours."));
    const bool n64 = CVarGetInteger(kShowN64, 1) != 0;
    if (choice != "None" && (n64 || drawing != nullptr)) {
        const ImVec2 at = ImGui::GetCursorScreenPos(), origin(at.x, at.y + gap);
        const float height = n64 ? DrawN64(drawing, port, origin, room) : DrawWhatButtonsDo(*drawing, port, origin, room);
        ImGui::SetCursorScreenPos(at);
        ImGui::Dummy(ImVec2(room, height + gap * 2.0f));
    }
    ImGui::PopID();
}
