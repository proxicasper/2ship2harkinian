#include "VideoRecorder.h"
#include "PhotoAlbum.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <deque>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <spdlog/fmt/fmt.h>
#include <spdlog/spdlog.h>
#include <libultraship/libultraship.h>
#include <fast/Picture.h>
#include "2s2h/BenPort.h"

// Both by lieff, public domain.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#include "mp4/minih264e.h" // its code is built in VideoEncoder.c: the two share helper names
#define MINIMP4_IMPLEMENTATION
#include "mp4/minimp4.h"
#include <opus.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace fs = std::filesystem;

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kRate = 60;
constexpr unsigned kClock = 90000; // what an MP4 counts time in, per second
constexpr size_t kMostWaiting = 8;
constexpr int kCoverWidth = 480;
constexpr int kEncoderThreads = 4;
// Marks our own part at the end of the file, which players skip.
constexpr uint8_t kCoverId[16] = { 0x63, 0x61, 0x73, 0x70, 0x65, 0x72, 0x73, 0x2D,
                                   0x32, 0x73, 0x68, 0x69, 0x70, 0x2D, 0x68, 0x75 };

constexpr int kSoundIn = 32000;  // what the game makes
constexpr int kSoundOut = 48000; // what Opus takes
constexpr int kSoundPiece = 960; // 20 ms, one Opus packet

void PutNumber(std::vector<uint8_t>& out, uint32_t n);

// Opus in an MP4 (as browsers and players read it): the sample description minimp4 can't write.
std::vector<uint8_t> OpusEntry(int preSkip) {
    std::vector<uint8_t> e;
    PutNumber(e, 36 + 19);
    e.insert(e.end(), { 'O', 'p', 'u', 's', 0, 0, 0, 0, 0, 0, 0, 1 }); // reserved, data reference 1
    e.insert(e.end(), 8, 0);
    e.insert(e.end(), { 0, 2, 0, 16, 0, 0, 0, 0 }); // 2 channels, 16 bits
    PutNumber(e, (uint32_t)kSoundOut << 16);
    PutNumber(e, 19);
    e.insert(e.end(), { 'd', 'O', 'p', 's', 0, 2, (uint8_t)(preSkip >> 8), (uint8_t)preSkip });
    PutNumber(e, kSoundOut);
    e.insert(e.end(), { 0, 0, 0 }); // no gain, channel mapping family 0
    return e;
}

uint32_t Number(const uint8_t* at) {
    return (uint32_t)at[0] << 24 | (uint32_t)at[1] << 16 | (uint32_t)at[2] << 8 | at[3];
}

// The boxes from `at`, with every 'mp4a' sample description swapped for `entry` and the boxes around it resized.
bool SwapEntry(const uint8_t* at, size_t size, const std::vector<uint8_t>& entry, std::vector<uint8_t>& out) {
    while (size >= 8) {
        const uint32_t length = Number(at);
        if (length < 8 || length > size) {
            return false;
        }
        const std::string type(reinterpret_cast<const char*>(at + 4), 4);
        const bool holder = type == "moov" || type == "trak" || type == "mdia" || type == "minf" || type == "stbl";
        if (type == "mp4a") {
            out.insert(out.end(), entry.begin(), entry.end());
        } else if (holder || (type == "stsd" && length >= 16)) {
            const size_t head = holder ? 8 : 16;
            std::vector<uint8_t> inside(at, at + head);
            if (!SwapEntry(at + head, length - head, entry, inside)) {
                return false;
            }
            const uint32_t now = (uint32_t)inside.size();
            inside[0] = (uint8_t)(now >> 24), inside[1] = (uint8_t)(now >> 16), inside[2] = (uint8_t)(now >> 8),
            inside[3] = (uint8_t)now;
            out.insert(out.end(), inside.begin(), inside.end());
        } else {
            out.insert(out.end(), at, at + length);
        }
        at += length;
        size -= length;
    }
    return size == 0;
}

struct Picture {
    std::vector<uint8_t> rgba;
    int64_t number = 0;
};

std::string Text(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

void PutNumber(std::vector<uint8_t>& out, uint32_t n) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back((uint8_t)(n >> shift));
    }
}

