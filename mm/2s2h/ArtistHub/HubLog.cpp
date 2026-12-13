#include "HubLog.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#include <spdlog/fmt/fmt.h>
#include <libultraship/libultraship.h>
#include <fast/Fast3dWindow.h>
#include <fast/FrameStats.h>
#include "2s2h/BenPort.h"

extern "C" {
#include "variables.h"
}

namespace {

using Clock = std::chrono::steady_clock;
using Settings = std::map<std::string, std::string>;

constexpr uintmax_t kMostBytes = 2 * 1024 * 1024;
constexpr double kSummarySeconds = 10.0;

void Write(const std::string& line) {
    const std::filesystem::path path = HubLog::File();
    std::error_code ec;
    if (std::filesystem::file_size(path, ec) > kMostBytes && !ec) {
        std::filesystem::rename(path, path.parent_path() / "Artist Hub (older).log", ec);
    }
    std::ofstream out(path, std::ios::app);
    const std::time_t now = std::time(nullptr);
    char stamp[16] = {};
    std::strftime(stamp, sizeof(stamp), "%H:%M:%S", std::localtime(&now));
    out << stamp << "  " << line << "\n";
}

// The settings that change how the game looks or runs.
Settings ReadSettings() {
    Settings found;
    for (const auto& [name, value] : Ship::Context::GetRawInstance()->GetConsoleVariables()->GetVariables()) {
        // Every key and button has its own entry: too much to read, and nothing to do with drawing.
        if (value == nullptr || name.starts_with("gSettings.Controllers")) {
            continue;
        }
        switch (value->Type) {
            case Ship::ConsoleVariableType::Integer:
                found[name] = std::to_string(value->Integer);
                break;
            case Ship::ConsoleVariableType::Float:
                found[name] = fmt::format("{:.4g}", value->Float);
                break;
            case Ship::ConsoleVariableType::String:
                found[name] = value->String != nullptr ? value->String : "";
                break;
            default:
                break;
        }
    }
    return found;
}

// A scene's number and the in-game clock, to find the spot again.
std::string Place() {
    if (gPlayState == nullptr) {
        return "outside the game world";
    }
    const int minutes = gSaveContext.save.time * 24 * 60 / 0x10000;
    return fmt::format("scene {}, {:02}:{:02}", (int)gPlayState->sceneId, minutes / 60, minutes % 60);
}

std::string Cost(const Fast::FrameStats& s) {
    std::string text =
        fmt::format("drawing {:.1f} ms, effects {:.1f}, menu {:.1f}, waiting {:.1f}", s.drawMs, s.effectsMs, s.menuMs, s.waitMs);
    if (s.shadersMade > 0) {
        text += fmt::format(", {} new shaders {:.1f} ms", s.shadersMade, s.shaderMs);
    }
    if (s.texturesSent > 20) {
        text += fmt::format(", {} textures loaded", s.texturesSent);
    }
    return text;
}

} // namespace

std::filesystem::path HubLog::File() {
    return Ship::Context::GetPathRelativeToAppDirectory("logs/Artist Hub.log", appShortName);
}

