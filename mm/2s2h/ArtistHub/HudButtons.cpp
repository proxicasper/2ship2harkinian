#include "HudButtons.h"
#include "ModernControls.h"
#include "QuickItems.h"
#include "HudPictures.h"
#include "PauseTitles.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>
#include <libultraship/libultraship.h>
#include <ship/window/gui/IconsFontAwesome4.h>
#include <ship/window/gui/resource/Font.h>
#include <ship/window/gui/resource/FontFactory.h>
#include <ship/controller/physicaldevice/ConnectedPhysicalDeviceManager.h>
#include <SDL2/SDL.h>
#include <zlib.h>
#include <fast/Fast3dGui.h>
#include "2s2h/BenPort.h"
#include "2s2h/BenGui/HudEditor.h"
#include "2s2h/BenGui/CosmeticEditor.h"

// A private copy of stb_truetype, for letter outlines as distance fields.
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <imstb_truetype.h>

extern "C" {
#include "macros.h"
#include "variables.h"
#include "functions.h"
// In BenPort.cpp.
uint32_t OTRGetGameRenderHeight();
int16_t OTRGetRectDimensionFromLeftEdge(float v);
int16_t OTRGetRectDimensionFromRightEdge(float v);
}

extern "C" void Kaleido_LoadItemNameStatic(void** segment, u32 texIndex); // z_kaleido_scope_NES.c
// In HudEditor.cpp.
void HudEditor_ModifyRectPosValuesFloat(f32* rectLeft, f32* rectTop);

namespace {

constexpr const char* kOn = "gArtistHub.Hud.ModernButtons";
constexpr const char* kSymbols = "gArtistHub.Hud.Symbols";
constexpr int kCustom = 5; // the last choice of kSymbols
constexpr const char* kButtonSize = "gArtistHub.Hud.ButtonSize";
constexpr const char* kHearts = "gArtistHub.Hud.ModernHearts";

// ---------------------------------------------------------------------------------------------
// What to show: a button's name on the controller in the player's hands.

enum class Family { Automatic, Xbox, PlayStation, Nintendo, Keyboard };
constexpr const char* kFamilyNames[] = { "", "Xbox", "PlayStation", "Nintendo", "Keyboard" };

enum class Kind { None, Letter, Pill, Key, Stick, DPad, Cross, Circle, Square, Triangle, Menu, View, Plus, Minus, Mouse };
enum class Dir { None, Up, Down, Left, Right };
constexpr const char* kDirNames[] = { "", " Up", " Down", " Left", " Right" };

struct Symbol {
    Kind kind = Kind::None;
    std::string text; // the letters drawn (Letter, Pill, Key, Stick)
    Dir dir = Dir::None;
    std::string name; // also the player's picture: <name>.png
    // What it's one direction of, when its looks don't tell: a stick or D-pad with the player's own symbols.
    Kind part = Kind::None;
};

struct Device {
    Family family = Family::Keyboard;
    bool ps3 = false;
    bool ps5 = false;
    bool swapped = false; // a Nintendo pad, where A is on the right and X at the top
    bool custom = false;  // the player's own symbols
};

Family PadFamily(SDL_GameController* pad, Device& device) {
    switch (SDL_GameControllerGetType(pad)) {
        case SDL_CONTROLLER_TYPE_PS3:
            device.ps3 = true;
            return Family::PlayStation;
        case SDL_CONTROLLER_TYPE_PS4:
            return Family::PlayStation;
        case SDL_CONTROLLER_TYPE_PS5:
            device.ps5 = true;
            return Family::PlayStation;
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
#if SDL_VERSION_ATLEAST(2, 24, 0)
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
#endif
            device.swapped = SDL_GetHintBoolean(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, SDL_TRUE);
            return Family::Nintendo;
        default:
            return Family::Xbox;
    }
}

bool PadInUse(SDL_GameController* pad) {
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
        if (SDL_GameControllerGetButton(pad, (SDL_GameControllerButton)b)) {
            return true;
        }
    }
    for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX; a++) {
        if (std::abs((int)SDL_GameControllerGetAxis(pad, (SDL_GameControllerAxis)a)) > 16000) {
            return true;
        }
    }
    return false;
}

bool KeyboardInUse() {
    // Keys and clicks for the menu aren't the player switching to the keyboard.
    auto gui = Ship::Context::GetRawInstance()->GetWindow()->GetGui();
    static auto sMenu = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (gui->GetMenuOrMenubarVisible() || ImGui::GetIO().WantCaptureMouse || ImGui::IsKeyDown(ImGuiKey_Escape) ||
        ImGui::IsKeyDown(ImGuiKey_F1)) {
        sMenu = now;
    }
    if (now - sMenu < std::chrono::milliseconds(300)) {
        return false;
    }
    // Only letters, arrows and the like: function keys and Alt or Super belong to the window.
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyAlt || io.KeySuper) {
        return false;
    }
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; k++) {
        if ((k < ImGuiKey_F1 || k > ImGuiKey_F24) && k != ImGuiKey_PrintScreen && ImGui::IsKeyDown((ImGuiKey)k)) {
            return true;
        }
    }
    return ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right);
}

// The device used last. A controller counts from the moment it's plugged in.
Device CurrentDevice() {
    static Device sDevice;
    static SDL_GameController* sPad = nullptr;
    auto pads = Ship::Context::GetRawInstance()
                    ->GetControlDeck()
                    ->GetConnectedPhysicalDeviceManager()
                    ->GetConnectedSDLGamepadsForPort(0);
    static size_t sPadCount = 0;
    SDL_GameController* use = nullptr;
    bool present = false;
    for (auto& [id, pad] : pads) {
        present = present || pad == sPad;
        if (PadInUse(pad)) {
            use = pad;
        }
    }
    if (use == nullptr && pads.size() > sPadCount) {
        use = pads.begin()->second;
    }
    sPadCount = pads.size();
    if (use != nullptr) {
        sPad = use;
        sDevice = {};
        sDevice.family = PadFamily(use, sDevice);
    } else if ((sPad != nullptr && !present) || KeyboardInUse()) {
        sPad = nullptr;
        sDevice = {};
    }
    const int choice = std::clamp(CVarGetInteger(kSymbols, 0), 0, kCustom);
    if (choice == kCustom) {
        Device own = sDevice;
        own.custom = true;
        return own;
    }
    const Family chosen = (Family)choice;
    if (chosen != Family::Automatic && chosen != sDevice.family) {
        Device forced;
        forced.family = chosen;
        return forced;
    }
    return sDevice;
}

Symbol Letters(Kind kind, const std::string& text) {
    return { kind, text, Dir::None, text };
}

Symbol Shape(Kind kind, const char* name, Dir dir = Dir::None) {
    return { kind, "", dir, std::string(name) + kDirNames[(int)dir] };
}

Dir ArrowIn(const std::string& name) {
    if (name.find(ICON_FA_ARROW_UP) != std::string::npos) {
        return Dir::Up;
    }
    if (name.find(ICON_FA_ARROW_DOWN) != std::string::npos) {
        return Dir::Down;
    }
    if (name.find(ICON_FA_ARROW_LEFT) != std::string::npos) {
        return Dir::Left;
    }
    return name.find(ICON_FA_ARROW_RIGHT) != std::string::npos ? Dir::Right : Dir::None;
}

bool StartsWith(const std::string& s, const char* start) {
    return s.rfind(start, 0) == 0;
}

// ---------------------------------------------------------------------------------------------
// The player's own symbols ("Button Layout" window).

struct Choice {
    const char* group; // a heading in the list, where a new one starts
    Symbol symbol;
};

// Every symbol to pick from, by its name.
const std::vector<Choice>& SymbolChoices() {
    static const std::vector<Choice> sChoices = [] {
        std::vector<Choice> all;
        auto add = [&](const char* group, std::vector<Symbol> symbols) {
            for (Symbol& symbol : symbols) {
                all.push_back({ group, std::move(symbol) });
                group = nullptr;
            }
        };
        auto letters = [](std::initializer_list<const char*> texts) {
            std::vector<Symbol> symbols;
            for (const char* text : texts) {
                symbols.push_back(Letters(strlen(text) == 1 ? Kind::Letter : Kind::Pill, text));
            }
            return symbols;
        };
        add("Letters", letters({ "A", "B", "X", "Y", "L", "R", "Z", "C" }));
        add("Shapes", { Shape(Kind::Cross, "Cross"), Shape(Kind::Circle, "Circle"), Shape(Kind::Square, "Square"),
                        Shape(Kind::Triangle, "Triangle") });
        add("Shoulders", letters({ "L1", "R1", "L2", "R2", "LB", "RB", "LT", "RT", "ZL", "ZR" }));
        add("Middle Buttons", { Shape(Kind::Menu, "Menu"), Shape(Kind::View, "View"), Shape(Kind::Plus, "Plus"),
                                Shape(Kind::Minus, "Minus") });
        add(nullptr, letters({ "Start", "Select", "Share", "Home" }));
        add("Sticks", { { Kind::Stick, "L", Dir::None, "Left Stick" }, { Kind::Stick, "R", Dir::None, "Right Stick" } });
        add(nullptr, letters({ "L3", "R3", "LS", "RS" }));
        add("D-Pad", { Shape(Kind::DPad, "D-Pad", Dir::Up), Shape(Kind::DPad, "D-Pad", Dir::Down),
                       Shape(Kind::DPad, "D-Pad", Dir::Left), Shape(Kind::DPad, "D-Pad", Dir::Right) });
        return all;
    }();
    return sChoices;
}

constexpr const char* kOwnText = "Custom"; // the choice that goes with a text of the player's own

std::string OwnCVar(const std::string& place, const char* what) {
    return "gArtistHub.Hud.Own." + place + "." + what;
}

// Where an input sits on the controller: the name its choice is saved under.
std::string PlaceOf(const std::string& n, const Device& device) {
    static const char* const sDirs[] = { "", "Up", "Down", "Left", "Right" };
    if (StartsWith(n, "Left Stick") || StartsWith(n, "Right Stick")) {
        return n[0] == 'L' ? "LeftStick" : "RightStick";
    }
    if (StartsWith(n, "D-Pad")) {
        const Dir dir = ArrowIn(n);
        return dir == Dir::None ? "" : std::string("Dpad") + sDirs[(int)dir];
    }
    if (device.swapped) {
        static const std::map<std::string, std::string> sSwap = { { "A", "B" }, { "B", "A" }, { "X", "Y" }, { "Y", "X" } };
        if (auto it = sSwap.find(n); it != sSwap.end()) {
            return it->second;
        }
    }
    return n == ICON_FA_BARS ? "Menu" : n;
}

// What the player chose for an input; nothing while it's on Automatic.
Symbol OwnSymbol(const std::string& n, const Device& device) {
    const std::string place = PlaceOf(n, device);
    if (place.empty()) {
        return {};
    }
    const std::string choice = CVarGetString(OwnCVar(place, "Symbol").c_str(), "");
    Symbol symbol;
    if (choice == kOwnText) {
        const std::string text = CVarGetString(OwnCVar(place, "Text").c_str(), "");
        if (text.find_first_not_of(' ') == std::string::npos) {
            return {};
        }
        symbol = Letters(text.size() == 1 ? Kind::Letter : Kind::Pill, text);
    } else {
        for (const Choice& c : SymbolChoices()) {
            if (c.symbol.name == choice) {
                symbol = c.symbol;
            }
        }
    }
    if (symbol.kind == Kind::None) {
        return {};
    }
    if (place == "LeftStick" || place == "RightStick") {
        symbol.part = Kind::Stick;
        if (const Dir dir = ArrowIn(n); dir != Dir::None && symbol.kind != Kind::DPad) {
            symbol.dir = dir;
            symbol.name += kDirNames[(int)dir];
        }
    } else if (StartsWith(place, "Dpad")) {
        symbol.part = Kind::DPad;
    }
    return symbol;
}

// From the engine's own (Xbox) input names.
Symbol PadSymbol(const std::string& n, const Device& device) {
    const Dir dir = ArrowIn(n);
    if (device.custom) {
        if (Symbol own = OwnSymbol(n, device); own.kind != Kind::None) {
            return own;
        }
    }
    if (StartsWith(n, "Left Stick") || StartsWith(n, "Right Stick")) {
        const bool left = n[0] == 'L';
        return { Kind::Stick, left ? "L" : "R", dir, std::string(left ? "Left Stick" : "Right Stick") + kDirNames[(int)dir] };
    }
    if (StartsWith(n, "D-Pad")) {
        return Shape(Kind::DPad, "D-Pad", dir);
    }
    static const std::map<std::string, std::string> sPlayStation = {
        { "LB", "L1" }, { "RB", "R1" }, { "LT", "L2" }, { "RT", "R2" }, { "LS", "L3" }, { "RS", "R3" }, { "Share", "Mic" },
    };
    static const std::map<std::string, std::string> sNintendo = {
        { "LB", "L" }, { "RB", "R" }, { "LT", "ZL" }, { "RT", "ZR" }, { "Share", "Capture" }, { "Xbox", "Home" },
    };
    const bool menu = n == ICON_FA_BARS;
    if (device.family == Family::PlayStation) {
        if (n == "A") {
            return Shape(Kind::Cross, "Cross");
        } else if (n == "B") {
            return Shape(Kind::Circle, "Circle");
        } else if (n == "X") {
            return Shape(Kind::Square, "Square");
        } else if (n == "Y") {
            return Shape(Kind::Triangle, "Triangle");
        } else if (menu) {
            return device.ps3 ? Letters(Kind::Pill, "Start") : Shape(Kind::Menu, "Options");
        } else if (n == "View") {
            return Letters(Kind::Pill, device.ps3 ? "Select" : device.ps5 ? "Create" : "Share");
        } else if (n == "Xbox") {
            return Letters(Kind::Pill, "PS");
        } else if (auto it = sPlayStation.find(n); it != sPlayStation.end()) {
            return Letters(Kind::Pill, it->second);
        }
    } else if (device.family == Family::Nintendo) {
        if (menu) {
            return Shape(Kind::Plus, "Plus");
        } else if (n == "View") {
            return Shape(Kind::Minus, "Minus");
        } else if (auto it = sNintendo.find(n); it != sNintendo.end()) {
            return Letters(Kind::Pill, it->second);
        }
    } else if (menu) {
        return Shape(Kind::Menu, "Menu");
    } else if (n == "View") {
        return Shape(Kind::View, "View");
    }
    return Letters(n.size() == 1 ? Kind::Letter : Kind::Pill, n);
}