fs::path NewName() {
    const std::time_t now = std::time(nullptr);
    char stamp[32] = {};
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H.%M.%S", std::localtime(&now));
    const fs::path folder = VideoRecorder::Folder();
    fs::path path = folder / fmt::format("Video {}.mp4", stamp);
    std::error_code ec;
    for (int i = 2; fs::exists(path, ec) || fs::exists(fs::path(path).replace_extension(".part"), ec); i++) {
        path = folder / fmt::format("Video {} ({}).mp4", stamp, i);
    }
    return path;
}

// Every job on a thread of its own, the last one on this one.
void RunJobs(void*, void (*job)(void*), void* data[], int count) {
    std::array<std::future<void>, kEncoderThreads> others;
    for (int i = 0; i + 1 < count; i++) {
        others[i] = std::async(std::launch::async, job, data[i]);
    }
    job(data[count - 1]);
    for (int i = 0; i + 1 < count; i++) {
        others[i].get();
    }
}

class Film {
  public:
    Film(uint32_t width, uint32_t height)
        : mWidth((int)width), mHeight((int)height), mPath(NewName()),
          mPartial(fs::path(mPath).replace_extension(".part")), mThread([this] { Work(); }) {
    }

    ~Film() {
        Finish();
    }

    /// The number of the picture being drawn now, or -1 if there is one for this moment already or no room.
    int64_t Next() {
        const Clock::time_point now = Clock::now();
        if (mLast < 0) {
            mStart = now;
        }
        // Pictures come a little early or late: whichever moment is nearest, and the next one in line if it nearly is.
        const double moment = std::chrono::duration<double>(now - mStart).count() * kRate;
        const int64_t number = mLast >= 0 && moment > (double)mLast + 0.3 && moment < (double)mLast + 1.75
                                   ? mLast + 1
                                   : (int64_t)std::llround(moment);
        std::lock_guard lock(mMutex);
        if (number <= mLast || mWaiting.size() + mAsked >= kMostWaiting || mFailed) {
            return -1;
        }
        mAsked++;
        return mLast = number;
    }

    void Add(const uint8_t* rgba, int64_t number) {
        Picture picture;
        {
            std::lock_guard lock(mMutex);
            mAsked -= std::min<size_t>(mAsked, 1);
            if (!mSpare.empty()) {
                picture = std::move(mSpare.back());
                mSpare.pop_back();
            }
        }
        picture.rgba.resize((size_t)mWidth * mHeight * 4);
        std::memcpy(picture.rgba.data(), rgba, picture.rgba.size());
        picture.number = number;
        {
            std::lock_guard lock(mMutex);
            mWaiting.push_back(std::move(picture));
        }
        mChanged.notify_one();
    }

    /// The game's sound, 32 kHz stereo, from the moment the first picture was taken.
    void AddSound(const int16_t* stereo, size_t frames) {
        std::lock_guard lock(mMutex);
        if (mLast < 0 || mClosed || mSound.size() > (size_t)kSoundIn * 2 * 10) {
            return;
        }
        // When the game slows down, it makes too little sound. Silence fills the gap, so the rest stays in time.
        const int64_t due = (int64_t)(std::chrono::duration<double>(Clock::now() - mStart).count() * kSoundIn);
        if (const int64_t missing = due - mSoundFrames - (int64_t)frames; missing > kSoundIn / 8) {
            mSound.insert(mSound.end(), (size_t)missing * 2, 0);
            mSoundFrames += missing;
        }
        mSound.insert(mSound.end(), stereo, stereo + frames * 2);
        mSoundFrames += (int64_t)frames;
    }

    void Close() {
        {
            std::lock_guard lock(mMutex);
            mClosed = true;
        }
        mChanged.notify_one();
    }

    void Finish() {
        Close();
        if (mThread.joinable()) {
            mThread.join();
        }
    }

    bool Done() const {
        return mDone;
    }
    bool Failed() const {
        return mFailed;
    }
    double Seconds() const {
        return mLast < 0 ? 0.0 : std::chrono::duration<double>(Clock::now() - mStart).count();
    }
    /// Once it's done.
    const std::string& Result() const {
        return mResult;
    }

  private:
    void Work() {
        mOut.open(mPartial, std::ios::binary | std::ios::trunc);
        const bool good = mOut.is_open() && Begin() && Encode();
        mFailed = !good;
        const bool whole = End() && good && mCount > 0;
        mOut.close();
        std::error_code ec;
        if (whole && !mOut.fail()) {
            fs::rename(mPartial, mPath, ec);
            if (!ec) {
                SPDLOG_INFO("Video: {} pictures in {:.1f} s, {:.1f} ms each, {} MB", mCount, (double)mEnd / kRate,
                            mBusy * 1000.0 / (double)mCount, fs::file_size(mPath, ec) / 1000000);
                mResult = fmt::format("Saved {} ({} x {})", Text(mPath.filename()), mWidth, mHeight);
            }
        }
        if (mResult.empty()) {
            fs::remove(mPartial, ec);
            mResult = mCount == 0 && good ? "That was too short for a video."
                                          : "Couldn't save the video. Is there room left where the game is?";
        }
        mDone = true;
    }

