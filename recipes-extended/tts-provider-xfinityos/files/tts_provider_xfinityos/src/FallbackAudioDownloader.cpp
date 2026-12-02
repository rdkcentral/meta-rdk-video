#include "FallbackAudioDownloader.h"

#include "Logger.h"

#include <curl/curl.h>

#include <fstream>
#include <cstring>
#include <sstream>

#include <sys/stat.h>
#include <unistd.h>

using namespace rdk::tts;

bool
FallbackAudioDownloader::isAvailable() const
{
    return isValidMP3();
}

const std::string
FallbackAudioDownloader::filePath() const
{
    return FALLBACK_MP3_FILE;
}

bool
FallbackAudioDownloader::isValidMP3() const
{
    TTSLOG_INFO("VALIDATE 1");
    struct stat st {};

    if (stat(
            FALLBACK_MP3_FILE,
            &st) != 0)
    {
        TTSLOG_ERROR(
        "Fallback file missing: %s",
        FALLBACK_MP3_FILE);
        return false;
    }

    if (st.st_size <= 0)
    {
        return false;
    }
    TTSLOG_INFO(
    "Fallback file size=%lld",
    static_cast<long long>(st.st_size));

    std::ifstream file(
        FALLBACK_MP3_FILE,
        std::ios::binary);

    if (!file.is_open())
    {
        return false;
    }

    char header[3] = {};

    file.read(
        header,
        sizeof(header));

    if (::memcmp(
            header,
            "ID3",
            3) == 0)
    {
        return true;
    }

    file.seekg(0);

    unsigned char sync[2];

    file.read(
        reinterpret_cast<char*>(sync),
        2);

    TTSLOG_INFO("VALIDATE 2");
    return
        sync[0] == 0xFF &&
        ((sync[1] & 0xE0) == 0xE0);
}

bool
FallbackAudioDownloader::saveMeta(
        const std::string& language,
        const std::string& fallbackText)
{
    TTSLOG_INFO("META 1");
    JsonObject meta;

    meta["language"] =
        language;

    meta["text"] =
        fallbackText;

    std::string payload;

    meta.ToString(payload);

    std::ofstream file(
        FALLBACK_META_FILE);

    if (!file.is_open())
    {
        return false;
    }

    file << payload;
    TTSLOG_INFO("META 2");
    {
        std::lock_guard<std::mutex> lock(
            m_cacheMutex);

        m_cachedLanguage = language;
        m_cachedText = fallbackText;
        m_cacheLoaded = true;
    }
    return true;
}

bool
FallbackAudioDownloader::loadMeta(
        std::string& language,
        std::string& fallbackText)
{
    std::ifstream file(
        FALLBACK_META_FILE);

    if (!file.is_open())
    {
        return false;
    }

    std::stringstream ss;

    ss << file.rdbuf();

    JsonObject meta;

    if (!meta.FromString(
            ss.str()))
    {
        return false;
    }

    language =
        meta["language"].String();

    fallbackText =
        meta["text"].String();

    return true;
}

bool
FallbackAudioDownloader::needsRefresh(
        const std::string& language,
        const std::string& fallbackText)
{
    std::lock_guard<std::mutex> lock(
        m_cacheMutex);

    if (!m_cacheLoaded)
    {
        if (!isValidMP3())
        {
            return true;
        }

        std::string storedLanguage;
        std::string storedText;

        if (!loadMeta(
                storedLanguage,
                storedText))
        {
            return true;
        }

        m_cachedLanguage = storedLanguage;
        m_cachedText = storedText;
        m_cacheLoaded = true;
    }

    return
        m_cachedLanguage != language ||
        m_cachedText != fallbackText;
}

bool
FallbackAudioDownloader::ensureAvailable(
        const std::string& language,
        const std::string& fallbackText)
{
    return
        !needsRefresh(
            language,
            fallbackText);
}

bool
FallbackAudioDownloader::downloadFile(
        const std::string& url,
        const std::vector<std::string>& headers)
{
    TTSLOG_INFO("DOWNLOAD 1");
    FILE* fp =
        fopen(
            FALLBACK_MP3_FILE,
            "wb");
    TTSLOG_INFO("DOWNLOAD 2");
    if (!fp)
    {
        return false;
    }

    CURL* curl =
        curl_easy_init();
    TTSLOG_INFO("DOWNLOAD 3");

    if (!curl)
    {
        fclose(fp);
        return false;
    }

    struct curl_slist* headerList =
        nullptr;

    for (const auto& header : headers)
    {
        headerList =
            curl_slist_append(
                headerList,
                header.c_str());
    }
    TTSLOG_INFO("DOWNLOAD 4");
    curl_easy_setopt(
        curl,
        CURLOPT_URL,
        url.c_str());

    curl_easy_setopt(
        curl,
        CURLOPT_HTTPHEADER,
        headerList);

    curl_easy_setopt(
        curl,
        CURLOPT_FOLLOWLOCATION,
        1L);

    curl_easy_setopt(
        curl,
        CURLOPT_WRITEDATA,
        fp);
    
    TTSLOG_INFO("DOWNLOAD 5 entering curl_easy_perform");
    CURLcode rc =
        curl_easy_perform(
            curl);

    TTSLOG_INFO(
    "DOWNLOAD 6 curl_easy_perform returned rc=%d",
    static_cast<int>(rc));

    curl_slist_free_all(
        headerList);

    curl_easy_cleanup(
        curl);
    TTSLOG_INFO("DOWNLOAD 7");
    fclose(fp);

   TTSLOG_INFO("DOWNLOAD 8 before validate");

    bool valid =
        isValidMP3();

    TTSLOG_INFO(
        "DOWNLOAD 9 valid=%d",
        valid);

    return
     rc == CURLE_OK &&
        valid;
}