// From the key names SDL and Windows give.
Symbol KeySymbol(std::string n) {
    if (StartsWith(n, "Mouse")) {
        const std::string button = n.substr(5);
        if (button == "Left" || button == "Right") {
            return Shape(Kind::Mouse, "Mouse", button == "Left" ? Dir::Left : Dir::Right);
        }
        if (button == "Middle") {
            return Shape(Kind::Mouse, "Mouse Middle");
        }
        return Letters(Kind::Key, button == "Backward" ? "Mouse 4" : "Mouse 5");
    }
    if (StartsWith(n, "Wheel")) {
        return Letters(Kind::Key, "Wheel " + n.substr(5));
    }
    static const std::map<std::string, Dir> sArrows = {
        { "Up", Dir::Up }, { "Down", Dir::Down }, { "Left", Dir::Left }, { "Right", Dir::Right }
    };
    if (auto it = sArrows.find(n); it != sArrows.end()) {
        return { Kind::Key, "", it->second, "Arrow " + n };
    }
    for (const char* side : { "Left ", "Right " }) {
        if (StartsWith(n, side)) {
            n = n.substr(strlen(side));
        }
    }
    static const std::map<std::string, std::string> sShort = {
        { "Return", "Enter" }, { "Escape", "Esc" },   { "Backspace", "Bksp" }, { "PageUp", "PgUp" },
        { "Page Up", "PgUp" }, { "PageDown", "PgDn" }, { "Page Down", "PgDn" }, { "Delete", "Del" },
        { "Insert", "Ins" },   { "CapsLock", "Caps" }, { "Caps Lock", "Caps" }, { "GUI", "Win" },
        { "Control", "Ctrl" },
    };
    if (auto it = sShort.find(n); it != sShort.end()) {
        n = it->second;
    }
    if (StartsWith(n, "Keypad ")) {
        n = "Num " + n.substr(7);
    }
    if (n.size() == 1) {
        n[0] = (char)std::toupper((unsigned char)n[0]);
    }
    return Letters(Kind::Key, n);
}

// The symbol for the best of several inputs mapped to one thing (a map of id to mapping). Plain
// buttons are preferred to triggers, triggers to stick directions.
template <typename Mappings> Symbol BestSymbol(const Mappings& mappings, const Device& device) {
    const bool wantKeys = device.family == Family::Keyboard;
    int bestRank = 1000;
    std::string best;
    bool bestIsKey = false;
    for (const auto& [id, mapping] : mappings) {
        const auto type = mapping->GetPhysicalDeviceType();
        const bool key = type != Ship::PhysicalDeviceType::SDLGamepad;
        const std::string name = mapping->GetPhysicalInputName();
        if (name.empty()) {
            continue;
        }
        int rank = key == wantKeys ? 0 : 100; // the other device only when this one has nothing
        rank += type == Ship::PhysicalDeviceType::Mouse ? 1 : 0;
        rank += name.find("Stick") != std::string::npos ? 2 : (!key && (name == "LT" || name == "RT")) ? 1 : 0;
        if (rank < bestRank || (rank == bestRank && name < best)) {
            bestRank = rank;
            best = name;
            bestIsKey = key;
        }
    }
    if (best.empty()) {
        return {};
    }
    if (bestIsKey) {
        return KeySymbol(best);
    }
    Device pad = device;
    if (wantKeys) {
        pad.family = Family::Xbox;
    }
    return PadSymbol(best, pad);
}

std::shared_ptr<Ship::Controller> PlayerController() {
    return Ship::Context::GetRawInstance()->GetControlDeck()->GetControllerByPort(0);
}

// A controller's button for an N64 (or 2Ship custom) button, or nothing. Never Controller::GetButton for a button
// that may not exist: it adds an empty one, which crashes the next read of the controller.
std::shared_ptr<Ship::ControllerButton> FindButton(const std::shared_ptr<Ship::Controller>& controller, uint32_t n64) {
    if (controller == nullptr) {
        return nullptr;
    }
    const auto buttons = controller->GetAllButtons();
    const auto found = buttons.find((CONTROLLERBUTTONS_T)n64);
    return found != buttons.end() ? found->second : nullptr;
}

// The symbol for whatever the player has mapped to an N64 button.
Symbol SymbolFor(uint32_t n64Button, const Device& device) {
    if (device.family != Family::Keyboard) {
        if (const std::string input = ModernControls::InputFor(n64Button); !input.empty()) {
            return PadSymbol(input, device);
        }
    }
    auto controller = PlayerController();
    auto button = FindButton(controller, n64Button);
    return button != nullptr ? BestSymbol(button->GetAllButtonMappings(), device) : Symbol{};
}

// A whole stick or D-pad, when that's what `direction` belongs to; else nothing.
Symbol WithoutDirection(const Symbol& direction) {
    if (direction.part == Kind::Stick) {
        Symbol whole = direction;
        if (whole.dir != Dir::None && whole.kind != Kind::DPad) {
            whole.name.resize(whole.name.size() - strlen(kDirNames[(int)whole.dir]));
            whole.dir = Dir::None;
        }
        return whole;
    }
    if (direction.kind == Kind::DPad || direction.part == Kind::DPad) {
        return Shape(Kind::DPad, "D-Pad");
    }
    if (direction.kind == Kind::Stick) {
        return { Kind::Stick, direction.text, Dir::None, direction.text == "L" ? "Left Stick" : "Right Stick" };
    }
    return {};
}

// The symbol for what moves Link.
Symbol MoveSymbol(const Device& device) {
    auto controller = PlayerController();
    auto stick = controller != nullptr ? controller->GetLeftStick() : nullptr;
    if (stick == nullptr) {
        return {};
    }
    auto directions = stick->GetAllAxisDirectionMappings();
    return WithoutDirection(BestSymbol(directions[Ship::Direction::LEFT], device));
}

// What to push to go left and right: one stick, or two keys.
std::vector<Symbol> BrowseSymbols(const Device& device) {
    if (Symbol stick = MoveSymbol(device); stick.kind != Kind::None) {
        return { stick };
    }
    auto controller = PlayerController();
    auto stick = controller != nullptr ? controller->GetLeftStick() : nullptr;
    if (stick == nullptr) {
        return {};
    }
    auto directions = stick->GetAllAxisDirectionMappings();
    return { BestSymbol(directions[Ship::Direction::LEFT], device), BestSymbol(directions[Ship::Direction::RIGHT], device) };
}

// ---------------------------------------------------------------------------------------------
// Drawing the pictures, at the exact size they cover on screen.

struct Rgb {
    float r, g, b;
};
constexpr Rgb kFace = { 1.0f, 1.0f, 1.0f };
constexpr Rgb kInk = { 0.10f, 0.10f, 0.12f };
constexpr Rgb kDark = { 0.04f, 0.04f, 0.05f };

struct Canvas {
    int w, h;
    std::vector<float> px; // premultiplied

    Canvas(int width, int height) : w(width), h(height), px((size_t)width * height * 4, 0.0f) {
    }

    // Fills where `distance` (pixels, negative inside) says, with a one-pixel soft edge.
    template <typename Distance> void Fill(Rgb c, float alpha, Distance distance) {
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                Blend(x, y, c, alpha * std::clamp(0.5f - distance(x + 0.5f, y + 0.5f), 0.0f, 1.0f));
            }
        }
    }

    void Blend(int x, int y, Rgb c, float a) {
        if (a <= 0.0f || x < 0 || y < 0 || x >= w || y >= h) {
            return;
        }
        float* p = &px[((size_t)y * w + x) * 4];
        const float in[4] = { c.r * a, c.g * a, c.b * a, a };
        for (int i = 0; i < 4; i++) {
            p[i] = in[i] + p[i] * (1.0f - a);
        }
    }

    std::vector<uint8_t> Bytes() const {
        std::vector<uint8_t> out(px.size());
        for (size_t i = 0; i < px.size(); i += 4) {
            const float a = px[i + 3];
            for (int c = 0; c < 3; c++) {
                // Clear pixels are white like the badges' edges, so filtering leaves no dark rim.
                out[i + c] = (uint8_t)std::lround(255.0f * (a > 0.002f ? std::min(px[i + c] / a, 1.0f) : 1.0f));
            }
            out[i + 3] = (uint8_t)std::lround(255.0f * std::min(a, 1.0f));
        }
        return out;
    }
};

float RoundBox(float x, float y, float cx, float cy, float halfW, float halfH, float radius) {
    const float dx = std::fabs(x - cx) - halfW + radius, dy = std::fabs(y - cy) - halfH + radius;
    return std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f)) + std::min(std::max(dx, dy), 0.0f) - radius;
}

