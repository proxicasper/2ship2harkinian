#include "UpdateCheck.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <future>
#include <optional>
#include <string>
#include <system_error>
#include <SDL2/SDL_misc.h>
#include <imgui.h>
#include <nlohmann/json.hpp>
#include <ship/Context.h>
#include <libultraship/bridge.h>
#include "2s2h/BenGui/BenGui.hpp"
#include "2s2h/BenGui/UIWidgets.hpp"
#include "Version.h"
#include "WebText.h"

namespace {

// ---- What's easy to change ------------------------------------------------------------------------------------

// The list, not "latest": that one leaves out pre-releases.
constexpr const char* kReleaseList =
    "https://api.github.com/repos/proxicasper/caspers-2ship-artist-hub/releases?per_page=10";
constexpr const char* kReleasePage = "https://github.com/proxicasper/caspers-2ship-artist-hub/releases/tag/v";

constexpr const char* kSkipped = "gArtistHub.Updates.Skipped"; // the version not to bring up again

// ---------------------------------------------------------------------------------------------------------------

using Version = std::array<int, 3>; // compares part by part, the first one first

enum class State { NotChecked, Checking, Newest, Newer, Failed };

struct Checker {
    State state = State::NotChecked;
    Version newest = {};
    bool popup = false; // whether this check may bring up the popup
    std::atomic<bool> stop = false;
    std::future<std::optional<Version>> answer; // last, so it ends before `stop` goes
};

Checker sChecker;

// "0.3.1" or "v0.3.1", and nothing else.
std::optional<Version> Read(const std::string& text) {
    Version version;
    int length = 0;
    const char* start = text.c_str() + (text.starts_with('v') ? 1 : 0);
    if (std::sscanf(start, "%5d.%5d.%5d%n", &version[0], &version[1], &version[2], &length) != 3 ||
        start[length] != '\0') {
        return std::nullopt;
    }
    return version;
}

std::string Words(const Version& version) {
    return std::to_string(version[0]) + "." + std::to_string(version[1]) + "." + std::to_string(version[2]);
}

// The highest version in GitHub's list of releases.
std::optional<Version> NewestIn(const std::string& list) {
    const auto releases = nlohmann::json::parse(list, nullptr, false);
    std::optional<Version> newest;
    if (!releases.is_array()) {
        return newest;
    }
    for (const auto& release : releases) {
        if (!release.is_object() || !release.contains("tag_name") || !release["tag_name"].is_string()) {
            continue;
        }
        const std::optional<Version> version = Read(release["tag_name"].get<std::string>());
        if (version && (!newest || *version > *newest)) {
            newest = version;
        }
    }
    return newest;
}

void Start(bool popup) {
    if (sChecker.state == State::Checking) {
        return;
    }
    sChecker.state = State::Checking;
    sChecker.popup = popup;
    try {
        sChecker.answer = std::async(std::launch::async, []() -> std::optional<Version> {
            const std::optional<std::string> list = WebText::Fetch(kReleaseList, sChecker.stop);
            return list ? NewestIn(*list) : std::nullopt;
        });
    } catch (const std::system_error&) { // no thread to be had
        sChecker.state = State::Failed;
    }
}

void OpenDownloadPage() {
    SDL_OpenURL((kReleasePage + Words(sChecker.newest)).c_str());
}

void Skip() {
    CVarSetString(kSkipped, Words(sChecker.newest).c_str());
    Ship::Context::GetRawInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
}

void ShowPopup() {
    BenGui::RegisterPopup("Update Available",
                          "Version " + Words(sChecker.newest) + " of the Artist Hub is out. You have " +
                              ARTIST_HUB_VERSION + ".\n\nDownload opens its page in your browser.",
                          { { "Download", OpenDownloadPage }, { "Later" }, { "Skip This Version", Skip } });
}

void TakeAnswer() {
    const std::optional<Version> newest = sChecker.answer.get();
    if (!newest) {
        sChecker.state = State::Failed;
        return;
    }
    sChecker.newest = *newest;
    sChecker.state = *newest > Read(ARTIST_HUB_VERSION).value_or(Version{}) ? State::Newer : State::Newest;
    if (sChecker.state == State::Newer && sChecker.popup && CVarGetString(kSkipped, "") != Words(*newest)) {
        ShowPopup();
    }
}

std::string WhatWasFound() {
    switch (sChecker.state) {
        case State::Checking:
            return "Checking...";
        case State::Newest:
            return "You have the newest version.";
        case State::Newer:
            return "Version " + Words(sChecker.newest) + " is out.";
        case State::Failed:
            return "Couldn't reach GitHub. Try again later.";
        default:
            return "";
    }
}

} // namespace

void UpdateCheck::AtStart() {
    if (CVarGetInteger(kCheckAtStart, kCheckAtStartDefault)) {
        Start(true);
    }
}

void UpdateCheck::Stop() {
    sChecker.stop = true;
    if (sChecker.answer.valid()) {
        sChecker.answer.wait();
    }
}

void UpdateCheck::Window::Draw() {
    if (sChecker.answer.valid() && sChecker.answer.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        TakeAnswer();
    }
}

void UpdateCheck::DrawSettings() {
    ImGui::TextWrapped("Artist Hub version %s", ARTIST_HUB_VERSION);
    const auto button = [](const char* label, const char* tooltip, bool disabled) {
        UIWidgets::ButtonOptions options;
        options.Color(THEME_COLOR).Size(UIWidgets::Sizes::Inline).Tooltip(tooltip).Disabled(disabled);
        return UIWidgets::Button(label, options);
    };
    if (button("Check Now", "Asks GitHub for the newest version.", sChecker.state == State::Checking)) {
        Start(false);
    }
    if (sChecker.state == State::Newer) {
        UIWidgets::SameLineIfRoom(UIWidgets::ButtonWidth("Download"));
        if (button("Download", "Opens the new version's page in your browser.", false)) {
            OpenDownloadPage();
        }
    }
    if (const std::string found = WhatWasFound(); !found.empty()) {
        ImGui::TextWrapped("%s", found.c_str());
    }
}
