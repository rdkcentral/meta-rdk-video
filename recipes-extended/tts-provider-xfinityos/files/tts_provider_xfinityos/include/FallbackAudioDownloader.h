#pragma once

#ifndef MODULE_NAME
#define MODULE_NAME ttsproviderxfinityos
#endif

#include <WPEFramework/core/core.h>
#include <string>
#include <vector>
#include <mutex>

namespace rdk {
namespace tts {

class FallbackAudioDownloader
{
public:

    static constexpr const char* FALLBACK_MP3_FILE =
        "/opt/www/TTS_fallback.mp3";

    static constexpr const char* FALLBACK_META_FILE =
        "/opt/www/TTS_fallback.meta";

    bool ensureAvailable(
        const std::string& language,
        const std::string& fallbackText);

    bool isAvailable() const;

    const std::string filePath() const;

    bool saveMeta(
        const std::string& language,
        const std::string& fallbackText);

    bool needsRefresh(
        const std::string& language,
        const std::string& fallbackText);

    bool downloadFile(
        const std::string& url,
        const std::vector<std::string>& headers);

private:

    bool loadMeta(
        std::string& language,
        std::string& fallbackText);

    bool isValidMP3() const;

    mutable std::mutex m_cacheMutex;

    bool m_cacheLoaded {false};

    std::string m_cachedLanguage;
    std::string m_cachedText;
};

}
}