    bool Begin() {
        H264E_create_param_t create = {};
        create.width = mWidth;
        create.height = mHeight;
        create.gop = kRate; // one picture a second stands by itself, so players can jump there
        create.const_input_flag = 1;
        create.fine_rate_control_flag = 0;
        create.vbv_size_bytes = 0;
        create.max_threads = kEncoderThreads;
        create.run_func_in_thread = RunJobs;
        int persist = 0, scratch = 0;
        if (H264E_sizeof(&create, &persist, &scratch) != 0) {
            return false;
        }
        mEncoder.reset(static_cast<uint8_t*>(::operator new((size_t)persist, std::align_val_t(64))));
        mScratch.reset(static_cast<uint8_t*>(::operator new((size_t)scratch, std::align_val_t(64))));
        if (H264E_init(Encoder(), &create) != 0) {
            return false;
        }
        mMux = MP4E_open(0, 0, this, Write);
        if (mMux == nullptr || mp4_h26x_write_init(&mWriter, mMux, mWidth, mHeight, 0) != MP4E_STATUS_OK) {
            return false;
        }
        int error = 0;
        mOpus = opus_encoder_create(kSoundOut, 2, OPUS_APPLICATION_AUDIO, &error);
        if (mOpus == nullptr || error != OPUS_OK) {
            return true; // a film without sound is still a film
        }
        opus_encoder_ctl(mOpus, OPUS_SET_BITRATE(160000));
        opus_encoder_ctl(mOpus, OPUS_GET_LOOKAHEAD(&mPreSkip));
        MP4E_track_t track = {};
        track.object_type_indication = MP4_OBJECT_TYPE_AUDIO_ISO_IEC_14496_3; // swapped for Opus at the end
        std::memcpy(track.language, "und", 4);
        track.track_media_kind = e_audio;
        track.time_scale = kSoundOut;
        track.default_duration = kSoundPiece;
        track.u.a.channelcount = 2;
        track.u.a.samplerate_hz = kSoundOut;
        mSoundTrack = MP4E_add_track(mMux, &track);
        return true;
    }

    bool Encode() {
        std::vector<uint8_t> coded; // the last picture, until it's known how long it stays
        int64_t shown = 0;
        auto put = [&](int64_t until) {
            mCount += 1;
            mEnd = until;
            return mp4_h26x_write_nal(&mWriter, coded.data(), (int)coded.size(),
                                      (unsigned)((until - shown) * (kClock / kRate))) == MP4E_STATUS_OK &&
                   mOut.good();
        };
        while (true) {
            Picture picture;
            {
                std::unique_lock lock(mMutex);
                mChanged.wait(lock, [&] { return mClosed || !mWaiting.empty(); });
                if (mWaiting.empty()) {
                    break;
                }
                picture = std::move(mWaiting.front());
                mWaiting.pop_front();
            }
            const Clock::time_point from = Clock::now();
            TakeSound(false);
            if (!coded.empty() && !put(picture.number)) {
                mFailed = true;
                return false;
            }
            if (mCover.empty()) {
                MakeCover(picture.rgba);
            }
            ToYuv(picture.rgba);
            H264E_io_yuv_t yuv = {};
            for (int i = 0; i < 3; i++) {
                yuv.yuv[i] = mYuv[i].data();
                yuv.stride[i] = i == 0 ? mWidth : mWidth / 2;
            }
            H264E_run_param_t run = {};
            run.encode_speed = H264E_SPEED_FASTEST;
            run.frame_type = H264E_FRAME_TYPE_DEFAULT;
            run.qp_min = run.qp_max = kQuality;
            uint8_t* data = nullptr;
            int size = 0;
            if (H264E_encode(Encoder(), reinterpret_cast<H264E_scratch_t*>(mScratch.get()), &run, &yuv, &data, &size) !=
                    0 ||
                size <= 0) {
                mFailed = true;
                return false;
            }
            coded.assign(data, data + size);
            shown = picture.number;
            mBusy += std::chrono::duration<double>(Clock::now() - from).count();
            std::lock_guard lock(mMutex);
            mSpare.push_back(std::move(picture));
        }
        const bool last = coded.empty() || put(shown + 1);
        TakeSound(true);
        return last;
    }

