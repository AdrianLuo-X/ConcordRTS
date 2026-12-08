// SDL3 implementation of RuntimeVoiceAudio for non-Windows platforms.
// Mirrors the XAudio2 graph used on Windows: one source voice per handle with
// its own volume and 2-channel output matrix, mixed into a 48 kHz stereo float
// master that runs the same peak limiter (0.999 ceiling, 6 ms release).
#include "audio/backend/RuntimeVoiceAudio.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace {
constexpr int masterRate = 48000;
constexpr std::uint16_t formatPcm = 1;
constexpr std::uint16_t formatFloat = 3;
constexpr std::int32_t errorInvalidArg = static_cast<std::int32_t>(0x80070057u);
constexpr std::int32_t errorFail = static_cast<std::int32_t>(0x80004005u);

struct PcmFormat {
    std::uint16_t tag = 0, channels = 0, bits = 0, block = 0;
    std::uint32_t rate = 0, bytesPerSecond = 0;
};

std::uint16_t le16(const unsigned char* p) { return p[0] | (unsigned(p[1]) << 8); }
std::uint32_t le32(const unsigned char* p) { return le16(p) | (std::uint32_t(le16(p + 2)) << 16); }

bool readPcm(const std::string& path, PcmFormat& format, std::vector<unsigned char>& pcm) {
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
    if (!file) return false;
    const auto length = file.tellg();
    if (length < 44 || length > 64 * 1024 * 1024) return false;
    std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
    file.seekg(0); if (!file.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) return false;
    if (std::memcmp(bytes.data(), "RIFF", 4) || std::memcmp(bytes.data() + 8, "WAVE", 4)) return false;
    const std::uint64_t end = std::uint64_t(le32(bytes.data() + 4)) + 8;
    if (end > bytes.size() || end < 12) return false;
    bool haveFormat = false, haveData = false;
    for (std::size_t offset = 12; offset + 8 <= end;) {
        const auto count = le32(bytes.data() + offset + 4);
        const auto first = offset + 8;
        if (count > end - first) return false;
        const auto* data = bytes.data() + first;
        if (std::memcmp(bytes.data() + offset, "fmt ", 4) == 0 && !haveFormat) {
            if (count < 16) return false;
            format.tag = le16(data); format.channels = le16(data + 2);
            format.rate = le32(data + 4); format.bytesPerSecond = le32(data + 8);
            format.block = le16(data + 12); format.bits = le16(data + 14);
            haveFormat = true;
        } else if (std::memcmp(bytes.data() + offset, "data", 4) == 0 && !haveData) {
            pcm.assign(data, data + count); haveData = true;
        }
        offset = first + count + (count & 1U);
    }
    const bool validBits = format.tag == formatPcm
        ? (format.bits == 8 || format.bits == 16 || format.bits == 24 || format.bits == 32)
        : format.tag == formatFloat && format.bits == 32;
    // XAUDIO2_MIN_SAMPLE_RATE / XAUDIO2_MAX_SAMPLE_RATE.
    return haveFormat && haveData && !pcm.empty() && validBits
        && format.channels >= 1 && format.channels <= 2
        && format.rate >= 1000 && format.rate <= 200000
        && format.block == format.channels * (format.bits / 8)
        && format.bytesPerSecond == format.rate * format.block
        && pcm.size() % format.block == 0;
}