float Segment(float x, float y, float ax, float ay, float bx, float by) {
    const float dx = bx - ax, dy = by - ay;
    const float t = std::clamp(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
    return std::hypot(x - ax - t * dx, y - ay - t * dy);
}

// A filled triangle pointing `dir`, `size` tall from base to tip.
float ArrowDistance(float x, float y, float cx, float cy, float size, Dir dir) {
    float u = x - cx, v = y - cy; // v: towards the tip
    switch (dir) {
        case Dir::Up:
            v = -v;
            break;
        case Dir::Down:
            break;
        case Dir::Left:
            std::swap(u, v);
            v = -v;
            break;
        default:
            std::swap(u, v);
            break;
    }
    const float half = size * 0.5f, side = size * 0.62f; // half the base
    const float len = std::hypot(size, side);
    const float slope = (std::fabs(u) * size + (v - half) * side) / len;
    return std::max(slope, -v - half);
}

// A font shipped in 2ship.o2r, read once (nullptr when it's missing).
const stbtt_fontinfo* LoadFont(const std::string& path) {
    struct Loaded {
        stbtt_fontinfo info;
        std::shared_ptr<Ship::Font> font; // keeps the font's bytes alive
    };
    static std::map<std::string, Loaded> sLoaded;
    auto found = sLoaded.find(path);
    if (found == sLoaded.end()) {
        Loaded loaded{};
        auto init = std::make_shared<Ship::ResourceInitData>();
        init->Format = RESOURCE_FORMAT_BINARY;
        init->Type = static_cast<uint32_t>(RESOURCE_TYPE_FONT);
        init->ResourceVersion = 0;
        init->Path = path;
        auto font = std::static_pointer_cast<Ship::Font>(
            Ship::Context::GetRawInstance()->GetResourceManager()->LoadResource(path, false, init));
        if (font != nullptr && font->Data != nullptr) {
            const auto* data = reinterpret_cast<const unsigned char*>(font->Data);
            if (stbtt_InitFont(&loaded.info, data, stbtt_GetFontOffsetForIndex(data, 0))) {
                loaded.font = font;
            }
        }
        found = sLoaded.emplace(path, loaded).first;
    }
    return found->second.font != nullptr ? &found->second.info : nullptr;
}

const stbtt_fontinfo* LetterFont() {
    return LoadFont("fonts/Montserrat-Regular.ttf");
}

constexpr float kTextGrow = 0.032f; // the regular weight, thickened by this much of its size

float TextWidth(const stbtt_fontinfo* font, const std::string& text, float em) {
    if (font == nullptr) {
        return 0.0f;
    }
    const float scale = stbtt_ScaleForMappingEmToPixels(font, em);
    float width = 0.0f;
    for (unsigned char c : text) {
        int advance = 0, bearing = 0;
        stbtt_GetCodepointHMetrics(font, c, &advance, &bearing);
        width += advance * scale + kTextGrow * em;
    }
    return width;
}

// Centred on (cx, cy) by the height of its capitals.
void Text(Canvas& canvas, const stbtt_fontinfo* font, const std::string& text, float cx, float cy, float em,
          Rgb colour) {
    if (font == nullptr) {
        return;
    }
    const float scale = stbtt_ScaleForMappingEmToPixels(font, em);
    const float grow = kTextGrow * em;
    const int pad = (int)std::ceil(grow) + 2;
    const float perPixel = 100.0f / pad;
    const float baseline = cy + 0.35f * em; // capitals are 0.7 em tall
    float x = cx - TextWidth(font, text, em) * 0.5f + grow * 0.5f;
    for (unsigned char c : text) {
        int advance = 0, bearing = 0, w = 0, h = 0, ox = 0, oy = 0;
        stbtt_GetCodepointHMetrics(font, c, &advance, &bearing);
        unsigned char* sdf = stbtt_GetCodepointSDF(font, scale, c, pad, 128, perPixel, &w, &h, &ox, &oy);
        if (sdf != nullptr) {
            auto at = [&](int ix, int iy) { return ix < 0 || iy < 0 || ix >= w || iy >= h ? 0.0f : (float)sdf[iy * w + ix]; };
            const int left = (int)std::floor(x + ox), top = (int)std::floor(baseline + oy);
            for (int py = top; py <= top + h; py++) {
                for (int qx = left; qx <= left + w; qx++) {
                    const float sx = qx - (x + ox), sy = py - (baseline + oy);
                    const int ix = (int)std::floor(sx), iy = (int)std::floor(sy);
                    const float fx = sx - ix, fy = sy - iy;
                    const float v = (at(ix, iy) * (1 - fx) + at(ix + 1, iy) * fx) * (1 - fy) +
                                    (at(ix, iy + 1) * (1 - fx) + at(ix + 1, iy + 1) * fx) * fy;
                    canvas.Blend(qx, py, colour, std::clamp((v - 128.0f) / perPixel + grow + 0.5f, 0.0f, 1.0f));
                }
            }
            stbtt_FreeSDF(sdf, nullptr);
        }
        x += advance * scale + grow;
    }
}

// Clear pixels round a badge, so its soft edge isn't cut off.
constexpr int kMargin = 1;

// A stick's direction is an arrow outside its badge. The others have theirs on it.
bool HasPointer(const Symbol& s) {
    return s.dir != Dir::None && s.kind != Kind::DPad && s.kind != Kind::Key && s.kind != Kind::Mouse;
}

// The pointer sits outside the face, so its picture is larger than the face.
int PictureHeight(const Symbol& s, int face) {
    return (int)std::ceil(face * (HasPointer(s) ? 1.56f : 1.0f) + 2 * kMargin);
}

// A flat badge whose face is `face` pixels tall.
Canvas DrawSymbol(const Symbol& s, int face) {
    const float h = (float)face, m = (float)kMargin;
    const bool lettered = !s.text.empty();
    const float em = h * (s.kind == Kind::Letter ? 0.74f : s.text.size() == 1 ? 0.68f : 0.58f);
    float w = h;
    if (s.kind == Kind::Pill || (s.kind == Kind::Key && lettered)) {
        w = std::max(h * (s.kind == Kind::Pill ? 1.25f : 1.0f), TextWidth(LetterFont(), s.text, em) + h * 0.5f);
    }
    const int tall = PictureHeight(s, face);
    const bool pointer = HasPointer(s);
    Canvas c(w > h ? (int)std::ceil(w + 2 * m + (pointer ? 0.56f * h : 0.0f)) : tall, tall);
    const float cx = c.w * 0.5f, cy = c.h * 0.5f;
    const float radius = s.kind == Kind::Key ? h * 0.24f : s.kind == Kind::Pill ? h * 0.3f : h * 0.5f;
    const float ux = s.dir == Dir::Left ? -1.0f : s.dir == Dir::Right ? 1.0f : 0.0f;
    const float uy = s.dir == Dir::Up ? -1.0f : s.dir == Dir::Down ? 1.0f : 0.0f;
    if (pointer) {
        c.Fill(kFace, 1.0f, [&](float x, float y) {
            return ArrowDistance(x, y, cx + ux * (w * 0.5f + h * 0.15f), cy + uy * h * 0.65f, h * 0.23f, s.dir);
        });
    }
    c.Fill(kFace, 1.0f, [&](float x, float y) { return RoundBox(x, y, cx, cy, w * 0.5f, h * 0.5f, radius); });

    const float line = h * 0.065f; // half the thickness of a drawn line
    auto stroke = [&](float ax, float ay, float bx, float by) {
        c.Fill(kInk, 1.0f, [&](float x, float y) {
            return Segment(x, y, cx + ax * h, cy + ay * h, cx + bx * h, cy + by * h) - line;
        });
    };
    switch (s.kind) {
        case Kind::Letter:
        case Kind::Pill:
            Text(c, LetterFont(), s.text, cx, cy, em, kInk);
            break;
        case Kind::Key:
            if (lettered) {
                Text(c, LetterFont(), s.text, cx, cy, em, kInk);
            } else {
                c.Fill(kInk, 1.0f, [&](float x, float y) { return ArrowDistance(x, y, cx, cy, h * 0.42f, s.dir); });
            }
            break;
        case Kind::Stick:
            // A ring inside the rim, like a stick seen from above.
            c.Fill(kInk, 1.0f,
                   [&](float x, float y) { return std::fabs(std::hypot(x - cx, y - cy) - h * 0.39f) - h * 0.03f; });
            Text(c, LetterFont(), s.text, cx, cy, h * 0.60f, kInk);
            break;
        case Kind::DPad: {
            const float arm = h * 0.37f, half = h * 0.125f;
            c.Fill({ 0.62f, 0.62f, 0.64f }, 1.0f, [&](float x, float y) {
                return std::min(RoundBox(x, y, cx, cy, arm, half, h * 0.04f), RoundBox(x, y, cx, cy, half, arm, h * 0.04f));
            });
            if (s.dir != Dir::None) {
                const float reach = h * 0.42f, start = h * 0.10f;
                const float mid = (reach + start) * 0.5f, along = (reach - start) * 0.5f, across = h * 0.15f;
                c.Fill(kInk, 1.0f, [&](float x, float y) {
                    return RoundBox(x, y, cx + ux * mid, cy + uy * mid, ux != 0.0f ? along : across,
                                    ux != 0.0f ? across : along, h * 0.04f);
                });
            }
            break;
        }
        case Kind::Cross:
            stroke(-0.21f, -0.21f, 0.21f, 0.21f);
            stroke(-0.21f, 0.21f, 0.21f, -0.21f);
            break;
        case Kind::Circle:
            c.Fill(kInk, 1.0f,
                   [&](float x, float y) { return std::fabs(std::hypot(x - cx, y - cy) - h * 0.25f) - line; });
            break;
        case Kind::Square:
            c.Fill(kInk, 1.0f, [&](float x, float y) {
                return std::fabs(RoundBox(x, y, cx, cy, h * 0.215f, h * 0.215f, h * 0.02f)) - line;
            });
            break;
        case Kind::Triangle:
            stroke(0.0f, -0.28f, 0.26f, 0.17f);
            stroke(0.26f, 0.17f, -0.26f, 0.17f);
            stroke(-0.26f, 0.17f, 0.0f, -0.28f);
            break;
        case Kind::Menu:
            for (float y : { -0.17f, 0.0f, 0.17f }) {
                stroke(-0.21f, y, 0.21f, y);
            }
            break;
        case Kind::View: {
            // Two overlapping windows: the front one covers the back one's corner.
            const float half = h * 0.145f, off = h * 0.085f, l = h * 0.04f;
            auto window = [&](float x, float y, float dx) { return RoundBox(x, y, cx + dx, cy + dx, half * 1.15f, half, l); };
            c.Fill(kInk, 1.0f, [&](float x, float y) { return std::fabs(window(x, y, -off)) - l; });
            c.Fill(kFace, 1.0f, [&](float x, float y) { return window(x, y, off) - l * 2.2f; });
            c.Fill(kInk, 1.0f, [&](float x, float y) { return std::fabs(window(x, y, off)) - l; });
            break;
        }
        case Kind::Plus:
            stroke(0.0f, -0.22f, 0.0f, 0.22f);
            stroke(-0.22f, 0.0f, 0.22f, 0.0f);
            break;
        case Kind::Minus:
            stroke(-0.22f, 0.0f, 0.22f, 0.0f);
            break;
        case Kind::Mouse: {
            auto mouse = [&](float x, float y) { return RoundBox(x, y, cx, cy, h * 0.22f, h * 0.33f, h * 0.2f); };
            const float split = cy - h * 0.04f;
            if (s.dir != Dir::None) {
                const float side = s.dir == Dir::Left ? -1.0f : 1.0f;
                c.Fill(kInk, 1.0f, [&](float x, float y) {
                    return std::max({ mouse(x, y), y - split, -(x - cx) * side + h * 0.03f });
                });
            } else {
                stroke(0.0f, -0.17f, 0.0f, -0.09f);
            }
            c.Fill(kInk, 1.0f, [&](float x, float y) { return std::fabs(mouse(x, y)) - h * 0.035f; });
            break;
        }
        default:
            break;
    }
    return c;
}

// ---------------------------------------------------------------------------------------------
// The player's own pictures.

// The picture for `name`, for this family or for all of them. Empty if there is none.
std::filesystem::path PictureFile(const std::string& name, Family family) {
    return HudPictures::Find(family == Family::Automatic ? name
                                                         : "Buttons/" + std::string(kFamilyNames[(int)family]) + "/" + name);
}

// A PNG scaled to `height` pixels (averaged, so large pictures stay smooth). Width 0 if unreadable.
Canvas LoadPicture(const std::filesystem::path& path, int height) {
    HudPictures::Image image;
    if (!HudPictures::Load(path, height, image)) {
        SPDLOG_ERROR("HUD picture couldn't be read: {}", path.string());
        return Canvas(0, 0);
    }
    const int w = image.w, h = image.h;
    const unsigned char* data = image.rgba.data();
    const int width = std::clamp((int)std::lround((double)height * w / h), 1, 1000);
    Canvas out(width, height);
    constexpr int kTaps = 4;
    const int tapsX = std::max(kTaps, (w + width - 1) / width), tapsY = std::max(kTaps, (h + height - 1) / height);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            float* p = &out.px[((size_t)y * width + x) * 4];
            for (int ty = 0; ty < tapsY; ty++) {
                const int sy = std::min((int)((y + (ty + 0.5f) / tapsY) * h / height), h - 1);
                for (int tx = 0; tx < tapsX; tx++) {
                    const int sx = std::min((int)((x + (tx + 0.5f) / tapsX) * w / width), w - 1);
                    const unsigned char* s = data + ((size_t)sy * w + sx) * 4;
                    const float a = s[3] / 255.0f / (tapsX * tapsY);
                    p[0] += s[0] / 255.0f * a;
                    p[1] += s[1] / 255.0f * a;
                    p[2] += s[2] / 255.0f * a;
                    p[3] += a;
                }
            }
        }
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// On screen.

struct Picture {
    int w = 0, h = 0;
    float margin = 0; // pixels of outline round the face
    std::vector<uint8_t> rgba;
};

// Never freed: the renderer knows textures by their address.
Picture& Cached(const std::string& key, const std::function<Picture()>& make) {
    static std::map<std::string, std::unique_ptr<Picture>> sPictures;
    auto& slot = sPictures[key];
    if (slot == nullptr) {
        slot = std::make_unique<Picture>(make());
    }
    return *slot;
}

Picture ToPicture(const Canvas& canvas, float margin) {
    return { canvas.w, canvas.h, margin, canvas.Bytes() };
}

std::string FileStamp(const std::filesystem::path& path) {
    std::error_code ec;
    // The count is a 128-bit number on macOS, which to_string() doesn't take.
    return std::to_string((long long)std::filesystem::last_write_time(path, ec).time_since_epoch().count());
}

// Pixels a HUD length covers, in steps of 2 so a resized window doesn't make a picture per pixel.
int Pixels(float units, HudEditorElementID element) {
    HudEditor_SetActiveElement(element);
    const float scale = HudEditor_ShouldOverrideDraw() ? HudEditor_GetActiveElementScale() : 1.0f;
    hudEditorActiveElement = HUD_EDITOR_ELEMENT_NONE;
    const float px = units * scale * OTRGetGameRenderHeight() / 240.0f;
    return std::clamp((int)std::lround(px * 0.5f) * 2, 6, 500);
}

struct Rect {
    float x, y, w, h;
};

// The display list being written: the HUD's, the pause screen's or a text box's.
Gfx** sOut = nullptr;

// Draws the loaded texture (texW x texH) over `r`, in the HUD's 320x240 units, where the HUD Editor
// has put `element`.
void DrawLoaded(HudEditorElementID element, Rect r, int texW, int texH) {
    HudEditor_SetActiveElement(element);
    if (HudEditor_ShouldOverrideDraw()) {
        if (HudEditor_IsActiveElementHidden()) {
            hudEditorActiveElement = HUD_EDITOR_ELEMENT_NONE;
            return;
        }
        const float scale = HudEditor_GetActiveElementScale();
        HudEditor_ModifyRectPosValuesFloat(&r.x, &r.y);
        r.w *= scale;
        r.h *= scale;
    }
    hudEditorActiveElement = HUD_EDITOR_ELEMENT_NONE;
    const int x0 = (int)std::lround(r.x * 4.0f), y0 = (int)std::lround(r.y * 4.0f);
    const int w = std::max(1, (int)std::lround(r.w * 4.0f)), h = std::max(1, (int)std::lround(r.h * 4.0f));
    Gfx*& out = *sOut;
    gSPWideTextureRectangle(out++, x0, y0, x0 + w, y0 + h, G_TX_RENDERTILE, 0, 0, texW * 4096 / w,
                            texH * 4096 / h);
}

void LoadPictureTexture(const Picture& p, Color_RGBA8 tint) {
    Gfx*& out = *sOut;
    gDPPipeSync(out++);
    gDPSetCombineMode(out++, G_CC_MODULATEIA_PRIM, G_CC_MODULATEIA_PRIM);
    gDPSetPrimColor(out++, 0, 0, tint.r, tint.g, tint.b, tint.a);
    gDPLoadTextureTile(out++, p.rgba.data(), G_IM_FMT_RGBA, G_IM_SIZ_32b, p.w, p.h, 0, 0, p.w - 1, p.h - 1, 0,
                       G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD,
                       G_TX_NOLOD);
}

void DrawPicture(HudEditorElementID element, Rect r, const Picture& p, Color_RGBA8 tint) {
    if (p.w <= 0 || tint.a == 0) {
        return;
    }
    LoadPictureTexture(p, tint);
    DrawLoaded(element, r, p.w, p.h);
}

Color_RGBA8 White(int alpha) {
    return { 255, 255, 255, (u8)std::clamp(alpha, 0, 255) };
}

// The badge's colour: white, or the player's own from the Cosmetics Editor. The game fades buttons
// that can't be used now to this alpha; badges stay solid and turn grey instead. Below it, the whole
// HUD is on its way in or out, and they fade with it.
constexpr int kDisabledAlpha = 70;
Color_RGBA8 BadgeColour(const char* cosmeticId, int alpha) {
    const Color_RGBA8 c =
        cosmeticId != nullptr ? CosmeticEditor_GetChangedColor(255, 255, 255, 255, cosmeticId) : White(255);
    const float use = std::clamp((alpha - kDisabledAlpha) / (255.0f - kDisabledAlpha), 0.0f, 1.0f);
    const float light = 0.56f + 0.44f * use;
    return { (u8)(c.r * light), (u8)(c.g * light), (u8)(c.b * light), (u8)std::clamp(alpha * 255 / kDisabledAlpha, 0, 255) };
}

enum class Anchor { Left, Centre, Right };

// The player's own picture for a symbol, or ours.
const Picture& BadgePicture(const Symbol& symbol, Family family, int face) {
    const std::filesystem::path file = PictureFile(symbol.name, family);
    const Picture* picture = nullptr;
    if (!file.empty()) {
        picture = &Cached("file:" + file.string() + ":" + FileStamp(file) + ":" + std::to_string(face) + symbol.name,
                          [&] { return ToPicture(LoadPicture(file, PictureHeight(symbol, face)), (float)kMargin); });
    }
    if (picture == nullptr || picture->w == 0) {
        picture = &Cached(std::to_string((int)symbol.kind) + symbol.name + ":" + std::to_string(face),
                          [&] { return ToPicture(DrawSymbol(symbol, face), (float)kMargin); });
    }
    return *picture;
}

// A button's badge with its face `size` HUD units tall, centred on `y`. `x` is the face's left edge,
// centre or right edge. Returns the face's width (0: nothing to draw).
float DrawBadge(HudEditorElementID element, const Symbol& symbol, Family family, float x, float y,
                float size, Anchor anchor, Color_RGBA8 tint) {
    if (symbol.kind == Kind::None) {
        return 0.0f;
    }
    const int face = Pixels(size, element);
    const Picture* picture = &BadgePicture(symbol, family, face);
    const float unit = size / face; // HUD units per pixel
    const float faceW = (picture->w - 2 * picture->margin) * unit;
    const float left = anchor == Anchor::Left ? x : anchor == Anchor::Right ? x - faceW : x - faceW * 0.5f;
    DrawPicture(element,
                { left - picture->margin * unit, y - picture->h * unit * 0.5f, picture->w * unit, picture->h * unit },
                *picture, tint);
    return faceW;
}

// White text `size` HUD units tall with a dark copy all round it, readable over anything.
const Picture& EdgedText(const std::string& text, float size, HudEditorElementID element) {
    const int px = Pixels(size, element);
    return Cached("text:" + text + ":" + std::to_string(px), [&] {
        const stbtt_fontinfo* font = LetterFont();
        Canvas c((int)std::ceil(TextWidth(font, text, (float)px)) + 6, px + 6);
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) {
                Text(c, font, text, c.w * 0.5f + dx, c.h * 0.5f + dy, (float)px, kDark);
            }
        }
        Text(c, font, text, c.w * 0.5f, c.h * 0.5f, (float)px, kFace);
        return ToPicture(c, 0.0f);
    });
}

