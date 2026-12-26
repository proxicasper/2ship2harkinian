#include "WebText.h"

#include <cstddef>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <memory>
#else
#include <SDL2/SDL_loadso.h>
#endif

// Windows has WinHTTP. Everywhere else it's the system's own libcurl, looked for while running: the game needs nothing
// more to build, and still starts where there is none.

namespace {

constexpr int kSecondsToConnect = 5;
constexpr int kSecondsInAll = 10;
constexpr size_t kMostBytes = 4 * 1024 * 1024; // anything longer isn't what was asked for

#ifdef _WIN32

constexpr const wchar_t* kProgramName = L"2ship-artist-hub"; // GitHub wants one

struct CloseHandleOf {
    void operator()(void* handle) const {
        WinHttpCloseHandle(handle);
    }
};
using Handle = std::unique_ptr<void, CloseHandleOf>;

// Web addresses are plain ASCII.
std::wstring Wide(const std::string& text) {
    return std::wstring(text.begin(), text.end());
}

bool Succeeded(HINTERNET request) {
    DWORD status = 0, size = sizeof(status);
    return WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                               WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) &&
           status == HTTP_STATUS_OK;
}

#else

#ifdef __APPLE__
constexpr const char* kCurlLibraries[] = { "/usr/lib/libcurl.4.dylib" };
#else
constexpr const char* kCurlLibraries[] = { "libcurl.so.4", "libcurl-gnutls.so.4" };
#endif

constexpr const char* kProgramName = "2ship-artist-hub"; // GitHub wants one

// From curl/curl.h, where these numbers never change.
enum CurlOption {
    kCurlWriteData = 10001,
    kCurlUrl = 10002,
    kCurlUserAgent = 10018,
    kCurlProgressData = 10057,
    kCurlWriteFunction = 20011,
    kCurlProgressFunction = 20219,
    kCurlTimeout = 13,
    kCurlNoProgress = 43,
    kCurlFailOnError = 45,
    kCurlConnectTimeout = 78,
    kCurlNoSignal = 99,
};

struct Curl {
    void* (*init)() = nullptr;
    int (*set)(void* curl, int option, ...) = nullptr;
    int (*perform)(void* curl) = nullptr;
    void (*cleanup)(void* curl) = nullptr;

    Curl() {
        for (const char* name : kCurlLibraries) {
            if (void* library = SDL_LoadObject(name)) { // stays loaded: libcurl can't be unloaded safely
                init = reinterpret_cast<decltype(init)>(SDL_LoadFunction(library, "curl_easy_init"));
                set = reinterpret_cast<decltype(set)>(SDL_LoadFunction(library, "curl_easy_setopt"));
                perform = reinterpret_cast<decltype(perform)>(SDL_LoadFunction(library, "curl_easy_perform"));
                cleanup = reinterpret_cast<decltype(cleanup)>(SDL_LoadFunction(library, "curl_easy_cleanup"));
                return;
            }
        }
    }

    bool Ready() const {
        return init != nullptr && set != nullptr && perform != nullptr && cleanup != nullptr;
    }
};

// Both are called by libcurl.
size_t TakeBytes(char* bytes, size_t size, size_t count, void* text) {
    std::string& all = *static_cast<std::string*>(text);
    const size_t length = size * count;
    if (all.size() + length > kMostBytes) {
        return 0; // ends it as an error
    }
    all.append(bytes, length);
    return length;
}

int WhetherToStop(void* stop, long long, long long, long long, long long) {
    return static_cast<const std::atomic<bool>*>(stop)->load() ? 1 : 0;
}

#endif

} // namespace

#ifdef _WIN32

std::optional<std::string> WebText::Fetch(const std::string& url, const std::atomic<bool>& stop) {
    const std::wstring address = Wide(url);
    wchar_t host[256] = {};
    URL_COMPONENTS parts = {};
    parts.dwStructSize = sizeof(parts);
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.dwUrlPathLength = (DWORD)-1; // the rest of the address, the question included
    if (!WinHttpCrackUrl(address.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
        return std::nullopt;
    }
    // Closed in the opposite order.
    const Handle session(WinHttpOpen(kProgramName, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0));
    if (session == nullptr) {
        return std::nullopt;
    }
    constexpr int kStep = kSecondsToConnect * 1000;
    WinHttpSetTimeouts(session.get(), kStep, kStep, kStep, kStep);
    const Handle connection(WinHttpConnect(session.get(), host, parts.nPort, 0));
    if (connection == nullptr) {
        return std::nullopt;
    }
    const Handle request(WinHttpOpenRequest(connection.get(), L"GET", parts.lpszUrlPath, nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (request == nullptr || stop ||
        !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        stop || !WinHttpReceiveResponse(request.get(), nullptr) || !Succeeded(request.get())) {
        return std::nullopt;
    }
    const ULONGLONG end = GetTickCount64() + kSecondsInAll * 1000;
    std::string text;
    char bytes[8192];
    DWORD length = 0;
    do {
        if (stop || GetTickCount64() > end || text.size() > kMostBytes ||
            !WinHttpReadData(request.get(), bytes, sizeof(bytes), &length)) {
            return std::nullopt;
        }
        text.append(bytes, length);
    } while (length > 0);
    return text;
}

#else

std::optional<std::string> WebText::Fetch(const std::string& url, const std::atomic<bool>& stop) {
    static const Curl curl;
    void* request = curl.Ready() ? curl.init() : nullptr;
    if (request == nullptr) {
        return std::nullopt;
    }
    std::string text;
    curl.set(request, kCurlUrl, url.c_str());
    curl.set(request, kCurlUserAgent, kProgramName);
    curl.set(request, kCurlFailOnError, 1L);
    curl.set(request, kCurlNoSignal, 1L); // signals would reach the game's other threads
    curl.set(request, kCurlConnectTimeout, (long)kSecondsToConnect);
    curl.set(request, kCurlTimeout, (long)kSecondsInAll);
    curl.set(request, kCurlWriteFunction, &TakeBytes);
    curl.set(request, kCurlWriteData, &text);
    curl.set(request, kCurlNoProgress, 0L);
    curl.set(request, kCurlProgressFunction, &WhetherToStop);
    curl.set(request, kCurlProgressData, &stop);
    const bool worked = curl.perform(request) == 0;
    curl.cleanup(request);
    return worked ? std::optional(std::move(text)) : std::nullopt;
}

#endif