void HubLog::GameFrame() {
    static Settings sSettings;
    static Clock::time_point sLast, sSummary, sSettingsRead;
    static std::vector<double> sFrames;
    static Fast::FrameStats sSum;
    static int sHitches = 0;
    static Fast::FrameStats sAhead;
    static bool sStarted = false;

    Fast::FrameStats& live = Fast::GetFrameStats();
    const Fast::FrameStats frame = live;
    live = {};
    const Clock::time_point now = Clock::now();
    const double ms = std::chrono::duration<double, std::milli>(now - sLast).count();
    sLast = now;
    if (!CVarGetInteger(kOn, 1)) {
        sStarted = false;
        return;
    }
    if (!sStarted) {
        sStarted = true;
        sSettings = ReadSettings();
        sSummary = sSettingsRead = now;
        sFrames.clear();
        sSum = {};
        auto window = Ship::Context::GetRawInstance()->GetWindow();
        Write("----------------------------------------");
        Write(fmt::format("Started. {} x {}, {} Hz screen. Graphics: {}", window->GetWidth(), window->GetHeight(),
                          window->GetCurrentRefreshRate(),
                          Ship::Context::GetRawInstance()->GetConfig()->GetString("Window.Backend.Name", "?")));
        for (const auto& [name, value] : sSettings) {
            if (name.starts_with("gArtistHub") || name.starts_with("gMatch") || name.starts_with("gInter") ||
                name.starts_with("gMSAA") || name.starts_with("gVsync")) {
                Write("  " + name + " = " + value);
            }
        }
        return;
    }

    if (now - sSettingsRead > std::chrono::milliseconds(500)) {
        sSettingsRead = now;
        Settings current = ReadSettings();
        if (current != sSettings) {
            for (const auto& [name, value] : current) {
                const auto before = sSettings.find(name);
                if (before == sSettings.end() || before->second != value) {
                    Write(fmt::format("Changed {}: {} -> {}", name, before == sSettings.end() ? "default" : before->second, value));
                }
            }
            for (const auto& [name, value] : sSettings) {
                if (!current.contains(name)) {
                    Write(fmt::format("Changed {}: {} -> default", name, value));
                }
            }
            sSettings = std::move(current);
        }
    }

    // While the shaders are built ahead the picture is choppy on purpose: one line about it, at the end.
    if (frame.shadersAhead > 0) {
        sAhead.shadersAhead += frame.shadersAhead;
        sAhead.shaderMs += frame.shaderMs;
        sSummary = now;
        return;
    }
    if (sAhead.shadersAhead > 0) {
        Write(fmt::format("{} shaders built ahead of time, in {:.1f} seconds", sAhead.shadersAhead, sAhead.shaderMs / 1000.0));
        sAhead = {};
    }

    sFrames.push_back(ms);
    sSum.pictures += frame.pictures;
    sSum.triangles += frame.triangles;
    sSum.drawCalls += frame.drawCalls;
    sSum.shadersMade += frame.shadersMade;
    sSum.texturesSent += frame.texturesSent;
    sSum.drawMs += frame.drawMs;
    sSum.shaderMs += frame.shaderMs;
    sSum.effectsMs += frame.effectsMs;
    sSum.menuMs += frame.menuMs;
    sSum.waitMs += frame.waitMs;
    sSum.late += frame.late;
    if (frame.longest > sSum.longest) {
        sSum.longest = frame.longest;
        sSum.longestDraw = frame.longestDraw;
    }

    // The game runs 20 (sometimes 30 or 60) steps a second, with in-between pictures drawn to fill each one.
    const double usual = 1000.0 * R_UPDATE_RATE / 60.0;
    if (ms > usual * 1.4 + 2.0) {
        sHitches++;
        if (sHitches <= 10) {
            const double known = frame.drawMs + frame.effectsMs + frame.menuMs + frame.waitMs - frame.effectsMs;
            Write(fmt::format("Stutter: {:.0f} ms instead of {:.0f}, {} pictures. {}, game and rest {:.1f}. {}", ms, usual,
                              frame.pictures, Cost(frame), std::max(ms - known, 0.0), Place()));
        }
    }

    const double seconds = std::chrono::duration<double>(now - sSummary).count();
    if (seconds >= kSummarySeconds && !sFrames.empty()) {
        std::sort(sFrames.begin(), sFrames.end());
        const double pictures = std::max(1u, sSum.pictures);
        Fast::FrameStats each;
        each.drawMs = sSum.drawMs / pictures;
        each.effectsMs = sSum.effectsMs / pictures;
        each.menuMs = sSum.menuMs / pictures;
        each.waitMs = sSum.waitMs / pictures;
        Write(fmt::format("{:.0f} pictures a second, game at {:.1f}. Slowest step {:.0f} ms, {} stutters. Each picture: {}; "
                          "{:.0f} triangles in {:.0f} batches. {} late, longest {:.1f} ms with {:.1f} drawing. {}",
                          sSum.pictures / seconds, sFrames.size() / seconds, sFrames.back(), sHitches, Cost(each),
                          sSum.triangles / pictures, sSum.drawCalls / pictures, sSum.late, sSum.longest, sSum.longestDraw,
                          Place()));
        sSummary = now;
        sFrames.clear();
        sSum = {};
        sHitches = 0;
    }
}