Canvas DrawItemCircle(int px) {
    Canvas c(px, px);
    const float r = px * 0.5f, line = std::max(0.6f, px * 0.014f);
    c.Fill(kDark, 0.52f, [&](float qx, float qy) { return std::hypot(qx - r, qy - r) - r + 1.0f; });
    c.Fill(kFace, 0.55f, [&](float qx, float qy) { return std::fabs(std::hypot(qx - r, qy - r) - r + 1.5f + line) - line; });
    return c;
}

// The see-through round slot an item sits in.
void DrawSlot(HudEditorElementID element, float x, float y, float size, int alpha) {
    const int px = Pixels(size, element);
    const std::filesystem::path file = PictureFile("Buttons/Item Circle", Family::Automatic);
    const Picture& picture =
        !file.empty() ? Cached("file:" + file.string() + ":" + FileStamp(file) + ":" + std::to_string(px),
                               [&] { return ToPicture(LoadPicture(file, px), 0.0f); })
                      : Cached("slot:" + std::to_string(px), [&] { return ToPicture(DrawItemCircle(px), 0.0f); });
    DrawPicture(element, { x, y, size, size }, picture, White(alpha));
}

// A dark band, fading out at the ends marked so, behind a label.
void DrawBand(HudEditorElementID element, Rect r, int alpha) {
    const int h = Pixels(r.h, element), w = std::clamp((int)std::lround(h * r.w / r.h), 2, 1000);
    const Picture& picture = Cached("band:" + std::to_string(w) + "x" + std::to_string(h), [&] {
        Canvas c(w, h);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                const float ex = std::min({ (x + 0.5f) / (w * 0.34f), (w - x - 0.5f) / (w * 0.34f), 1.0f });
                const float ey = std::min({ (y + 0.5f) / (h * 0.22f), (h - y - 0.5f) / (h * 0.22f), 1.0f });
                c.Blend(x, y, kDark, 0.62f * ex * ex * (3 - 2 * ex) * ey * ey * (3 - 2 * ey));
            }
        }
        return ToPicture(c, 0.0f);
    });
    DrawPicture(element, r, picture, White(alpha));
}

// One of the game's own 4-bit word pictures, in white.
void DrawWord(HudEditorElementID element, Rect r, TexturePtr word, int texW, int texH, int alpha) {
    if (word == nullptr || alpha <= 0) {
        return;
    }
    Gfx*& out = *sOut;
    gDPPipeSync(out++);
    gDPSetPrimColor(out++, 0, 0, 255, 255, 255, (u8)std::min(alpha, 255));
    gDPSetEnvColor(out++, 0, 0, 0, 0);
    gDPSetCombineLERP(out++, PRIMITIVE, ENVIRONMENT, TEXEL0, ENVIRONMENT, TEXEL0, 0, PRIMITIVE, 0, PRIMITIVE,
                      ENVIRONMENT, TEXEL0, ENVIRONMENT, TEXEL0, 0, PRIMITIVE, 0);
    gDPLoadTextureBlock_4b(out++, word, G_IM_FMT_IA, texW, texH, 0, G_TX_NOMIRROR | G_TX_WRAP,
                           G_TX_NOMIRROR | G_TX_WRAP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
    DrawLoaded(element, r, texW, texH);
}

// Back to what the game's own drawing expects after its buttons.
void RestoreState() {
    Gfx*& out = *sOut;
    gDPPipeSync(out++);
    gDPSetCombineMode(out++, G_CC_MODULATEIA_PRIM, G_CC_MODULATEIA_PRIM);
    gDPSetPrimColor(out++, 0, 0, 255, 255, 255, 255);
    gDPSetEnvColor(out++, 0, 0, 0, 0); // behind the ammo counts, whatever was drawn before
}

// The player's choice of badge size, 1 to 1.5.
float ButtonScale() {
    return 0.85f * std::clamp(CVarGetFloat(kButtonSize, 100.0f), 50.0f, 175.0f) / 100.0f;
}

bool DpadItems() {
    return CVarGetInteger("gEnhancements.Dpad.DpadEquips", 0) != 0;
}

// ---------------------------------------------------------------------------------------------
// Hearts.

constexpr float kHeartW = 16.2f, kHeartH = 12.5952f;

// Distance to the heart's outline, negative inside, in the outline's own units.
float HeartDistance(float x, float y) {
    static const std::vector<ImVec2> sOutline = [] {
        // Curves as start, two handles, end (the next one's start).
        constexpr ImVec2 kCurves[] = {
            { 8.1f, 12.5952f }, { 8.1f, 12.5952f }, { 0.0f, 6.04448f },     { 0.0f, 3.54376f },
            { 0.2981f, 1.7243f }, { 1.7243f, 0.2981f }, { 3.54375f, 0.0f }, { 5.68118f, -0.00273f },
            { 8.1f, 2.947f },   { 8.1f, 2.947f },   { 8.1f, 2.947f },       { 10.70682f, -0.00622f },
            { 12.65625f, 0.0f }, { 14.5977f, 0.0374f }, { 16.1626f, 1.6023f }, { 16.2f, 3.54376f },
            { 16.2f, 5.51f },   { 8.1f, 12.5952f }, { 8.1f, 12.5952f },
        };
        std::vector<ImVec2> points;
        for (size_t c = 0; c + 3 < std::size(kCurves); c += 3) {
            for (int i = 0; i < 12; i++) {
                const float t = i / 12.0f, u = 1.0f - t;
                const float w[4] = { u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t };
                ImVec2 p(0.0f, 0.0f);
                for (int k = 0; k < 4; k++) {
                    p.x += w[k] * kCurves[c + k].x;
                    p.y += w[k] * kCurves[c + k].y;
                }
                if (points.empty() || std::hypot(p.x - points.back().x, p.y - points.back().y) > 0.001f) {
                    points.push_back(p);
                }
            }
        }
        return points;
    }();
    float distance = 1000.0f;
    bool inside = false;
    for (size_t i = 0; i < sOutline.size(); i++) {
        const ImVec2 a = sOutline[i], b = sOutline[(i + 1) % sOutline.size()];
        distance = std::min(distance, Segment(x, y, a.x, a.y, b.x, b.y));
        if ((a.y > y) != (b.y > y) && x < a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y)) {
            inside = !inside;
        }
    }
    return inside ? -distance : distance;
}

enum class HeartPart { Empty, Full, Ring };

// `width` is the heart's own, without the edge round it.
Canvas DrawHeart(HeartPart part, int width) {
    const float unit = width / kHeartW;
    const int m = std::max(2, (int)std::lround(width * 0.09f));
    Canvas c(width + 2 * m, (int)std::ceil(kHeartH * unit) + 2 * m);
    auto at = [=](float grow) {
        return [=](float x, float y) { return HeartDistance((x - m) / unit, (y - m) / unit) * unit - grow; };
    };
    if (part == HeartPart::Empty) {
        c.Fill({ 0.0f, 0.0f, 0.0f }, 0.55f, at(0.0f));
    } else if (part == HeartPart::Full) {
        c.Fill({ 1.0f, 1.0f, 1.0f }, 1.0f, at(0.0f));
    } else {
        const float line = std::max(0.5f, width * 0.03f);
        auto edge = at(0.0f);
        c.Fill({ 1.0f, 1.0f, 1.0f }, 1.0f, [=](float x, float y) { return std::fabs(edge(x, y)) - line; });
    }
    return c;
}

// A heart part with `quarters` of it left: the left side first, down then up the right.
const Picture& HeartPicture(HeartPart part, int quarters, int width, bool& own) {
    const char* name = part == HeartPart::Empty ? "Hearts/Heart Empty" : "Hearts/Heart";
    const std::filesystem::path file = part == HeartPart::Ring ? std::filesystem::path() : PictureFile(name, Family::Automatic);
    const std::string key = std::to_string(quarters) + ":" + std::to_string(width);
    auto cut = [&](Canvas c) {
        for (int y = 0; y < c.h; y++) {
            for (int x = 0; x < c.w; x++) {
                const bool left = x < c.w / 2, top = y < (int)(c.h * 0.46f);
                const int quarter = left ? (top ? 1 : 2) : (top ? 4 : 3);
                if (quarter > quarters) {
                    std::fill_n(&c.px[((size_t)y * c.w + x) * 4], 4, 0.0f);
                }
            }
        }
        return ToPicture(c, 0.0f);
    };
    if (!file.empty()) {
        const int height = DrawHeart(HeartPart::Ring, width).h;
        const Picture& picture = Cached("file:" + file.string() + ":" + FileStamp(file) + ":" + key,
                                        [&] { return cut(LoadPicture(file, height)); });
        if (picture.w > 0) {
            own = true;
            return picture;
        }
    }
    own = false;
    return Cached("heart" + std::to_string((int)part) + ":" + key, [&] { return cut(DrawHeart(part, width)); });
}

// ---------------------------------------------------------------------------------------------
// Button icons inside dialogue.

// The symbol for a text box's button character (0xB0 A, B, C, L, R, Z, C-Up, C-Down, C-Left, C-Right;
// 0xBB the control stick).
Symbol TextSymbol(u8 character, const Device& device) {
    if (character == 0xBB) {
        return MoveSymbol(device);
    }
    constexpr uint16_t kButtons[] = { BTN_A, BTN_B, 0, BTN_L, BTN_R, BTN_Z, BTN_CUP, BTN_CDOWN, BTN_CLEFT, BTN_CRIGHT };
    if (character < 0xB0 || character - 0xB0 >= (int)std::size(kButtons)) {
        return {};
    }
    if (character != 0xB2) {
        return SymbolFor(kButtons[character - 0xB0], device);
    }
    // "C" means any of the three item buttons: one stick or D-pad can stand for them all.
    const Symbol left = SymbolFor(BTN_CLEFT, device);
    for (uint16_t button : { BTN_CDOWN, BTN_CRIGHT }) {
        const Symbol other = SymbolFor(button, device);
        if (other.kind != left.kind || other.text != left.text) {
            return {};
        }
    }
    return WithoutDirection(left);
}

// How tall an icon's face is in a letter cell, leaving room for a stick's pointer.
float TextFace(const Symbol& symbol, float cell) {
    return cell * (HasPointer(symbol) ? 0.74f : 0.92f);
}

// ---------------------------------------------------------------------------------------------
// PNGs without a compression library: the pixels are stored as they are.

void Put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back((uint8_t)(v >> shift));
    }
}

void Chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
    Put32(out, (uint32_t)data.size());
    const size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = start; i < out.size(); i++) {
        crc ^= out[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
        }
    }
    Put32(out, ~crc);
}

