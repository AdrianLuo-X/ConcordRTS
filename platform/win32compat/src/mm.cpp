// ConcordRTS Win32 compatibility layer: winmm subset on SDL3 audio.
// Implements the MCI "waveaudio" string commands the game uses
// (open/play/stop/pause/resume/seek/close/status/setaudio/set) and PlaySoundW.
#include "internal.h"
#include <algorithm>
#include <cmath>
#include <cwctype>

namespace w32 {
namespace {
SDL_AudioDeviceID gDevice = 0;
std::mutex& gAudioInitLock = *new std::mutex;
}

void ensureSdlAudio() {
    std::lock_guard guard(gAudioInitLock);
    if (gDevice) return;
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        SDL_Log("ConcordRTS: SDL audio init failed: %s", SDL_GetError());
        return;
    }
    gDevice = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
    if (!gDevice) SDL_Log("ConcordRTS: SDL_OpenAudioDevice failed: %s", SDL_GetError());
}

namespace {
struct WaveData {
    SDL_AudioSpec spec{};
    std::vector<std::uint8_t> bytes;
    int frameBytes() const { return SDL_AUDIO_FRAMESIZE(spec); }
    std::uint64_t lengthMs() const {
        const int frame = frameBytes();
        if (frame <= 0 || spec.freq <= 0) return 0;
        return static_cast<std::uint64_t>(bytes.size() / frame) * 1000ull / static_cast<std::uint64_t>(spec.freq);
    }
};

std::shared_ptr<WaveData> loadWave(const std::wstring& path) {
    const std::string utf8 = toUtf8(path);
    SDL_AudioSpec spec{};
    Uint8* buffer = nullptr;
    Uint32 length = 0;
    if (!SDL_LoadWAV(utf8.c_str(), &spec, &buffer, &length)) return nullptr;
    auto wave = std::make_shared<WaveData>();
    wave->spec = spec;
    wave->bytes.assign(buffer, buffer + length);
    SDL_free(buffer);
    return wave;
}

// One playing sound: a stream bound to the shared device. SDL mixes all
// bound streams.
struct Voice {
    std::shared_ptr<WaveData> wave;
    SDL_AudioStream* stream = nullptr;
    std::size_t startByte = 0; // where the current play began
    std::size_t endByte = 0;   // exclusive
    std::size_t queuedAt = 0;  // bytes put for this play
    bool playing = false;
    bool paused = false;
    std::size_t pausedPosition = 0;
    float gain = 1.0f;