    // Turns what the game played into 48 kHz (smooth curves through the 32 kHz points) and into Opus packets.
    void TakeSound(bool all) {
        std::vector<int16_t> fresh;
        {
            std::lock_guard lock(mMutex);
            fresh.swap(mSound);
        }
        if (mOpus == nullptr || mSoundTrack < 0) {
            return;
        }
        for (int16_t v : fresh) {
            mIn.push_back(v / 32768.0f);
        }
        const size_t frames = mIn.size() / 2;
        while (mAt + 2.0 < (double)frames) {
            const size_t i = (size_t)mAt;
            const float t = (float)(mAt - (double)i);
            for (int c = 0; c < 2; c++) {
                const float a = mIn[(i > 0 ? i - 1 : 0) * 2 + c], b = mIn[i * 2 + c], d = mIn[(i + 1) * 2 + c],
                            e = mIn[(i + 2) * 2 + c];
                mOut48.push_back(b + 0.5f * t * (d - a + t * (2.0f * a - 5.0f * b + 4.0f * d - e + t * (3.0f * (b - d) + e - a))));
            }
            mAt += (double)kSoundIn / kSoundOut;
        }
        if (const size_t used = mAt >= 1.0 ? (size_t)mAt - 1 : 0; used > 0) {
            mIn.erase(mIn.begin(), mIn.begin() + used * 2);
            mAt -= (double)used;
        }
        if (all && !mOut48.empty()) {
            mOut48.resize((mOut48.size() / (kSoundPiece * 2) + 1) * kSoundPiece * 2, 0.0f);
        }
        uint8_t packet[4000];
        size_t from = 0;
        while (mOut48.size() - from >= kSoundPiece * 2) {
            const opus_int32 bytes = opus_encode_float(mOpus, &mOut48[from], kSoundPiece, packet, sizeof(packet));
            from += kSoundPiece * 2;
            if (bytes > 0) {
                MP4E_put_sample(mMux, mSoundTrack, packet, bytes, kSoundPiece, MP4E_SAMPLE_RANDOM_ACCESS);
            }
        }
        mOut48.erase(mOut48.begin(), mOut48.begin() + from);
    }

    bool End() {
        bool good = true;
        if (mMux != nullptr) {
            good = MP4E_close(mMux) == MP4E_STATUS_OK;
            mp4_h26x_write_close(&mWriter);
            mMux = nullptr;
        }
        if (mOpus != nullptr) {
            opus_encoder_destroy(mOpus);
            mOpus = nullptr;
            std::vector<uint8_t> moov;
            if (good && mSoundTrack >= 0 && !mMoov.empty() &&
                SwapEntry(mMoov.data(), mMoov.size(), OpusEntry(mPreSkip), moov)) {
                good = Write(mMoovAt, moov.data(), moov.size(), this) == 0;
            }
        }
        std::vector<uint8_t> box;
        PutNumber(box, (uint32_t)(8 + sizeof(kCoverId) + 4 + mCover.size()));
        box.insert(box.end(), { 'u', 'u', 'i', 'd' });
        box.insert(box.end(), std::begin(kCoverId), std::end(kCoverId));
        PutNumber(box, (uint32_t)(mEnd * 1000 / kRate));
        box.insert(box.end(), mCover.begin(), mCover.end());
        mOut.seekp(0, std::ios::end);
        mOut.write(reinterpret_cast<const char*>(box.data()), (std::streamsize)box.size());
        return good && mOut.good();
    }

    static int Write(int64_t at, const void* data, size_t size, void* film) {
        Film* self = static_cast<Film*>(film);
        std::ofstream& out = self->mOut;
        // Kept to fix up afterwards: minimp4 writes the whole index ('moov') in one go, last.
        if (size >= 8 && std::memcmp(static_cast<const uint8_t*>(data) + 4, "moov", 4) == 0) {
            self->mMoov.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
            self->mMoovAt = at;
        }
        out.seekp(at);
        out.write(static_cast<const char*>(data), (std::streamsize)size);
        return out.good() ? 0 : 1;
    }