bool SavePng(const std::filesystem::path& path, int w, int h, const std::vector<uint8_t>& rgba) {
    std::vector<uint8_t> rows;
    for (int y = 0; y < h; y++) {
        rows.push_back(0); // no filter
        rows.insert(rows.end(), rgba.begin() + (size_t)y * w * 4, rgba.begin() + (size_t)(y + 1) * w * 4);
    }
    std::vector<uint8_t> header;
    Put32(header, (uint32_t)w);
    Put32(header, (uint32_t)h);
    header.insert(header.end(), { 8, 6, 0, 0, 0 });
    uLongf size = compressBound((uLong)rows.size());
    std::vector<uint8_t> data(size);
    if (compress2(data.data(), &size, rows.data(), (uLong)rows.size(), Z_DEFAULT_COMPRESSION) != Z_OK) {
        return false;
    }
    data.resize(size);
    std::vector<uint8_t> out = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    Chunk(out, "IHDR", header);
    Chunk(out, "IDAT", data);
    Chunk(out, "IEND", {});
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(out.data()), (std::streamsize)out.size());
    return file.good();
}

} // namespace

namespace HudButtons {

void Originals(const std::function<void(const std::string&, const HudPictures::Image&)>& write) {
    const std::vector<std::string> pad = { "A",  "B",  "X",  "Y",  "LB",   "RB",
                                           "LT", "RT", "LS", "RS", "View", ICON_FA_BARS };
    const std::vector<std::string> arrows = { ICON_FA_ARROW_UP, ICON_FA_ARROW_DOWN, ICON_FA_ARROW_LEFT,
                                              ICON_FA_ARROW_RIGHT };
    const std::vector<std::string> keys = { "X",     "C",  "V",    "Z",    "E",     "R",         "Space",      "Return",
                                            "Shift", "Up", "Down", "Left", "Right", "MouseLeft", "MouseRight", "MouseMiddle" };
    constexpr int kFacePixels = 256;
    auto add = [&](const std::string& name, const Canvas& c) { write(name, { c.w, c.h, c.Bytes() }); };
    for (Family family : { Family::Xbox, Family::PlayStation, Family::Nintendo, Family::Keyboard }) {
        std::vector<Symbol> symbols;
        if (family == Family::Keyboard) {
            for (const auto& key : keys) {
                symbols.push_back(KeySymbol(key));
            }
        } else {
            Device device;
            device.family = family;
            for (const auto& name : pad) {
                symbols.push_back(PadSymbol(name, device));
            }
            for (const char* whole : { "D-Pad", "Left Stick", "Right Stick" }) {
                symbols.push_back(PadSymbol(whole, device));
            }
            for (const char* base : { "D-Pad ", "Left Stick ", "Right Stick " }) {
                for (const auto& arrow : arrows) {
                    symbols.push_back(PadSymbol(base + arrow, device));
                }
            }
        }
        for (const Symbol& symbol : symbols) {
            add("Buttons/" + std::string(kFamilyNames[(int)family]) + "/" + symbol.name, DrawSymbol(symbol, kFacePixels));
        }
    }
    add("Buttons/Item Circle", DrawItemCircle(kFacePixels));
    add("Hearts/Heart", DrawHeart(HeartPart::Full, kFacePixels));
    add("Hearts/Heart Empty", DrawHeart(HeartPart::Empty, kFacePixels));
}

bool SavePicture(const std::filesystem::path& path, int w, int h, const std::vector<uint8_t>& rgba) {
    return SavePng(path, w, h, rgba);
}

static ImTextureID GuiPicture(const Picture& picture);

bool TextPicture(u8 character, float cell, ImTextureID& texture, ImVec2& size) {
    if (!ArtistHubHud_On()) {
        return false;
    }
    const Device device = CurrentDevice();
    const Symbol symbol = TextSymbol(character, device);
    if (symbol.kind == Kind::None) {
        return false;
    }
    const float tall = TextFace(symbol, cell);
    const int face = Pixels(tall, HUD_EDITOR_ELEMENT_NONE);
    const Picture& picture = BadgePicture(symbol, device.family, face);
    texture = GuiPicture(picture);
    size = ImVec2(picture.w * tall / face, picture.h * tall / face);
    return texture != 0;
}

// A picture as a texture for the menu's own drawing.
static ImTextureID GuiPicture(const Picture& picture) {
    auto gui = std::dynamic_pointer_cast<Fast::Fast3dGui>(Ship::Context::GetRawInstance()->GetWindow()->GetGui());
    if (gui == nullptr) {
        return 0;
    }
    // Pictures keep their address for good, so it names the texture.
    const std::string name = "ArtistHub.Button." + std::to_string(reinterpret_cast<uintptr_t>(&picture));
    static std::set<std::string> sUploaded;
    if (sUploaded.insert(name).second) {
        gui->LoadTextureFromRgba(name, picture.rgba.data(), picture.w, picture.h);
    }
    return gui->GetTextureByName(name);
}

std::vector<SymbolGroup> Symbols() {
    std::vector<SymbolGroup> groups;
    for (const Choice& choice : SymbolChoices()) {
        if (choice.group != nullptr) {
            groups.push_back({ choice.group, {} });
        }
        groups.back().names.push_back(choice.symbol.name);
    }
    return groups;
}

std::string SymbolCVar(const std::string& place) {
    return OwnCVar(place, "Symbol");
}

std::string TextCVar(const std::string& place) {
    return OwnCVar(place, "Text");
}

static ImTextureID MenuBadge(const Symbol& symbol, Family family, int face, ImVec2& size) {
    const Picture& picture = BadgePicture(symbol, family, std::max(face, 6));
    size = ImVec2((float)picture.w, (float)picture.h);
    return GuiPicture(picture);
}

ImTextureID SymbolPicture(const std::string& name, int face, ImVec2& size) {
    for (const Choice& choice : SymbolChoices()) {
        if (choice.symbol.name == name) {
            return MenuBadge(choice.symbol, Family::Automatic, face, size);
        }
    }
    return 0;
}

// The controller to show: the one in use, or the first that's plugged in, with the symbols the player chose.
static Device MenuPad(SDL_GameController*& pad, int port = 0) {
    auto pads = Ship::Context::GetRawInstance()
                    ->GetControlDeck()
                    ->GetConnectedPhysicalDeviceManager()
                    ->GetConnectedSDLGamepadsForPort(port);
    pad = nullptr;
    for (auto& [id, one] : pads) {
        if (pad == nullptr || PadInUse(one)) {
            pad = one;
        }
    }
    Device device;
    device.family = Family::Xbox;
    if (pad != nullptr) {
        device.family = PadFamily(pad, device);
    }
    const int choice = std::clamp(CVarGetInteger(kSymbols, 0), 0, kCustom);
    const Family chosen = (Family)choice;
    if (choice == kCustom) {
        device.custom = true;
    } else if (chosen != Family::Automatic && chosen != Family::Keyboard && chosen != device.family) {
        device = {};
        device.family = chosen;
    }
    return device;
}

bool HasPad(int port) {
    SDL_GameController* pad;
    MenuPad(pad, port);
    return pad != nullptr;
}

std::string PadDrawing(int port) {
    SDL_GameController* pad;
    const Device device = MenuPad(pad, port);
    if (pad == nullptr) {
        return "";
    }
    const char* said = SDL_GameControllerName(pad);
    const std::string name = said != nullptr ? said : "";
    const bool nintendo = SDL_GameControllerGetVendor(pad) == 0x057e;
    const int product = SDL_GameControllerGetProduct(pad);
    if ((nintendo && product == 0x2019) || name.find("N64") != std::string::npos ||
        name.find("Nintendo 64") != std::string::npos) {
        return "N64";
    }
    if (nintendo && product == 0x200e) {
        return "JoyConGrip";
    }
    Device real;
    const SDL_GameControllerType type = SDL_GameControllerGetType(pad);
    if (PadFamily(pad, real) != device.family) { // the player said it's another kind
        return device.family == Family::PlayStation ? "PS4" : device.family == Family::Nintendo ? "SwitchPro" : "Xbox";
    }
    switch (type) {
        case SDL_CONTROLLER_TYPE_XBOX360:
        case SDL_CONTROLLER_TYPE_XBOXONE:
            return "Xbox";
        case SDL_CONTROLLER_TYPE_PS3:
            return "PS3";
        case SDL_CONTROLLER_TYPE_PS4:
            return "PS4";
        case SDL_CONTROLLER_TYPE_PS5:
            return "PS5";
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
            return "SwitchPro";
#if SDL_VERSION_ATLEAST(2, 24, 0)
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
            return "JoyConLeft";
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
            return "JoyConRight";
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
            return "JoyCons";
#endif
        default:
            return "Generic";
    }
}

// Every input mapped to one thing in the game, as (it's on a controller, the engine's name for it).
static std::vector<std::pair<bool, std::string>> InputsFor(uint32_t button, int port) {
    std::vector<std::pair<bool, std::string>> out;
    auto controller = Ship::Context::GetRawInstance()->GetControlDeck()->GetControllerByPort(port);
    if (controller == nullptr) {
        return out;
    }
    auto add = [&](const auto& mappings) {
        for (const auto& [id, mapping] : mappings) {
            if (mapping != nullptr && !mapping->GetPhysicalInputName().empty()) {
                out.push_back({ mapping->GetPhysicalDeviceType() == Ship::PhysicalDeviceType::SDLGamepad,
                                mapping->GetPhysicalInputName() });
            }
        }
    };
    if (button == kStickInput) {
        for (const auto& [direction, mappings] : controller->GetLeftStick()->GetAllAxisDirectionMappings()) {
            add(mappings);
        }
    } else if (auto n64 = FindButton(controller, button)) {
        add(n64->GetAllButtonMappings());
    }
    return out;
}

std::vector<std::string> PlacesFor(uint32_t button, int port) {
    SDL_GameController* pad;
    const Device device = MenuPad(pad, port);
    std::vector<std::string> out;
    for (const auto& [onPad, name] : InputsFor(button, port)) {
        const std::string place = onPad ? PlaceOf(name, device) : "";
        if (!place.empty() && std::find(out.begin(), out.end(), place) == out.end()) {
            out.push_back(place);
        }
    }
    return out;
}

ImTextureID InputPicture(uint32_t button, int port, bool keys, int face, ImVec2& size) {
    SDL_GameController* pad;
    Device device = MenuPad(pad, port);
    auto controller = Ship::Context::GetRawInstance()->GetControlDeck()->GetControllerByPort(port);
    if (controller == nullptr) {
        return 0;
    }
    if (keys) {
        device = {}; // a keyboard
    }
    Symbol symbol;
    if (button == kStickInput) {
        const auto& all = controller->GetLeftStick()->GetAllAxisDirectionMappings();
        std::string letters;
        for (const auto direction : { Ship::UP, Ship::LEFT, Ship::DOWN, Ship::RIGHT }) {
            auto it = all.find(direction);
            const Symbol one = it == all.end() ? Symbol{} : BestSymbol(it->second, device);
            symbol = symbol.kind == Kind::None ? one : symbol;
            letters += one.kind == Kind::Key && one.text.size() == 1 ? one.text : "";
        }
        symbol = letters.size() == 4 ? Letters(Kind::Key, letters) : WithoutDirection(symbol);
    } else if (auto n64 = FindButton(controller, button)) {
        symbol = BestSymbol(n64->GetAllButtonMappings(), device);
    }
    return symbol.kind == Kind::None ? 0 : MenuBadge(symbol, device.family, face, size);
}

// The engine's name for the input in a place.
static std::string InputAt(const std::string& place, const Device& device) {
    static const std::map<std::string, std::string> sNames = {
        { "Menu", ICON_FA_BARS },
        { "LeftStick", "Left Stick" },
        { "RightStick", "Right Stick" },
        { "Dpad", "D-Pad" },
        { "DpadUp", "D-Pad " ICON_FA_ARROW_UP },
        { "DpadDown", "D-Pad " ICON_FA_ARROW_DOWN },
        { "DpadLeft", "D-Pad " ICON_FA_ARROW_LEFT },
        { "DpadRight", "D-Pad " ICON_FA_ARROW_RIGHT },
    };
    if (auto it = sNames.find(place); it != sNames.end()) {
        return it->second;
    }
    return PlaceOf(place, device); // swapping twice changes nothing
}

ImTextureID PlacePicture(const std::string& place, int face, ImVec2& size) {
    SDL_GameController* pad;
    const Device device = MenuPad(pad);
    return MenuBadge(PadSymbol(InputAt(place, device), device), device.family, face, size);
}

bool IsHeld(const std::string& place, int port) {
    SDL_GameController* pad;
    const Device device = MenuPad(pad, port);
    if (pad == nullptr) {
        return false;
    }
    const std::string name = InputAt(place, device);
    static const std::map<std::string, SDL_GameControllerButton> sButtons = {
        { "A", SDL_CONTROLLER_BUTTON_A },
        { "B", SDL_CONTROLLER_BUTTON_B },
        { "X", SDL_CONTROLLER_BUTTON_X },
        { "Y", SDL_CONTROLLER_BUTTON_Y },
        { "LB", SDL_CONTROLLER_BUTTON_LEFTSHOULDER },
        { "RB", SDL_CONTROLLER_BUTTON_RIGHTSHOULDER },
        { "LS", SDL_CONTROLLER_BUTTON_LEFTSTICK },
        { "RS", SDL_CONTROLLER_BUTTON_RIGHTSTICK },
        { "View", SDL_CONTROLLER_BUTTON_BACK },
        { ICON_FA_BARS, SDL_CONTROLLER_BUTTON_START },
        { "D-Pad " ICON_FA_ARROW_UP, SDL_CONTROLLER_BUTTON_DPAD_UP },
        { "D-Pad " ICON_FA_ARROW_DOWN, SDL_CONTROLLER_BUTTON_DPAD_DOWN },
        { "D-Pad " ICON_FA_ARROW_LEFT, SDL_CONTROLLER_BUTTON_DPAD_LEFT },
        { "D-Pad " ICON_FA_ARROW_RIGHT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT },
    };
    if (name == "D-Pad") {
        return IsHeld("DpadUp", port) || IsHeld("DpadDown", port) || IsHeld("DpadLeft", port) || IsHeld("DpadRight", port);
    }
    if (auto it = sButtons.find(name); it != sButtons.end()) {
        return SDL_GameControllerGetButton(pad, it->second) != 0;
    }
    auto pushed = [&](SDL_GameControllerAxis axis) { return std::abs((int)SDL_GameControllerGetAxis(pad, axis)) > 16000; };
    return name == "LT"           ? pushed(SDL_CONTROLLER_AXIS_TRIGGERLEFT)
           : name == "RT"         ? pushed(SDL_CONTROLLER_AXIS_TRIGGERRIGHT)
           : name == "Left Stick" ? pushed(SDL_CONTROLLER_AXIS_LEFTX) || pushed(SDL_CONTROLLER_AXIS_LEFTY)
                                  : pushed(SDL_CONTROLLER_AXIS_RIGHTX) || pushed(SDL_CONTROLLER_AXIS_RIGHTY);
}

} // namespace HudButtons

