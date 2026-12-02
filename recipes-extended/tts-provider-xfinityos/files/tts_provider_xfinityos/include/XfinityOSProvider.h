#pragma once

#include "ITTSProvider.h"
#include "RFCURLObserver.h"
#include "FallbackAudioDownloader.h"

#include <mutex>
#include <string>
#include <memory>
#include <map>
#include <vector>

namespace rdk::tts {

class XfinityOSProvider : public ITTSProvider
{
public:
    XfinityOSProvider();
    virtual ~XfinityOSProvider();

    ProviderStatus configure(
            const std::string& config) override;


    ProviderStatus open() override;

    std::unique_ptr<IAudioSource> synthesize(
            const SynthesisRequest& params,
            AudioFormat& format,
            SynthesisStatus& status) override;

    void cancelAll() override;

    ProviderStatus close() override;

    std::vector<Voice> listVoices(
            ProviderStatus& status) override;

private:

    enum class AuthType
    {
        NONE,
        API_KEY,
        SAT
    };

    struct ProviderConfig
    {
        std::string remoteEndpoint;
        std::string localEndpoint;

        AuthType authType{AuthType::NONE};

        std::string authValue;
        std::string fallbackText;
    };

    struct TTSConfig
    {
        std::string speechRate;
        uint32_t rate;

        std::map<std::string,
             std::vector<std::string>> voices;

        std::map<std::string,
             std::vector<std::string>> localVoices;
    };

private:

    bool isRFCEnabled() const;

    bool hasValidRFCEndpoint() const;

    bool shouldUsePost(
            const std::string& endpoint,
            AuthType authType) const;

    std::string getRemoteEndpoint() const;

    bool isLocalEndpoint(
            const std::string& endpoint) const;

    bool isValidLanguage(
            const std::string& language) const;

    bool isValidVoice(
            const std::string& language,
            const std::string& voice) const;

    bool probeEndpoint(
            const std::string& endpoint,
            long timeoutMs);

    void configureAudioFormat(
        const std::string& endpoint,
        AudioFormat& format);

    void startFallbackDownload(const std::string& language);

    void downloadFallbackAudio(
        const std::string& language,
        const std::string& fallbackText,
        const std::string& fallbackUrl,
        const std::vector<std::string>& headers);
    
    std::string buildGetUrl(
            const SynthesisRequest& params,
            const std::string& endpoint);

    std::string buildPostBody(
            const SynthesisRequest& params);
    bool
        performPOSTRequest(
        const std::string& endpoint,
        const SynthesisRequest& params,
        std::string& mp3Url);

    std::vector<std::string>
        buildAuthHeaders() const;

    std::string sanitizeText(
            const std::string& text);
            
    void loadTTSConfiguration();

    std::string getVoiceForLanguage(
            const std::string& language,
            bool local) const;

private:
    ProviderConfig m_config;
    TTSConfig m_ttsConfig;
    std::mutex m_cancelMutex;
    std::shared_ptr<std::atomic<bool>> m_cancelToken;
    FallbackAudioDownloader m_fallbackDownloader;
    std::thread m_fallbackThread;
    std::atomic<bool> m_fallbackDownloadRunning {false};
    mutable std::mutex m_mutex;
};

}