    // Video range; HD players expect BT.709, smaller ones BT.601.
    void ToYuv(const std::vector<uint8_t>& rgba) {
        const bool hd = mHeight >= 720;
        const int yr = hd ? 11966 : 16829, yg = hd ? 40254 : 33039, yb = hd ? 4064 : 6416;
        const int ur = hd ? -6596 : -9714, ug = hd ? -22189 : -19070, ub = 28784;
        const int vr = 28784, vg = hd ? -26145 : -24103, vb = hd ? -2639 : -4681;
        mYuv[0].resize((size_t)mWidth * mHeight);
        mYuv[1].resize((size_t)(mWidth / 2) * (mHeight / 2));
        mYuv[2].resize(mYuv[1].size());
        for (int y = 0; y < mHeight; y++) {
            const uint8_t* from = &rgba[(size_t)y * mWidth * 4];
            uint8_t* to = &mYuv[0][(size_t)y * mWidth];
            for (int x = 0; x < mWidth; x++) {
                to[x] = (uint8_t)((from[x * 4] * yr + from[x * 4 + 1] * yg + from[x * 4 + 2] * yb + (16 << 16) + 32768) >>
                                  16);
            }
        }
        for (int y = 0; y < mHeight / 2; y++) {
            const uint8_t* a = &rgba[(size_t)y * 2 * mWidth * 4];
            const uint8_t* b = a + (size_t)mWidth * 4;
            uint8_t* u = &mYuv[1][(size_t)y * (mWidth / 2)];
            uint8_t* v = &mYuv[2][(size_t)y * (mWidth / 2)];
            for (int x = 0; x < mWidth / 2; x++, a += 8, b += 8) {
                const int red = a[0] + a[4] + b[0] + b[4], green = a[1] + a[5] + b[1] + b[5],
                          blue = a[2] + a[6] + b[2] + b[6];
                constexpr int kMiddle = (128 << 18) + (1 << 17);
                u[x] = (uint8_t)((red * ur + green * ug + blue * ub + kMiddle) >> 18);
                v[x] = (uint8_t)((red * vr + green * vg + blue * vb + kMiddle) >> 18);
            }
        }
    }

    void MakeCover(const std::vector<uint8_t>& rgba) {
        const int step = std::max(mWidth / kCoverWidth, 1), width = mWidth / step, height = mHeight / step;
        std::vector<uint8_t> shrunk((size_t)width * height * 4);
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                for (int c = 0; c < 4; c++) {
                    int sum = 0;
                    for (int dy = 0; dy < step; dy++) {
                        for (int dx = 0; dx < step; dx++) {
                            sum += rgba[((size_t)(y * step + dy) * mWidth + x * step + dx) * 4 + c];
                        }
                    }
                    shrunk[((size_t)y * width + x) * 4 + c] = (uint8_t)(sum / (step * step));
                }
            }
        }
        mCover = PhotoAlbum::Png(shrunk, (uint32_t)width, (uint32_t)height);
    }

    H264E_persist_t* Encoder() {
        return reinterpret_cast<H264E_persist_t*>(mEncoder.get());
    }

    static constexpr int kQuality = 22; // 10 is the best and largest, 51 the worst

    struct Free {
        void operator()(uint8_t* memory) const {
            ::operator delete(memory, std::align_val_t(64));
        }
    };

    const int mWidth, mHeight;
    const fs::path mPath, mPartial;
    Clock::time_point mStart;
    int64_t mLast = -1;

    std::mutex mMutex;
    std::condition_variable mChanged;
    std::deque<Picture> mWaiting;
    std::vector<Picture> mSpare;
    size_t mAsked = 0;
    bool mClosed = false;
    std::atomic<bool> mFailed = false, mDone = false;

    // Only the thread's own:
    std::ofstream mOut;
    std::unique_ptr<uint8_t, Free> mEncoder, mScratch;
    MP4E_mux_t* mMux = nullptr;
    mp4_h26x_writer_t mWriter = {};
    std::vector<uint8_t> mYuv[3], mCover;
    std::vector<int16_t> mSound; // under mMutex
    int64_t mSoundFrames = 0;    // under mMutex: how many there were so far
    OpusEncoder* mOpus = nullptr;
    int mSoundTrack = -1, mPreSkip = 312;
    std::vector<float> mIn, mOut48;
    double mAt = 0.0;
    std::vector<uint8_t> mMoov;
    int64_t mMoovAt = 0;
    int64_t mCount = 0, mEnd = 0;
    double mBusy = 0.0;
    std::string mResult;

    std::thread mThread; // last, so all of the above is there when it starts
};