extern "C" int ArtistHubHud_On(void) {
    return CVarGetInteger(kOn, 0);
}

// Modern Controls' D-pad, as in the remake: the mask above, the ocarina left, Tatl right, nothing below yet. Right,
// left, down, up, as the game numbers them.
enum class DpadShows { Slot, Tatl, Nothing };
constexpr DpadShows kModernDpad[4] = { DpadShows::Tatl, DpadShows::Slot, DpadShows::Nothing, DpadShows::Slot };

float Ellipse(float x, float y, float cx, float cy, float rx, float ry) {
    const float dx = (x - cx) / rx, dy = (y - cy) / ry;
    return (std::sqrt(dx * dx + dy * dy) - 1.0f) * std::min(rx, ry);
}

// Tatl beside the D-pad: the player's picture "Other/Tatl" from the HUD folder when there is one (white, drawn
// see-through), or a simple one drawn in code. Brighter while she has something to say.
constexpr float kTatlOpacity = 0.6f, kTatlCallingOpacity = 0.95f;

const Picture& TatlPicture(int px) {
    const std::filesystem::path file = HudPictures::Find("Other/Tatl");
    if (!file.empty()) {
        const Picture& own = Cached("tatlfile:" + file.string() + ":" + FileStamp(file) + ":" + std::to_string(px),
                                    [&] { return ToPicture(LoadPicture(file, px), 0.0f); });
        if (own.w != 0) {
            return own;
        }
    }
    return Cached("tatl:" + std::to_string(px), [&] {
        Canvas c(px, px);
        const float m = px * 0.5f, wingX = px * 0.22f, wingY = px * 0.1f;
        c.Fill(kFace, 0.55f, [=](float x, float y) {
            return std::min(Ellipse(x, y, m - wingX, m - wingY, px * 0.2f, px * 0.13f),
                            Ellipse(x, y, m + wingX, m - wingY, px * 0.2f, px * 0.13f));
        });
        c.Fill(kFace, 1.0f, [=](float x, float y) { return std::hypot(x - m, y - m - px * 0.06f) - px * 0.15f; });
        return ToPicture(c, 0.0f);
    });
}

void DrawTatlMark(float x, float y, float size, bool calling, int alpha) {
    const Picture& fairy = TatlPicture(Pixels(size, HUD_EDITOR_ELEMENT_D_PAD));
    const float w = size * fairy.w / std::max(fairy.h, 1); // the picture keeps its shape
    const float opacity = calling ? kTatlCallingOpacity : kTatlOpacity;
    DrawPicture(HUD_EDITOR_ELEMENT_D_PAD, { x - w * 0.5f, y - size * 0.5f, w, size }, fairy,
                White((int)(alpha * opacity)));
}

extern "C" void ArtistHubHud_DrawSlots(PlayState* play, int tatlAlpha, TexturePtr tatlLabel) {
    InterfaceContext* interfaceCtx = &play->interfaceCtx;
    const Device device = CurrentDevice();
    const float scale = ButtonScale();
    sOut = &play->state.gfxCtx->overlay.p;

    // While paused, B holds a word instead of an item.
    if (interfaceCtx->bButtonInterfaceDoActionActive) {
        DrawBand(HUD_EDITOR_ELEMENT_B, { 154, 21, 56, 18 }, interfaceCtx->bAlpha);
    } else {
        DrawSlot(HUD_EDITOR_ELEMENT_B, 167, 17, 29, interfaceCtx->bAlpha);
    }
    DrawSlot(HUD_EDITOR_ELEMENT_C_LEFT, 227, 18, 27, interfaceCtx->cLeftAlpha);
    DrawSlot(HUD_EDITOR_ELEMENT_C_DOWN, 249, 34, 27, interfaceCtx->cDownAlpha);
    DrawSlot(HUD_EDITOR_ELEMENT_C_RIGHT, 271, 18, 27, interfaceCtx->cRightAlpha);
    if (DpadItems()) {
        // Right, left, down, up.
        const auto& dpad = interfaceCtx->shipInterface.dpad;
        const s16 alphas[4] = { dpad.dRightAlpha, dpad.dLeftAlpha, dpad.dDownAlpha, dpad.dUpAlpha };
        constexpr float kX[4] = { 295, 263, 279, 279 }, kY[4] = { 63, 63, 79, 47 };
        const bool modern = ModernControls_On();
        for (int i = 0; i < 4; i++) {
            switch (modern ? kModernDpad[i] : DpadShows::Slot) {
                case DpadShows::Slot:
                    DrawSlot(HUD_EDITOR_ELEMENT_D_PAD, kX[i] - 1, kY[i] - 1, 18, alphas[i]);
                    break;
                case DpadShows::Tatl:
                    DrawTatlMark(kX[i] + 8, kY[i] + 8, 14, tatlAlpha > 0, alphas[1]);
                    break;
                case DpadShows::Nothing:
                    break;
            }
        }
    }

    if (tatlAlpha > 0 && !ModernControls_On()) {
        // Beside the word while it fits there; larger badges would cover C-Left's, so they go below it,
        // in the gap between the items.
        const bool below = scale > 1.1f;
        const float wordX = below ? 247.0f : 252.0f, wordY = below ? 0.0f : 4.0f;
        DrawBand(HUD_EDITOR_ELEMENT_C_UP, { 232, wordY, 62, 12 }, tatlAlpha);
        DrawWord(HUD_EDITOR_ELEMENT_C_UP, { wordX, wordY, 32, 12 }, tatlLabel, 32, 12, tatlAlpha);
        DrawBadge(HUD_EDITOR_ELEMENT_C_UP, SymbolFor(BTN_CUP, device), device.family, below ? 262.5f : 254,
                  below ? 24 : 10, 11 * scale, below ? Anchor::Centre : Anchor::Right, BadgeColour(nullptr, tatlAlpha));
    }
    RestoreState();
}

// Modern Controls' item slot, as in the remake: the button that turns the carousel above it, with a square for each
// item either side of the chosen one (up to kCarouselSquares), and the button that uses the item below it.
// Positions are from the C-Left slot's default place, which the slot is moved from like everything here.
constexpr int kCarouselSquares = 2;
constexpr float kSlotCentreX = 240.5f, kSlotCentreY = 31.5f; // C-Left's slot (DrawSlots)
constexpr float kTurnBadgeY = -19.0f, kUseBadgeY = 19.0f;    // from the slot's centre
constexpr float kSquareSize = 3.0f, kSquareGap = 5.0f;

void DrawCarouselMarks(PlayState* play, const Device& device, float scale) {
    const int alpha = play->interfaceCtx.cLeftAlpha;
    const float size = 11.0f * scale, x = kSlotCentreX, y = kSlotCentreY;
    DrawBadge(HUD_EDITOR_ELEMENT_C_LEFT, PadSymbol(ModernControls::TurnInput(), device), device.family, x, y + kTurnBadgeY, size,
              Anchor::Centre, White(alpha));
    DrawBadge(HUD_EDITOR_ELEMENT_C_LEFT, SymbolFor(BTN_CLEFT, device), device.family, x, y + kUseBadgeY, size,
              Anchor::Centre, White(alpha));
    s32 index = 0, count = 0;
    QuickItems_Position(&index, &count);
    if (index < 0) {
        return;
    }
    const int before = std::min(index, kCarouselSquares), after = std::min(count - 1 - index, kCarouselSquares);
    const float reach = size * 0.9f; // from the badge's centre to the first square
    for (int i = 1; i <= std::max(before, after); i++) {
        const float away = reach + (i - 1) * kSquareGap * scale;
        for (int side : { -1, 1 }) {
            if ((side < 0 ? before : after) >= i) {
                const float sx = x + side * away, sy = y + kTurnBadgeY, sq = kSquareSize * scale;
                DrawSlot(HUD_EDITOR_ELEMENT_C_LEFT, sx - sq * 0.5f, sy - sq * 0.5f, sq, alpha / 2);
            }
        }
    }
}

// ---- The pause screen's prompts: one row across the top, each button the same size with its word beside it ----------

struct Prompt {
    Symbol symbol;
    TexturePtr word; // one of the game's 48x16 word pictures
    const char* colour; // the button's cosmetic
    int alpha;
};

constexpr float kPromptY = 29.5f;        // the row's middle, above the pause screen's headings
constexpr float kPromptBadge = 12.0f;    // every button's size
constexpr float kPromptWordWidth = 36.0f, kPromptWordHeight = 13.0f;
constexpr float kPromptGap = 2.0f;       // between a button and its word
constexpr float kPromptSpacing = 6.0f;   // between one prompt and the next
constexpr float kPromptCentreX = 146.0f; // left of the middle, clear of the item slot's badge top right

std::vector<Prompt> PausePrompts(PlayState* play, const Device& device) {
    InterfaceContext* interfaceCtx = &play->interfaceCtx;
    std::vector<Prompt> prompts;
    prompts.push_back({ SymbolFor(BTN_START, device), interfaceCtx->doActionSegment[DO_ACTION_SEG_START].mainTex,
                        COSMETIC_ID("Buttons.Start"), interfaceCtx->startAlpha });
    if (interfaceCtx->bButtonInterfaceDoActionActive) {
        prompts.push_back({ SymbolFor(BTN_B, device), interfaceCtx->doActionSegment[DO_ACTION_SEG_B].mainTex,
                            COSMETIC_ID("Buttons.B"), interfaceCtx->bAlpha });
    }
    if (interfaceCtx->aButtonDoAction != DO_ACTION_NONE) {
        const bool main = interfaceCtx->aButtonState <= A_BTN_STATE_CHANGE_1_UNPAUSED ||
                          interfaceCtx->aButtonState == A_BTN_STATE_CHANGE_1_PAUSED;
        const auto& words = interfaceCtx->doActionSegment[DO_ACTION_SEG_A];
        prompts.push_back({ SymbolFor(BTN_A, device), main ? words.mainTex : words.subTex, COSMETIC_ID("Buttons.A"),
                            interfaceCtx->aAlpha });
    }
    return prompts;
}

void DrawPausePrompts(PlayState* play, const Device& device) {
    const std::vector<Prompt> prompts = PausePrompts(play, device);
    const float scale = ButtonScale(), badge = kPromptBadge * scale;
    const float one = badge + kPromptGap + kPromptWordWidth;
    const float total = one * prompts.size() + kPromptSpacing * (prompts.size() - 1);
    float x = kPromptCentreX - total * 0.5f;
    for (const Prompt& p : prompts) {
        const float wordX = x + badge + kPromptGap, wordY = kPromptY - kPromptWordHeight * 0.5f;
        DrawBand(HUD_EDITOR_ELEMENT_START, { x - 4, wordY, one + 8, kPromptWordHeight }, p.alpha);
        DrawWord(HUD_EDITOR_ELEMENT_START, { wordX, wordY, kPromptWordWidth, kPromptWordHeight }, p.word,
                 DO_ACTION_TEX_WIDTH, DO_ACTION_TEX_HEIGHT, p.alpha);
        DrawBadge(HUD_EDITOR_ELEMENT_START, p.symbol, device.family, x + badge * 0.5f, kPromptY, badge, Anchor::Centre,
                  BadgeColour(p.colour, p.alpha));
        x += one + kPromptSpacing;
    }
}

extern "C" int ArtistHubHud_DrawsPausePrompts(PlayState* play) {
    return ArtistHubHud_On() && IS_PAUSED(&play->pauseCtx) && !IS_PAUSE_STATE_GAMEOVER(&play->pauseCtx);
}

