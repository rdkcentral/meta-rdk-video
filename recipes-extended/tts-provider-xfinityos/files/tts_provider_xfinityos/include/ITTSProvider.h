#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rdk::tts {

// ---------- enums / structs ----------

enum class SynthesisStatus {
    Ok = 0,
    Cancelled,
    Timeout,
    AuthFailure,
    Throttled,
    NetworkError,
    ServerError,
    InternalError
};

enum class ProviderStatus {
    Ok = 0,
    Unsupported,
    InternalError
};

enum class AudioType {
    PCM,
    WAV,
    MP3
};

struct PCMConfig {
    std::string format;      // e.g. "S16LE"
    uint32_t rateHz;         // e.g. 22050
    uint8_t  channels;       // e.g. 1
};

struct AudioFormat {
    AudioType type;
    PCMConfig pcmConfig;
};

struct Voice {
    std::string language;    // Example: "en-US"
    std::string voice;
    bool isDefault;
};

struct SynthesisRequest {
    std::string text;

    std::string language;

    std::string voice;

    double volume = 1.0;

    double rate = 1.0;

    double pitch = 1.0;
};

class IAudioSource {
public:
    virtual ~IAudioSource() = default;

    virtual int read(uint8_t* dst, size_t max) = 0;

    virtual void cancel() = 0;

    virtual SynthesisStatus lastStatus() const = 0;
};

class ITTSProvider {
public:
    virtual ~ITTSProvider() = default;

    virtual ProviderStatus configure(
        const std::string& config) = 0;

    virtual ProviderStatus open() = 0;

    virtual std::unique_ptr<IAudioSource> synthesize(
        const SynthesisRequest& params,
        AudioFormat& format,
        SynthesisStatus& status) = 0;

    virtual void cancelAll() = 0;

    virtual ProviderStatus close() = 0;

    virtual std::vector<Voice> listVoices(
        ProviderStatus& status) = 0;
};

} // namespace rdk::tts