    bool open(std::shared_ptr<WaveData> data) {
        wave = std::move(data);
        ensureSdlAudio();
        if (!gDevice) return false;
        SDL_AudioSpec deviceSpec{};
        SDL_GetAudioDeviceFormat(gDevice, &deviceSpec, nullptr);
        stream = SDL_CreateAudioStream(&wave->spec, &deviceSpec);
        if (!stream) return false;
        SDL_SetAudioStreamGain(stream, gain);
        if (!SDL_BindAudioStream(gDevice, stream)) { SDL_DestroyAudioStream(stream); stream = nullptr; return false; }
        return true;
    }
    void close() {
        if (stream) SDL_DestroyAudioStream(stream);
        stream = nullptr;
        playing = false;
    }
    std::size_t alignBytes(std::size_t value) const {
        const std::size_t frame = static_cast<std::size_t>(std::max(1, wave->frameBytes()));
        return std::min(wave->bytes.size(), value / frame * frame);
    }
    std::size_t bytesForMs(std::uint64_t ms) const {
        return alignBytes(static_cast<std::size_t>(ms * static_cast<std::uint64_t>(wave->spec.freq) / 1000ull) * wave->frameBytes());
    }
    std::uint64_t msForBytes(std::size_t bytes) const {
        const int frame = std::max(1, wave->frameBytes());
        return wave->spec.freq > 0 ? static_cast<std::uint64_t>(bytes / frame) * 1000ull / static_cast<std::uint64_t>(wave->spec.freq) : 0;
    }
    // Current byte position in the wave.
    std::size_t position() const {
        if (!stream) return 0;
        if (paused) return pausedPosition;
        if (!playing) return pausedPosition;
        const int queued = std::max(0, SDL_GetAudioStreamQueued(stream));
        const std::size_t played = queuedAt > static_cast<std::size_t>(queued) ? queuedAt - static_cast<std::size_t>(queued) : 0;
        return alignBytes(startByte + played);
    }
    bool isPlaying() {
        if (!playing || paused || !stream) return false;
        if (SDL_GetAudioStreamQueued(stream) > 0) return true;
        // Drained: MCI reports "stopped" at the end position.
        playing = false;
        pausedPosition = endByte;
        return false;
    }
    void play(std::size_t from, std::size_t to) {
        if (!stream) return;
        SDL_ClearAudioStream(stream);
        startByte = alignBytes(from);
        endByte = std::max(startByte, alignBytes(to));
        queuedAt = endByte - startByte;
        if (queuedAt) SDL_PutAudioStreamData(stream, wave->bytes.data() + startByte, static_cast<int>(queuedAt));
        SDL_FlushAudioStream(stream);
        playing = queuedAt > 0;
        paused = false;
        pausedPosition = playing ? startByte : endByte;
    }
    void stop() {
        if (!stream) return;
        pausedPosition = position();
        SDL_ClearAudioStream(stream);
        playing = false;
        paused = false;
    }
    void pause() {
        if (!stream || !playing || paused) return;
        pausedPosition = position();
        SDL_ClearAudioStream(stream);
        paused = true;
    }
    void resume() {
        if (!stream || !paused) return;
        const std::size_t end = endByte;
        paused = false;
        play(pausedPosition, end);
    }
    void setGain(float value) {
        gain = std::clamp(value, 0.0f, 1.0f);
        if (stream) SDL_SetAudioStreamGain(stream, gain);
    }
};

struct McDevice {
    MCIDEVICEID id = 0;
    std::wstring alias;
    std::wstring path;
    Voice voice;
};

std::recursive_mutex& gMciLock = *new std::recursive_mutex;
std::map<std::wstring, std::unique_ptr<McDevice>>& devices() {
    static auto* map = new std::map<std::wstring, std::unique_ptr<McDevice>>;
    return *map;
}
MCIDEVICEID gNextId = 1;

std::wstring lower(std::wstring text) {
    for (auto& c : text) c = static_cast<wchar_t>(std::towlower(c));
    return text;
}
std::vector<std::wstring> tokenize(const wchar_t* command) {
    std::vector<std::wstring> tokens;
    const wchar_t* p = command;
    while (*p) {
        while (*p && std::iswspace(*p)) ++p;
        if (!*p) break;
        std::wstring token;
        if (*p == L'"') {
            ++p;
            while (*p && *p != L'"') token += *p++;
            if (*p == L'"') ++p;
        } else {
            while (*p && !std::iswspace(*p)) token += *p++;
        }
        tokens.push_back(std::move(token));
    }
    return tokens;
}
MCIERROR writeResult(LPWSTR out, UINT length, const std::wstring& text) {
    if (!out || length == 0) return 0;
    if (text.size() + 1 > length) {
        std::wmemcpy(out, text.c_str(), length - 1);
        out[length - 1] = 0;
        return MCIERR_BASE + 30; // MCIERR_PARAM_OVERFLOW
    }
    std::wmemcpy(out, text.c_str(), text.size() + 1);
    return 0;
}
McDevice* findDevice(const std::wstring& name) {
    auto& map = devices();
    const auto found = map.find(lower(name));
    return found == map.end() ? nullptr : found->second.get();
}
bool parseNumber(const std::wstring& text, std::uint64_t& value) {
    if (text.empty()) return false;
    wchar_t* end = nullptr;
    const unsigned long long parsed = std::wcstoull(text.c_str(), &end, 10);
    if (!end || *end) return false;
    value = parsed;
    return true;
}
void waitUntilStopped(McDevice* device) {
    while (true) {
        {
            std::lock_guard guard(gMciLock);
            if (!device->voice.isPlaying()) return;
        }
        SDL_Delay(5);
    }
}
} // namespace
} // namespace w32

using namespace w32;