extern "C" void ArtistHubHud_DrawBadges(PlayState* play) {
    InterfaceContext* interfaceCtx = &play->interfaceCtx;
    const Device device = CurrentDevice();
    const float scale = ButtonScale(), size = 11.0f * scale;
    sOut = &play->state.gfxCtx->overlay.p;

    Gfx_SetupDL39_Overlay(play->state.gfxCtx);

    if (ArtistHubHud_DrawsPausePrompts(play)) {
        DrawPausePrompts(play, device);
    } else {
        DrawBadge(HUD_EDITOR_ELEMENT_B, SymbolFor(BTN_B, device), device.family, 172, 18, size, Anchor::Centre,
                  BadgeColour(COSMETIC_ID("Buttons.B"), interfaceCtx->bAlpha));
    }
    if (ModernControls_On() && !IS_PAUSED(&play->pauseCtx)) {
        DrawCarouselMarks(play, device, scale);
    } else if (!ModernControls_On() || !ModernControls::InputFor(BTN_CLEFT).empty()) {
        // With Modern Controls the item button only has a symbol on the pause pages that equip to it.
        DrawBadge(HUD_EDITOR_ELEMENT_C_LEFT, SymbolFor(BTN_CLEFT, device), device.family, 233, 19, size,
                  Anchor::Centre, BadgeColour(COSMETIC_ID("Buttons.CLeft"), interfaceCtx->cLeftAlpha));
    }
    DrawBadge(HUD_EDITOR_ELEMENT_C_RIGHT, SymbolFor(BTN_CRIGHT, device), device.family, 292, 19, size,
              Anchor::Centre, BadgeColour(COSMETIC_ID("Buttons.CRight"), interfaceCtx->cRightAlpha));
    DrawBadge(HUD_EDITOR_ELEMENT_C_DOWN, SymbolFor(BTN_CDOWN, device), device.family, 270, 60, size,
              Anchor::Centre, BadgeColour(COSMETIC_ID("Buttons.CDown"), interfaceCtx->cDownAlpha));


    if (DpadItems()) {
        const auto& dpad = interfaceCtx->shipInterface.dpad;
        const s16 alphas[4] = { dpad.dRightAlpha, dpad.dLeftAlpha, dpad.dDownAlpha, dpad.dUpAlpha };
        constexpr uint16_t kButtons[4] = { BTN_DRIGHT, BTN_DLEFT, BTN_DDOWN, BTN_DUP };
        constexpr float kX[4] = { 312, 262, 287, 287 }, kY[4] = { 71, 71, 97, 46 };
        // The four slots already stand like a D-pad: one badge in the middle says so. Badges per
        // slot only when they're mapped to something else.
        bool allDpad = true;
        Symbol symbols[4];
        for (int i = 0; i < 4; i++) {
            symbols[i] = SymbolFor(kButtons[i], device);
            allDpad = allDpad && symbols[i].kind == Kind::DPad;
        }
        if (allDpad || ModernControls_On()) { // Modern Controls: one symbol in the middle, as in the remake
            const int alpha = std::max({ alphas[0], alphas[1], alphas[2], alphas[3] });
            DrawBadge(HUD_EDITOR_ELEMENT_D_PAD, Shape(Kind::DPad, "D-Pad"), device.family, 287, 71, size,
                      Anchor::Centre, BadgeColour(COSMETIC_ID("Buttons.DPad"), alpha));
        } else {
            for (int i = 0; i < 4; i++) {
                DrawBadge(HUD_EDITOR_ELEMENT_D_PAD, symbols[i], device.family, kX[i], kY[i], 8 * scale, Anchor::Centre,
                          BadgeColour(COSMETIC_ID("Buttons.DPad"), alphas[i]));
            }
        }
    }

    // The A button, with what it does now beneath. The word fades as the game's button would flip. In the pause screen
    // it is in the row of prompts instead (DrawPausePrompts).
    const bool idle = interfaceCtx->aButtonDoAction == DO_ACTION_NONE;
    const int aAlpha = interfaceCtx->aAlpha;
    const float face = 17 * scale, word = face * 0.5f + 2.5f;
    const float y = 31;
    const bool inPrompts = ArtistHubHud_DrawsPausePrompts(play);
    if (!idle && !inPrompts) {
        const bool main = interfaceCtx->aButtonState <= A_BTN_STATE_CHANGE_1_UNPAUSED ||
                          interfaceCtx->aButtonState == A_BTN_STATE_CHANGE_1_PAUSED;
        const auto& words = interfaceCtx->doActionSegment[DO_ACTION_SEG_A];
        const int wordAlpha = (int)(aAlpha * std::fabs(std::cos(interfaceCtx->aButtonRoll / 10000.0f)));
        const void* gameWord = main ? words.mainTex : words.subTex;
        // Beside "Dash" the word is written in the same font, so the two match.
        const bool besideDash = ModernControls::JumpSwimsFast() && !IS_PAUSED(&play->pauseCtx);
        DrawBand(HUD_EDITOR_ELEMENT_A, { 184, y + word, 56, 14 }, wordAlpha);
        DrawWord(HUD_EDITOR_ELEMENT_A, { 191, y + word, 42, 14 },
                 (TexturePtr)(besideDash ? PauseTitles_RedrawnActionWord(gameWord) : gameWord), DO_ACTION_TEX_WIDTH,
                 DO_ACTION_TEX_HEIGHT, wordAlpha);
    }
    // With Modern Controls the button shows only while it has something to do.
    if (!inPrompts && (!idle || !ModernControls_On() || IS_PAUSED(&play->pauseCtx))) {
        DrawBadge(HUD_EDITOR_ELEMENT_A, SymbolFor(BTN_A, device), device.family, 212, y, face, Anchor::Centre,
                  BadgeColour(COSMETIC_ID("Buttons.A"), aAlpha));
    }

    // The jump button, left of A, while it swims fast: "Dash" beneath it, like A's words.
    if (ModernControls::JumpSwimsFast() && !IS_PAUSED(&play->pauseCtx)) {
        constexpr float kDashX = 174; // close beside A, so the two words read as a pair
        constexpr const char* kLikeWord = "__OTR__do_action_static/gDoActionDiveENGTex"; // sizes an HD texture pack's word
        DrawBand(HUD_EDITOR_ELEMENT_A, { kDashX - 22, y + word, 44, 14 }, aAlpha); // its faded end overlaps A's
        DrawWord(HUD_EDITOR_ELEMENT_A, { kDashX - 21, y + word, 42, 14 },
                 (TexturePtr)PauseTitles_ActionWord("Dash", kLikeWord),
                 DO_ACTION_TEX_WIDTH, DO_ACTION_TEX_HEIGHT, aAlpha);
        DrawBadge(HUD_EDITOR_ELEMENT_A, SymbolFor(BTN_CUSTOM_JUMP, device), device.family, kDashX, y, face,
                  Anchor::Centre, BadgeColour(COSMETIC_ID("Buttons.A"), aAlpha));
    }

    Gfx_SetupDL42_Overlay(play->state.gfxCtx);
    RestoreState();
}

extern "C" int ArtistHubHud_DrawTextButton(Gfx** gfxP, u8 character, f32 x, f32 y, f32 cell, f32 advance, u8 alpha) {
    if (!ArtistHubHud_On()) {
        return 0;
    }
    const Device device = CurrentDevice();
    const Symbol symbol = TextSymbol(character, device);
    if (symbol.kind == Kind::None) {
        return 0;
    }
    float size = TextFace(symbol, cell);
    const Picture& picture = BadgePicture(symbol, device.family, Pixels(size, HUD_EDITOR_ELEMENT_NONE));
    const float width = size * (picture.w - 2 * picture.margin) / (picture.h - 2 * picture.margin);
    if (width > advance) { // the words around it stay where the game puts them
        size *= advance / width;
    }
    sOut = gfxP;
    DrawBadge(HUD_EDITOR_ELEMENT_NONE, symbol, device.family, x + advance * 0.5f, y + cell * 0.5f, size, Anchor::Centre,
              White(alpha));
    gDPPipeSync((*gfxP)++);
    return 1;
}