// Converts to interleaved stereo float at the master rate. Mono is stored on
// both lanes; the output matrix decides where each source channel goes.
bool toMasterStereo(const PcmFormat& format, const std::vector<unsigned char>& pcm, std::vector<float>& out) {
    const std::size_t frames = pcm.size() / format.block;
    std::vector<float> source(frames * format.channels);
    for (std::size_t i = 0; i < source.size(); ++i) {
        const unsigned char* p = pcm.data() + i * (format.bits / 8);
        float value = 0;
        if (format.tag == formatFloat) { std::memcpy(&value, p, 4); }
        else if (format.bits == 8) value = (int(p[0]) - 128) / 128.0f;
        else if (format.bits == 16) value = std::int16_t(le16(p)) / 32768.0f;
        else if (format.bits == 24) value = std::int32_t((std::uint32_t(p[0]) << 8) | (std::uint32_t(p[1]) << 16)
            | (std::uint32_t(p[2]) << 24)) / 2147483648.0f;
        else value = std::int32_t(le32(p)) / 2147483648.0f;
        source[i] = value;
    }
    std::vector<float> stereo;
    if (format.channels == 1) {
        stereo.resize(frames * 2);
        for (std::size_t i = 0; i < frames; ++i) stereo[i * 2] = stereo[i * 2 + 1] = source[i];
    } else {
        stereo = std::move(source);
    }
    if (format.rate == static_cast<std::uint32_t>(masterRate)) { out = std::move(stereo); return true; }
    const SDL_AudioSpec from{SDL_AUDIO_F32, 2, static_cast<int>(format.rate)};
    const SDL_AudioSpec to{SDL_AUDIO_F32, 2, masterRate};
    Uint8* converted = nullptr; int convertedBytes = 0;
    if (!SDL_ConvertAudioSamples(&from, reinterpret_cast<const Uint8*>(stereo.data()),
            static_cast<int>(stereo.size() * sizeof(float)), &to, &converted, &convertedBytes))
        return false;
    out.assign(reinterpret_cast<float*>(converted), reinterpret_cast<float*>(converted) + convertedBytes / sizeof(float));
    SDL_free(converted);
    return !out.empty();
}
} // namespace

struct RuntimeVoiceAudio::Impl {
    struct Buffer {
        std::vector<float> samples; // stereo frames at masterRate
        bool loop = false;
    };
    struct Voice {
        PcmFormat format{};
        std::shared_ptr<const Buffer> pcm;
        std::deque<std::shared_ptr<const Buffer>> queued; // [0] is the buffer being played
        std::size_t position = 0;                         // frame within queued.front()
        std::uint64_t outputFramesPlayed = 0;
        float volume = 1.0f;
        std::array<float, 4> matrix{1.0f, 1.0f, 0.0f, 0.0f};
        bool running = false;
        bool started = false;
    };

    std::mutex lock;
    SDL_AudioStream* stream = nullptr;
    bool audioInitialized = false;
    std::unordered_map<std::uint64_t, std::unique_ptr<Voice>> voices;
    std::int32_t error = 0;
    float masterVolume = 1.0f;
    bool limiterEnabled = true;
    double heldGain = 1.0;
    const double releaseCoefficient = std::exp(-1.0 / (0.006 * masterRate));
    std::vector<float> mix;