MCIERROR mciSendStringW(LPCWSTR command, LPWSTR returnString, UINT returnLength, HWND) {
    if (returnString && returnLength) returnString[0] = 0;
    if (!command) return MCIERR_MISSING_PARAMETER;
    const auto tokens = tokenize(command);
    if (tokens.empty()) return MCIERR_UNRECOGNIZED_COMMAND;
    const std::wstring verb = lower(tokens[0]);
    std::unique_lock guard(gMciLock);

    if (verb == L"open") {
        if (tokens.size() < 2) return MCIERR_MISSING_PARAMETER;
        std::wstring path = tokens[1], alias, type;
        for (std::size_t i = 2; i < tokens.size(); ++i) {
            const std::wstring key = lower(tokens[i]);
            if (key == L"alias" && i + 1 < tokens.size()) alias = tokens[++i];
            else if (key == L"type" && i + 1 < tokens.size()) type = lower(tokens[++i]);
            else if (key == L"shareable" || key == L"wait" || key == L"notify") continue;
            else return MCIERR_UNRECOGNIZED_KEYWORD;
        }
        if (!type.empty() && type != L"waveaudio" && type != L"mpegvideo") return MCIERR_INVALID_DEVICE_NAME;
        if (alias.empty()) alias = path;
        if (findDevice(alias)) return MCIERR_DUPLICATE_ALIAS;
        auto wave = loadWave(path);
        if (!wave) return MCIERR_FILE_NOT_FOUND;
        auto device = std::make_unique<McDevice>();
        device->alias = alias;
        device->path = path;
        if (!device->voice.open(std::move(wave))) return MCIERR_HARDWARE;
        device->id = gNextId++;
        const MCIDEVICEID id = device->id;
        devices()[lower(alias)] = std::move(device);
        return writeResult(returnString, returnLength, std::to_wstring(id));
    }

    if (verb == L"close" && tokens.size() >= 2 && lower(tokens[1]) == L"all") {
        for (auto& [name, device] : devices()) device->voice.close();
        devices().clear();
        return 0;
    }
    if (tokens.size() < 2) return MCIERR_MISSING_PARAMETER;
    McDevice* device = findDevice(tokens[1]);
    if (!device) return MCIERR_INVALID_DEVICE_NAME;
    Voice& voice = device->voice;
    const std::size_t total = voice.wave->bytes.size();

    if (verb == L"close") {
        voice.close();
        devices().erase(lower(tokens[1]));
        return 0;
    }
    if (verb == L"play") {
        std::size_t from = voice.position(), to = total;
        if (!voice.playing || from >= total) from = voice.pausedPosition >= total ? 0 : voice.pausedPosition;
        bool wait = false;
        for (std::size_t i = 2; i < tokens.size(); ++i) {
            const std::wstring key = lower(tokens[i]);
            std::uint64_t value = 0;
            if ((key == L"from" || key == L"to") && i + 1 < tokens.size()) {
                if (!parseNumber(tokens[++i], value)) return MCIERR_BASE + 4; // MCIERR_BAD_INTEGER
                (key == L"from" ? from : to) = voice.bytesForMs(value);
            } else if (key == L"wait") wait = true;
            else if (key == L"notify" || key == L"repeat") continue;
            else return MCIERR_UNRECOGNIZED_KEYWORD;
        }
        voice.play(from, to);
        if (wait) { guard.unlock(); waitUntilStopped(device); }
        return 0;
    }
    if (verb == L"stop") { voice.stop(); return 0; }
    if (verb == L"pause") { voice.pause(); return 0; }
    if (verb == L"resume") { voice.resume(); return 0; }
    if (verb == L"seek") {
        if (tokens.size() < 4 || lower(tokens[2]) != L"to") return MCIERR_MISSING_PARAMETER;
        const std::wstring target = lower(tokens[3]);
        voice.stop();
        if (target == L"start") voice.pausedPosition = 0;
        else if (target == L"end") voice.pausedPosition = total;
        else {
            std::uint64_t value = 0;
            if (!parseNumber(target, value)) return MCIERR_BASE + 4;
            voice.pausedPosition = voice.bytesForMs(value);
        }
        return 0;
    }
    if (verb == L"status") {
        if (tokens.size() < 3) return MCIERR_MISSING_PARAMETER;
        const std::wstring item = lower(tokens[2]);
        if (item == L"mode") {
            const wchar_t* mode = voice.paused ? L"paused" : voice.isPlaying() ? L"playing" : L"stopped";
            return writeResult(returnString, returnLength, mode);
        }
        if (item == L"position") return writeResult(returnString, returnLength, std::to_wstring(voice.msForBytes(voice.position())));
        if (item == L"length") return writeResult(returnString, returnLength, std::to_wstring(voice.wave->lengthMs()));
        if (item == L"ready") return writeResult(returnString, returnLength, L"true");
        if (item == L"volume") return writeResult(returnString, returnLength, std::to_wstring(static_cast<int>(std::lround(voice.gain * 1000))));
        if (item == L"time" ) return writeResult(returnString, returnLength, L"milliseconds");
        return MCIERR_UNRECOGNIZED_KEYWORD;
    }
    if (verb == L"setaudio") {
        // setaudio X volume to N  (0..1000)
        for (std::size_t i = 2; i + 2 < tokens.size() + 0; ++i) {
            if (lower(tokens[i]) == L"volume" && lower(tokens[i + 1]) == L"to") {
                std::uint64_t value = 0;
                if (!parseNumber(tokens[i + 2], value)) return MCIERR_BASE + 4;
                voice.setGain(static_cast<float>(std::min<std::uint64_t>(value, 1000)) / 1000.0f);
                return 0;
            }
        }
        return MCIERR_MISSING_PARAMETER;
    }
    if (verb == L"set") return 0; // time format milliseconds, etc.
    return MCIERR_UNRECOGNIZED_COMMAND;
}