extern "C" int ArtistHubHud_DrawPauseTab(PlayState* play, int right, const Vtx* corners) {
    if (!ArtistHubHud_On()) {
        return 0;
    }
    const Device device = CurrentDevice();
    const Symbol symbol = SymbolFor(right ? BTN_R : BTN_Z, device);
    if (symbol.kind == Kind::None) {
        return 0;
    }
    // The tab grows while the cursor is on it; so does the badge.
    const float tabW = corners[1].v.ob[0] - corners[0].v.ob[0];
    const float size = tabW * 0.72f * ButtonScale();
    // In the middle of the cursor's four circles, which isn't quite the middle of the tab.
    const float cx = (corners[0].v.ob[0] + corners[1].v.ob[0]) * 0.5f + (right ? -3.4f : 1.0f);
    const float cy = (corners[0].v.ob[1] + corners[2].v.ob[1]) * 0.5f + 5.3f;
    const int face = Pixels(size, HUD_EDITOR_ELEMENT_NONE);
    const Picture& badge = BadgePicture(symbol, device.family, face);
    const Picture& arrow = Cached(std::string(right ? "next:" : "back:") + std::to_string(face), [&] {
        Canvas c(face, face);
        const float middle = face * 0.5f;
        c.Fill(kFace, 1.0f, [&](float x, float y) {
            return ArrowDistance(x, y, middle, middle, face * 0.5f, right ? Dir::Right : Dir::Left);
        });
        return ToPicture(c, 0.0f);
    });
    sOut = &play->state.gfxCtx->polyOpa.p;
    Gfx*& out = *sOut;
    auto quad = [&](const Picture& p, float x) {
        const float w = p.w * size / face, h = p.h * size / face;
        Vtx* v = (Vtx*)GRAPH_ALLOC(play->state.gfxCtx, 4 * sizeof(Vtx));
        for (int i = 0; i < 4; i++) {
            v[i].v.ob[0] = (s16)std::lround(x + (i % 2 ? w : -w) * 0.5f);
            v[i].v.ob[1] = (s16)std::lround(cy + (i / 2 ? -h : h) * 0.5f);
            v[i].v.ob[2] = 0;
            v[i].v.flag = 0;
            v[i].v.tc[0] = (s16)(i % 2 ? p.w << 5 : 0);
            v[i].v.tc[1] = (s16)(i / 2 ? p.h << 5 : 0);
            v[i].v.cn[0] = v[i].v.cn[1] = v[i].v.cn[2] = v[i].v.cn[3] = 255;
        }
        LoadPictureTexture(p, White(play->pauseCtx.alpha));
        gSPTexture(out++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
        gSPVertex(out++, (uintptr_t)v, 4, 16); // past the corners the game still needs
        gSP1Quadrangle(out++, 16, 18, 19, 17, 0);
    };
    const float faceW = (badge.w - 2 * badge.margin) * size / face;
    quad(badge, cx);
    quad(arrow, cx + (right ? 1.0f : -1.0f) * (faceW * 0.5f + size * 0.42f));
    gDPPipeSync(out++);
    gDPSetPrimColor(out++, 0, 0, 150, 140, 90, 255); // what the game's tabs are drawn in
    return 1;
}

// ---- Ocarina notes ------------------------------------------------------------------------------------------------

// The N64 button of each note, in the game's order (OCARINA_BTN_A, C-Down, C-Right, C-Left, C-Up).
constexpr uint32_t kOcarinaNoteButtons[] = { BTN_A, BTN_CDOWN, BTN_CRIGHT, BTN_CLEFT, BTN_CUP };
constexpr float kOcarinaBadgeSize = 11.0f; // the game's note icons are 16 across; the badge sits inside one
constexpr uint8_t kOcarinaGreyedOut = 150; // the game's grey for notes still to play

// The button that plays a note: Modern Controls' own with a controller, else whatever the note's N64 button is mapped
// to when the HUD's badges are on. Kind::None for the game's own icon.
static Symbol OcarinaNoteSymbol(int note, const Device& device) {
    if (note < 0 || note >= (int)std::size(kOcarinaNoteButtons)) {
        return {};
    }
    const std::string modern = ModernControls::OcarinaInputFor(kOcarinaNoteButtons[note]);
    if (!modern.empty() && device.family != Family::Keyboard) {
        return PadSymbol(modern, device);
    }
    return ArtistHubHud_On() ? SymbolFor(kOcarinaNoteButtons[note], device) : Symbol{};
}

static Color_RGBA8 OcarinaNoteTint(int greyedOut, int alpha) {
    const uint8_t shade = greyedOut ? kOcarinaGreyedOut : 255;
    return { shade, shade, shade, (uint8_t)alpha };
}

// A badge `size` units tall centred on (cx, cy), in the space of the vertices being drawn.
static void DrawBadgeQuad(PlayState* play, const Picture& badge, int face, float cx, float cy, float size, Color_RGBA8 tint) {
    Gfx*& out = *sOut;
    const float w = badge.w * size / face, h = badge.h * size / face;
    Vtx* v = (Vtx*)GRAPH_ALLOC(play->state.gfxCtx, 4 * sizeof(Vtx));
    for (int i = 0; i < 4; i++) {
        v[i].v.ob[0] = (s16)std::lround(cx + (i % 2 ? w : -w) * 0.5f);
        v[i].v.ob[1] = (s16)std::lround(cy + (i / 2 ? -h : h) * 0.5f);
        v[i].v.ob[2] = 0;
        v[i].v.flag = 0;
        v[i].v.tc[0] = (s16)(i % 2 ? badge.w << 5 : 0);
        v[i].v.tc[1] = (s16)(i / 2 ? badge.h << 5 : 0);
        v[i].v.cn[0] = v[i].v.cn[1] = v[i].v.cn[2] = v[i].v.cn[3] = 255;
    }
    LoadPictureTexture(badge, tint);
    gSPTexture(out++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
    gSPVertex(out++, (uintptr_t)v, 4, 28); // past every corner the pause screen's panels use
    gSP1Quadrangle(out++, 28, 30, 31, 29, 0);
    gDPPipeSync(out++);
}

extern "C" int ArtistHubHud_DrawOcarinaNote(PlayState* play, int note, const Vtx* corners, int greyedOut, int alpha) {
    const Device device = CurrentDevice();
    const Symbol symbol = OcarinaNoteSymbol(note, device);
    if (symbol.kind == Kind::None) {
        return 0;
    }
    const float size = kOcarinaBadgeSize * ButtonScale();
    const int face = Pixels(size, HUD_EDITOR_ELEMENT_NONE);
    const float cx = (corners[0].v.ob[0] + corners[1].v.ob[0]) * 0.5f;
    const float cy = (corners[0].v.ob[1] + corners[2].v.ob[1]) * 0.5f;
    sOut = &play->state.gfxCtx->polyOpa.p;
    DrawBadgeQuad(play, BadgePicture(symbol, device.family, face), face, cx, cy, size,
                  OcarinaNoteTint(greyedOut, alpha));
    return 1;
}

extern "C" int ArtistHubHud_DrawOcarinaNoteOnScreen(Gfx** gfxP, int note, f32 x, f32 y, f32 cell, int greyedOut,
                                                    int alpha) {
    const Device device = CurrentDevice();
    const Symbol symbol = OcarinaNoteSymbol(note, device);
    if (symbol.kind == Kind::None) {
        return 0;
    }
    sOut = gfxP;
    DrawBadge(HUD_EDITOR_ELEMENT_NONE, symbol, device.family, x + cell * 0.5f, y + cell * 0.5f,
              kOcarinaBadgeSize * cell / 16.0f * ButtonScale(), Anchor::Centre, OcarinaNoteTint(greyedOut, alpha));
    gDPPipeSync((*gfxP)++);
    return 1;
}

extern "C" int ArtistHubHud_DrawEquipPrompt(PlayState* play, const Vtx* corners) {
    // Only while a controller plays (the keyboard keeps its C buttons), with or without the other badges. Items go on
    // the item button, masks on D-pad up.
    const Device device = CurrentDevice();
    const std::string input = ModernControls::PauseEquipInput();
    if (device.family == Family::Keyboard || input.empty()) {
        return 0;
    }
    const Symbol symbol = PadSymbol(input, device);
    const float size = 13.0f * ButtonScale();
    const int face = Pixels(size, HUD_EDITOR_ELEMENT_NONE);
    const Picture& badge = BadgePicture(symbol, device.family, face);
    sOut = &play->state.gfxCtx->polyOpa.p;
    // At the right of where the three C icons were, next to the words.
    const float w = badge.w * size / face;
    const float cx = corners[1].v.ob[0] - w * 0.5f - 2.0f;
    const float cy = (corners[0].v.ob[1] + corners[2].v.ob[1]) * 0.5f;
    DrawBadgeQuad(play, badge, face, cx, cy, size, White(play->pauseCtx.alpha));
    return 1;
}

extern "C" int ArtistHubHud_DrawHearts(PlayState* play) {
    if (!CVarGetInteger(kHearts, 0)) {
        return 0;
    }
    InterfaceContext* interfaceCtx = &play->interfaceCtx;
    const auto& player = gSaveContext.save.saveInfo.playerData;
    const int hearts = player.healthCapacity / 0x10, alpha = interfaceCtx->healthAlpha;
    const int defended = gSaveContext.save.saveInfo.inventory.defenseHearts;
    sOut = &play->state.gfxCtx->overlay.p;
    Gfx_SetupDL39_Overlay(play->state.gfxCtx);

    constexpr float kWidth = 8.4f;
    const int width = Pixels(kWidth, HUD_EDITOR_ELEMENT_HEARTS);
    const bool recoloured = CVarGetInteger(CVAR_COSMETIC_CHANGED("HUD.Hearts"), 0) != 0;
    const Color_RGBA8 red = recoloured ? CosmeticEditor_GetChangedColor(0xF8, 0x6C, 0x32, 255, COSMETIC_ID("HUD.Hearts"))
                                       : Color_RGBA8{ 0xF8, 0x6C, 0x32, 255 };
    // Whole hearts left, counting a part-full one.
    const int filled = (player.health + 0xF) / 0x10;
    for (int i = 0; i < hearts; i++) {
        int quarters = i < filled ? 4 : 0;
        if (i == filled - 1) {
            const int left = player.health % 0x10; // in sixteenths, shown in quarters like the game's
            quarters = left == 0 || left > 10 ? (left == 0 ? 4 : 3) : left > 5 ? 2 : 1;
        }
        const float x = 30.0f + 10.0f * (i % 10), y = 26.0f + 10.0f * (i / 10);
        auto draw = [&](HeartPart part, int amount, Color_RGBA8 tint) {
            bool own = false;
            const Picture& p = HeartPicture(part, amount, width, own);
            const float unit = kWidth / width;
            DrawPicture(HUD_EDITOR_ELEMENT_HEARTS, { x - p.w * unit * 0.5f, y - p.h * unit * 0.5f, p.w * unit, p.h * unit },
                        p, own ? White(tint.a) : tint);
        };
        if (quarters < 4) {
            draw(HeartPart::Empty, 4, White(alpha)); // what's lost: a see-through black heart
        }
        if (quarters > 0) {
            draw(HeartPart::Full, quarters, { red.r, red.g, red.b, (u8)std::clamp(alpha, 0, 255) });
        }
        if (i < defended) {
            draw(HeartPart::Ring, 4, White(alpha)); // double defence: a white rim
        }
    }
    RestoreState();
    return 1;
}

extern "C" void ArtistHubHud_DimForQuickItems(PlayState* play) {
    if (QuickItems_View() == nullptr) {
        return;
    }
    Gfx*& out = play->state.gfxCtx->overlay.p;
    Gfx_SetupDL39_Overlay(play->state.gfxCtx);
    gDPSetCombineMode(out++, G_CC_PRIMITIVE, G_CC_PRIMITIVE);
    gDPSetPrimColor(out++, 0, 0, 0, 0, 0, 110);
    gDPFillWideRectangle(out++, OTRGetRectDimensionFromLeftEdge(0), 0, OTRGetRectDimensionFromRightEdge(SCREEN_WIDTH),
                         SCREEN_HEIGHT);
    gDPPipeSync(out++);
}

// How far, in tiles, the row has moved since the last game frame drew it (tiles sit at their index + `position`), so the
// frames drawn in between (frame interpolation) can slide it there instead of it jumping 20 times a second. 0 when the
// row has just opened, wrapped round to the other end, or motion is reduced.
static float RowMovedSinceLastFrame(const PlayState* play, float position) {
    static u32 sLastFrame = 0;
    static float sLastPosition = 0.0f;
    const bool continues = play->state.frames == sLastFrame + 1;
    const float moved = position - sLastPosition;
    sLastFrame = play->state.frames;
    sLastPosition = position;
    const bool smooth = continues && std::fabs(moved) < 1.5f && !CVarGetInteger("gSettings.Menu.ReduceMotion", 0);
    return smooth ? moved : 0.0f;
}

extern "C" void ArtistHubHud_DrawQuickItems(PlayState* play) {
    const QuickItemsView* view = QuickItems_View();
    if (view == nullptr || view->count == 0) {
        return;
    }
    const Device device = CurrentDevice();
    const float scale = ButtonScale();
    constexpr float kTile = 28.0f, kPitch = 32.0f, kRowY = 112.0f, kCentre = 160.0f;
    constexpr HudEditorElementID kNowhere = HUD_EDITOR_ELEMENT_NONE; // always mid-screen
    sOut = &play->state.gfxCtx->overlay.p;
    Gfx*& out = *sOut;
    Gfx_SetupDL39_Overlay(play->state.gfxCtx);

    const int px = Pixels(kTile, kNowhere);
    const Picture& tile = Cached("tile:" + std::to_string(px), [&] {
        Canvas c(px, px);
        const float middle = px * 0.5f;
        auto edge = [=](float x, float y) { return RoundBox(x, y, middle, middle, middle - 1, middle - 1, px * 0.1f); };
        c.Fill(kDark, 0.74f, edge);
        c.Fill(kFace, 0.35f, [=](float x, float y) { return std::fabs(edge(x, y) + 1.0f) - std::max(0.5f, px * 0.008f); });
        return ToPicture(c, 0.0f);
    });
    const int framePx = Pixels(kTile + 6, kNowhere);
    const Picture& frame = Cached("frame:" + std::to_string(framePx), [&] {
        Canvas c(framePx, framePx);
        const float middle = framePx * 0.5f, line = framePx * 0.028f;
        c.Fill(kFace, 1.0f, [=](float x, float y) {
            const float half = middle - 1 - line;
            return std::fabs(RoundBox(x, y, middle, middle, half, half, framePx * 0.13f)) - line;
        });
        return ToPicture(c, 0.0f);
    });

    // The item button it's on, at the tile's corner.
    constexpr uint16_t kButtons[] = { BTN_B, BTN_CLEFT, BTN_CDOWN, BTN_CRIGHT };
    auto equipped = [&](int i, float x, int alpha) {
        if (view->on[i] != 0) {
            DrawBadge(kNowhere, SymbolFor(kButtons[view->on[i]], device), device.family, x - kTile * 0.5f + 1,
                      kRowY - kTile * 0.5f + 1, 11 * scale, Anchor::Centre, White(alpha));
        }
    };
    // How many tiles show either side: Quick Items a few, the carousel (Modern Controls) out to the window's edges.
    const float reach = ModernControls_On() ? (kCentre - OTRGetRectDimensionFromLeftEdge(0)) / kPitch - 0.4f : 4.6f;
    const float moved = RowMovedSinceLastFrame(play, view->slide - view->selected);
    gDPSetRectShiftLerp(out, -moved * kPitch, 0.0f); // the tiles, from where they were towards where they are now
    out += 2;
    for (int i = 0; i < view->count; i++) {
        const float away = i - view->selected + view->slide;
        const int alpha = (int)(255.0f * std::clamp(reach - std::fabs(away), 0.0f, 1.0f));
        if (alpha == 0) {
            continue;
        }
        const float x = kCentre + away * kPitch;
        DrawPicture(kNowhere, { x - kTile * 0.5f, kRowY - kTile * 0.5f, kTile, kTile }, tile, White(alpha));
                gDPPipeSync(out++);
        gDPLoadTextureBlock(out++, gItemIcons[view->icons[i]], G_IM_FMT_RGBA, G_IM_SIZ_32b, ICON_ITEM_TEX_WIDTH,
                            ICON_ITEM_TEX_HEIGHT, 0, G_TX_NOMIRROR | G_TX_WRAP, G_TX_NOMIRROR | G_TX_WRAP, G_TX_NOMASK,
                            G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
        DrawLoaded(kNowhere, { x - 12, kRowY - 12, 24, 24 }, ICON_ITEM_TEX_WIDTH, ICON_ITEM_TEX_HEIGHT);
        if (view->ammo[i] >= 0) {
            const Picture& number = EdgedText(std::to_string(view->ammo[i]), 9, kNowhere);
            const float unit = 9.0f / Pixels(9, kNowhere), w = number.w * unit, h = number.h * unit;
            DrawPicture(kNowhere, { x + kTile * 0.5f - w, kRowY + kTile * 0.5f - h + 0.5f, w, h }, number, White(alpha));
        }
        if (i != view->selected) {
            equipped(i, x, alpha);
        }
    }
    gDPSetRectShiftLerp(out, 0.0f, 0.0f);
    out += 2;
    constexpr float kFrame = kTile + 6;
    DrawPicture(kNowhere, { kCentre - kFrame * 0.5f, kRowY - kFrame * 0.5f, kFrame, kFrame }, frame, White(255));
    equipped(view->selected, kCentre, 255);

    // Up and down turn to the masks, or back to the items.
    if (view->otherPage) {
        const int arrowPx = Pixels(6, kNowhere);
        for (Dir dir : { Dir::Up, Dir::Down }) {
            const Picture& arrow = Cached("turn:" + std::to_string((int)dir) + ":" + std::to_string(arrowPx), [&] {
                Canvas c(arrowPx * 2, arrowPx);
                c.Fill(kFace, 1.0f,
                       [&](float x, float y) { return ArrowDistance(x, y, (float)arrowPx, arrowPx * 0.5f, arrowPx * 0.8f, dir); });
                return ToPicture(c, 0.0f);
            });
            const float y = kRowY + (dir == Dir::Up ? -1 : 1) * (kFrame * 0.5f + 4.5f);
            DrawPicture(kNowhere, { kCentre - 6, y - 3, 12, 6 }, arrow, White(255));
        }
    }

    // Its name above.
    void* name = nullptr;
    Kaleido_LoadItemNameStatic(&name, view->names[view->selected]);
    constexpr float kNameY = kRowY - kFrame * 0.5f - 27;
    DrawBand(kNowhere, { kCentre - 80, kNameY, 160, 17 }, 255);
    DrawWord(kNowhere, { kCentre - 64, kNameY + 0.5f, 128, 16 }, name, 128, 16, 255);

    // What each button does, below.
    struct Hint {
        std::vector<Symbol> symbols;
        const char* word;
    };
    std::vector<Hint> hints = { { BrowseSymbols(device), "Choose" } };
    if (!ModernControls_On()) { // the carousel takes the item when its button is let go
        hints.push_back({ { SymbolFor(BTN_CLEFT, device), SymbolFor(BTN_CDOWN, device), SymbolFor(BTN_CRIGHT, device) }, "Equip" });
    }
    if (CVarGetInteger("gArtistHub.Hud.QuickItemsStayOpen", 0)) {
        hints.push_back({ { SymbolFor(BTN_B, device) }, "Close" });
    }
    const float badge = 11 * scale, letters = 9 * scale, gap = 2.5f * scale;
    // Measured first, then drawn centred.
    const int facePx = Pixels(badge, kNowhere);
    const float faceUnit = badge / facePx, wordUnit = letters / Pixels(letters, kNowhere);
    float total = -4 * gap;
    for (const Hint& hint : hints) {
        for (const Symbol& symbol : hint.symbols) {
            if (symbol.kind != Kind::None) {
                const Picture& p = BadgePicture(symbol, device.family, facePx);
                total += (p.w - 2 * p.margin) * faceUnit + gap;
            }
        }
        total += EdgedText(hint.word, letters, kNowhere).w * wordUnit + 4 * gap;
    }
    const float hintY = kRowY + kFrame * 0.5f + 11 + badge * 0.5f;
    DrawBand(kNowhere, { kCentre - total * 0.75f, hintY - badge * 0.75f, total * 1.5f, badge * 1.5f }, 255);
    float x = kCentre - total * 0.5f;
    for (const Hint& hint : hints) {
        for (const Symbol& symbol : hint.symbols) {
            if (const float w = DrawBadge(kNowhere, symbol, device.family, x, hintY, badge, Anchor::Left, White(255)); w > 0) {
                x += w + gap;
            }
        }
        const Picture& word = EdgedText(hint.word, letters, kNowhere);
        DrawPicture(kNowhere, { x, hintY - word.h * wordUnit * 0.5f, word.w * wordUnit, word.h * wordUnit }, word, White(255));
        x += word.w * wordUnit + 4 * gap;
    }
    RestoreState();
}