    ~Impl() {
        if (stream) SDL_DestroyAudioStream(stream);
        if (audioInitialized) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    void release() {
        if (heldGain == 1.0) return;
        heldGain = 1.0 - (1.0 - heldGain) * releaseCoefficient;
        if (1.0 - heldGain < 1e-12) heldGain = 1.0;
    }

    void render(std::size_t frames) {
        mix.assign(frames * 2, 0.0f);
        for (auto& [id, voicePointer] : voices) {
            (void)id;
            Voice& voice = *voicePointer;
            if (!voice.running) continue;
            const bool mono = voice.format.channels == 1;
            const float ll = voice.matrix[0] * voice.volume;
            const float lr = (mono ? 0.0f : voice.matrix[1]) * voice.volume;
            const float rl = (mono ? voice.matrix[1] : voice.matrix[2]) * voice.volume;
            const float rr = (mono ? 0.0f : voice.matrix[3]) * voice.volume;
            std::size_t frame = 0;
            while (frame < frames && !voice.queued.empty()) {
                const Buffer& buffer = *voice.queued.front();
                const std::size_t available = buffer.samples.size() / 2;
                const std::size_t count = std::min(frames - frame, available - voice.position);
                const float* source = buffer.samples.data() + voice.position * 2;
                float* destination = mix.data() + frame * 2;
                for (std::size_t i = 0; i < count; ++i) {
                    const float left = source[i * 2], right = source[i * 2 + 1];
                    destination[i * 2] += ll * left + lr * right;
                    destination[i * 2 + 1] += rl * left + rr * right;
                }
                frame += count; voice.position += count; voice.outputFramesPlayed += count;
                if (voice.position >= available) {
                    voice.position = 0;
                    if (!buffer.loop) voice.queued.pop_front();
                }
            }
        }
        for (std::size_t frame = 0; frame < frames; ++frame) {
            float left = mix[frame * 2], right = mix[frame * 2 + 1];
            if (limiterEnabled) {
                const double peak = std::max(std::abs(double(left)), std::abs(double(right)));
                if (peak > 1.0) heldGain = std::min(heldGain, 0.999 / peak);
                else release();
                if (heldGain != 1.0) {
                    left = static_cast<float>(left * heldGain);
                    right = static_cast<float>(right * heldGain);
                }
            }
            mix[frame * 2] = left * masterVolume;
            mix[frame * 2 + 1] = right * masterVolume;
        }
    }

    static void SDLCALL feed(void* user, SDL_AudioStream* stream, int additional, int) {
        auto* self = static_cast<Impl*>(user);
        if (additional <= 0) return;
        const std::size_t frames = static_cast<std::size_t>(additional) / (2 * sizeof(float));
        std::lock_guard guard(self->lock);
        self->render(frames);
        SDL_PutAudioStreamData(stream, self->mix.data(), static_cast<int>(frames * 2 * sizeof(float)));
    }

    unsigned buffersQueued(const Voice& voice) const { return static_cast<unsigned>(voice.queued.size()); }
};

RuntimeVoiceAudio::RuntimeVoiceAudio(bool mute) : impl_(std::make_unique<Impl>()) {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) { impl_->error = errorFail; return; }
    impl_->audioInitialized = true;
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, masterRate};
    impl_->masterVolume = mute ? 0.0f : 1.0f;
    impl_->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &Impl::feed, impl_.get());
    if (!impl_->stream) { impl_->error = errorFail; return; }
    SDL_ResumeAudioStreamDevice(impl_->stream);
}
RuntimeVoiceAudio::~RuntimeVoiceAudio() {
    if (impl_ && impl_->stream) { SDL_DestroyAudioStream(impl_->stream); impl_->stream = nullptr; }
}
bool RuntimeVoiceAudio::ready() const { return impl_->stream != nullptr; }
std::int32_t RuntimeVoiceAudio::lastError() const { return impl_->error; }
bool RuntimeVoiceAudio::open(std::uint64_t id, const std::string& path) {
    close(id);
    if (!ready()) return false;
    { std::lock_guard guard(impl_->lock); if (impl_->voices.size() >= 4096) return false; }
    auto voice = std::make_unique<Impl::Voice>();
    std::vector<unsigned char> pcm;
    if (!readPcm(path, voice->format, pcm)) { impl_->error = errorInvalidArg; return false; }
    auto buffer = std::make_shared<Impl::Buffer>();
    if (!toMasterStereo(voice->format, pcm, buffer->samples)) { impl_->error = errorFail; return false; }
    voice->pcm = std::move(buffer);
    if (voice->format.channels == 2) voice->matrix = {1.0f, 0.0f, 0.0f, 1.0f};
    std::lock_guard guard(impl_->lock);
    impl_->voices.emplace(id, std::move(voice));
    impl_->error = 0;
    return true;
}
bool RuntimeVoiceAudio::setMix(std::uint64_t id, int gain, int pan) {
    std::lock_guard guard(impl_->lock);
    const auto found = impl_->voices.find(id); if (found == impl_->voices.end()) return false;
    auto& voice = *found->second;
    const auto mix = runtimeRetailAudioMix(gain, pan);
    std::array<float, 4> matrix{};
    matrix[0] = mix.left;
    matrix[voice.format.channels == 1 ? 1 : 3] = mix.right;
    voice.volume = mix.volume;
    voice.matrix = matrix;
    return true;
}
bool RuntimeVoiceAudio::stop(std::uint64_t id) {
    std::lock_guard guard(impl_->lock);
    const auto found = impl_->voices.find(id); if (found == impl_->voices.end()) return true;
    auto& voice = *found->second;
    voice.running = false; voice.queued.clear(); voice.position = 0;
    voice.started = false; return true;
}
bool RuntimeVoiceAudio::playFromStart(std::uint64_t id, bool loop, bool) {
    if (!stop(id)) return false;
    std::lock_guard guard(impl_->lock);
    const auto found = impl_->voices.find(id); if (found == impl_->voices.end()) return false;
    auto& voice = *found->second;
    if (loop) {
        auto looping = std::make_shared<Impl::Buffer>(*voice.pcm);
        looping->loop = true;
        voice.queued.push_back(std::move(looping));
    } else {
        voice.queued.push_back(voice.pcm);
    }
    voice.position = 0; voice.running = true; voice.started = true;
    return true;
}
unsigned RuntimeVoiceAudio::queuedBuffers(std::uint64_t id) const {
    std::lock_guard guard(impl_->lock);
    const auto found = impl_->voices.find(id); if (found == impl_->voices.end()) return 0;
    return impl_->buffersQueued(*found->second);
}
bool RuntimeVoiceAudio::queue(std::uint64_t id, const std::string& path) {
    PcmFormat format{};
    std::vector<unsigned char> pcm;
    {
        std::lock_guard guard(impl_->lock);
        const auto found = impl_->voices.find(id); if (found == impl_->voices.end()) return false;
        const auto& voice = *found->second;
        const auto queued = impl_->buffersQueued(voice);
        if (!voice.started || queued == 0 || queued >= 4) return false;
    }
    if (!readPcm(path, format, pcm)) return false;
    auto buffer = std::make_shared<Impl::Buffer>();
    std::lock_guard guard(impl_->lock);
    const auto found = impl_->voices.find(id); if (found == impl_->voices.end()) return false;
    auto& voice = *found->second;
    if (format.tag != voice.format.tag || format.channels != voice.format.channels || format.rate != voice.format.rate
        || format.bits != voice.format.bits || format.block != voice.format.block)
        return false;
    if (!toMasterStereo(format, pcm, buffer->samples)) return false;
    voice.queued.push_back(std::move(buffer));
    return true;
}
std::optional<bool> RuntimeVoiceAudio::isPlaying(std::uint64_t id) const {
    std::lock_guard guard(impl_->lock);
    const auto found = impl_->voices.find(id); if (found == impl_->voices.end()) return false;
    return found->second->started && !found->second->queued.empty();
}
void RuntimeVoiceAudio::close(std::uint64_t id) {
    std::lock_guard guard(impl_->lock);
    impl_->voices.erase(id);
}
std::size_t RuntimeVoiceAudio::voiceCount() const {
    std::lock_guard guard(impl_->lock);
    return impl_->voices.size();
}
RuntimeVoiceAudioProbe RuntimeVoiceAudio::probe(std::uint64_t id) const {
    RuntimeVoiceAudioProbe result;
    std::lock_guard guard(impl_->lock);
    const auto found = impl_->voices.find(id); if (found == impl_->voices.end()) return result;
    const auto& voice = *found->second; result.available = true; result.channels = voice.format.channels;
    result.sampleRate = voice.format.rate; result.bitsPerSample = voice.format.bits;
    result.frameBytes = voice.format.block;
    result.masteringLimiterEnabled = impl_->limiterEnabled;
    result.buffersQueued = impl_->buffersQueued(voice);
    result.samplesPlayed = voice.outputFramesPlayed * voice.format.rate / masterRate;
    result.volume = voice.volume; result.masterVolume = impl_->masterVolume;
    result.matrix.assign(voice.matrix.begin(), voice.matrix.begin() + result.channels * 2);
    return result;
}