MCIDEVICEID mciGetDeviceIDW(LPCWSTR name) {
    if (!name) return 0;
    std::lock_guard guard(gMciLock);
    McDevice* device = findDevice(name);
    return device ? device->id : 0;
}

BOOL mciGetErrorStringW(MCIERROR error, LPWSTR buffer, UINT length) {
    if (!buffer || !length) return FALSE;
    const std::wstring text = L"MCI error " + std::to_wstring(error);
    writeResult(buffer, length, text);
    return TRUE;
}

// ---------------------------------------------------------------- PlaySound
namespace {
std::mutex& gPlaySoundLock = *new std::mutex;
Voice* gPlaySoundVoice = nullptr;
std::wstring gPlaySoundPath;
std::shared_ptr<WaveData> gPlaySoundWave;
}

BOOL PlaySoundW(LPCWSTR sound, HMODULE, DWORD flags) {
    std::unique_lock guard(gPlaySoundLock);
    if (!sound || (flags & SND_PURGE)) {
        if (gPlaySoundVoice) gPlaySoundVoice->stop();
        return TRUE;
    }
    if (flags & SND_MEMORY) return FALSE;
    if ((flags & SND_NOSTOP) && gPlaySoundVoice && gPlaySoundVoice->isPlaying()) return FALSE;
    const std::wstring path = sound;
    if (path != gPlaySoundPath || !gPlaySoundWave) {
        auto wave = loadWave(path);
        if (!wave) return FALSE;
        gPlaySoundWave = std::move(wave);
        gPlaySoundPath = path;
        if (gPlaySoundVoice) { gPlaySoundVoice->close(); delete gPlaySoundVoice; gPlaySoundVoice = nullptr; }
    }
    if (!gPlaySoundVoice) {
        gPlaySoundVoice = new Voice;
        if (!gPlaySoundVoice->open(gPlaySoundWave)) { delete gPlaySoundVoice; gPlaySoundVoice = nullptr; return FALSE; }
    }
    gPlaySoundVoice->play(0, gPlaySoundWave->bytes.size());
    if (!(flags & SND_ASYNC)) {
        Voice* voice = gPlaySoundVoice;
        while (voice->isPlaying()) { guard.unlock(); SDL_Delay(5); guard.lock(); if (voice != gPlaySoundVoice) break; }
    }
    return TRUE;
}

MMRESULT timeBeginPeriod(UINT) { return TIMERR_NOERROR; }
MMRESULT timeEndPeriod(UINT) { return TIMERR_NOERROR; }