std::shared_ptr<Film> sFilm;                  // the one being made
std::vector<std::shared_ptr<Film>> sFinishing; // still being written
std::string sNews;
std::mutex sSoundMutex;
std::shared_ptr<Film> sListening; // under sSoundMutex: who gets the game's sound

} // namespace

void VideoRecorder::Sound(const int16_t* stereo, size_t frames) {
    std::lock_guard lock(sSoundMutex);
    if (sListening != nullptr) {
        sListening->AddSound(stereo, frames);
    }
}

fs::path VideoRecorder::Folder() {
    const fs::path folder = Ship::Context::GetPathRelativeToAppDirectory("videos", appShortName);
    std::error_code ec;
    fs::create_directories(folder, ec);
    return folder;
}

void VideoRecorder::Start(uint32_t width, uint32_t height) {
    Fast::FilmRequest& request = Fast::GetFilmRequest();
    if (sFilm != nullptr || request.width != 0) {
        return;
    }
    // Colour is kept for every second pixel, so both have to be even.
    width &= ~1u;
    height &= ~1u;
    if (width < 64 || height < 64) {
        return;
    }
    sFilm = std::make_shared<Film>(width, height);
    {
        std::lock_guard lock(sSoundMutex);
        sListening = sFilm;
    }
    request.width = width;
    request.height = height;
    request.next = [film = sFilm] { return film->Next(); };
    request.picture = [film = sFilm](const uint8_t* rgba, int64_t number) {
        if (rgba != nullptr) {
            film->Add(rgba, number);
        } else if (film == sFilm) {
            Stop();
            sNews = "The graphics card couldn't hand over the picture, so the video was stopped.";
        }
    };
    request.ended = [film = sFilm] { film->Close(); };
}

void VideoRecorder::Stop() {
    if (sFilm == nullptr) {
        return;
    }
    Fast::GetFilmRequest().ending = true;
    {
        std::lock_guard lock(sSoundMutex);
        sListening = nullptr;
    }
    sFinishing.push_back(std::move(sFilm));
    sFilm = nullptr;
}

void VideoRecorder::Finish() {
    Stop();
    for (const std::shared_ptr<Film>& film : sFinishing) {
        film->Finish();
    }
    sFinishing.clear();
    Fast::GetFilmRequest() = {};
}

bool VideoRecorder::IsRecording() {
    return sFilm != nullptr;
}

double VideoRecorder::Seconds() {
    return sFilm != nullptr ? sFilm->Seconds() : 0.0;
}

std::string VideoRecorder::News() {
    if (sFilm != nullptr && sFilm->Failed()) {
        Stop();
    }
    for (auto it = sFinishing.begin(); it != sFinishing.end();) {
        if ((*it)->Done()) {
            if (sNews.empty()) {
                sNews = (*it)->Result();
            }
            it = sFinishing.erase(it);
        } else {
            ++it;
        }
    }
    return std::exchange(sNews, {});
}

bool VideoRecorder::ReadCover(const fs::path& video, std::vector<uint8_t>& png, double& seconds) {
    std::ifstream in(video, std::ios::binary | std::ios::ate);
    const uint64_t whole = in ? (uint64_t)in.tellg() : 0;
    auto number = [](const uint8_t* at) {
        return (uint32_t)at[0] << 24 | (uint32_t)at[1] << 16 | (uint32_t)at[2] << 8 | at[3];
    };
    uint64_t at = 0;
    for (int part = 0; part < 64 && at + 28 <= whole; part++) {
        uint8_t head[28];
        in.seekg((std::streamoff)at);
        if (!in.read(reinterpret_cast<char*>(head), sizeof(head))) {
            return false;
        }
        uint64_t size = number(head);
        if (size == 1) {
            size = (uint64_t)number(head + 8) << 32 | number(head + 12);
        }
        if (size < 8 || size > whole - at) {
            return false;
        }
        if (std::memcmp(head + 4, "uuid", 4) == 0 && std::memcmp(head + 8, kCoverId, sizeof(kCoverId)) == 0) {
            if (size < sizeof(head) || size > 16000000) {
                return false;
            }
            seconds = number(head + 24) / 1000.0;
            png.resize(size - sizeof(head));
            return !png.empty() && (bool)in.read(reinterpret_cast<char*>(png.data()), (std::streamsize)png.size());
        }
        at += size;
    }
    return false;
}
