#include "XfinityOSProvider.h"

#include "HttpAudioSource.h"
#include "NetworkStatusObserver.h"
#include "RFCURLObserver.h"
#include "SatToken.h"
#include "Logger.h"

#include <WPEFramework/core/core.h>
#include <curl/curl.h>
#include <fstream>
#include <sstream>

#define TTS_CONFIG_FILE_PATH "/etc/entservices/ttsConfig.json"

static std::string mapRemoteRate(double rate)
{
    if (rate < 0.1)
        rate = 0.1;

    if (rate > 10.0)
        rate = 10.0;

    if (rate <= 0.5)
        return "slow";

    if (rate <= 1.0)
        return "medium";

    if (rate <= 1.5)
        return "fast";

    if (rate <= 2.0)
        return "faster";

    return "fastest";
}

static uint32_t mapLocalRate(double rate)
{
    static const std::map<std::string, uint32_t> speechRateMap = {
        {"slow", 25},
        {"medium", 50},
        {"fast", 75},
        {"faster", 90},
        {"fastest", 100}
    };

    const std::string speechRate =
        mapRemoteRate(rate);

    auto it = speechRateMap.find(speechRate);

    return (it != speechRateMap.end())
        ? it->second
        : 50;
}

static bool readTTSConfigFile(
        const std::string& path,
        std::string& out)
{
    std::ifstream file(path, std::ios::in | std::ios::binary);

    if (!file.is_open()) {
        return false;
    }

    std::ostringstream ss;
    ss << file.rdbuf();

    out = ss.str();

    return !out.empty();
}

using namespace rdk::tts;

namespace {

static const char* LOCALHOST_ENDPOINT = "http://localhost";
static const char* LOOPBACK_ENDPOINT  = "http://127.0.0.1";

static bool isBlank(const std::string& value)
{
    return value.find_first_not_of(" \t\r\n")
        == std::string::npos;
}

size_t WriteCallback(
        void* contents,
        size_t size,
        size_t nmemb,
        void* userp)
{
    std::string* response =
        static_cast<std::string*>(userp);

    response->append(
        static_cast<char*>(contents),
        size * nmemb);

    return size * nmemb;
}

} // anonymous namespace

XfinityOSProvider::XfinityOSProvider()
{
    loadTTSConfiguration();
}

XfinityOSProvider::~XfinityOSProvider()
{
    if (m_fallbackThread.joinable())
    {
        m_fallbackThread.join();
    }
    close();
}

bool XfinityOSProvider::isValidLanguage(
    const std::string& language) const
{
    return m_ttsConfig.voices.find(language)
        != m_ttsConfig.voices.end();
}

bool XfinityOSProvider::isValidVoice(
    const std::string& language,
    const std::string& voice) const
{
    auto it = m_ttsConfig.voices.find(language);

    if (it == m_ttsConfig.voices.end())
        return false;

    const auto& voices = it->second;

    return std::find(
        voices.begin(),
        voices.end(),
        voice) != voices.end();
}

bool XfinityOSProvider::shouldUsePost(
    const std::string& endpoint,
    AuthType authType) const
{
    const bool localEndpoint =
        isLocalEndpoint(endpoint);

    const bool rfcEnabled =
        hasValidRFCEndpoint();

    return (!localEndpoint) &&
           (!rfcEnabled) &&
           (authType == AuthType::API_KEY);
}

ProviderStatus
XfinityOSProvider::configure(
        const std::string& config)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    WPEFramework::Plugin::TTS::RFCURLObserver::getInstance()
            ->start();
    m_config = ProviderConfig{};
    JsonObject json;
    json.FromString(config);

    if (json.HasLabel("remote_endpoint")) {
        m_config.remoteEndpoint =
            json["remote_endpoint"].String();
        TTSLOG_INFO(
            "vishnu remote endpoint: %s",
            m_config.remoteEndpoint.c_str());
    }

    if (json.HasLabel("local_endpoint")) {
        m_config.localEndpoint =
            json["local_endpoint"].String();
            TTSLOG_INFO(
                "vishnu local endpoint: %s",
                m_config.localEndpoint.c_str());
    }

    if (json.HasLabel("fallback_text"))
    {
        TTSLOG_INFO(
            "Found fallback text configuration");
        JsonObject fallback =
            json["fallback_text"].Object();

        if (fallback.HasLabel("value"))
        {
            m_config.fallbackText =
                fallback["value"].String();
        }
        TTSLOG_INFO(
            "Fallback text: %s",
            m_config.fallbackText.c_str());
    }

    if (json.HasLabel("auth_info")) {

        JsonObject auth =
            json["auth_info"].Object();

        if (auth.HasLabel("type")) {

            TTSLOG_INFO(
                "Auth type: %s",
                auth["type"].String().c_str());

            std::string authType =
                auth["type"].String();

            if (authType == "API_KEY") {

                m_config.authType =
                    AuthType::API_KEY;

                if (auth.HasLabel("value")) {
                    m_config.authValue =
                        auth["value"].String();
                }
            }
            else if (authType == "SAT") {

                m_config.authType =
                    AuthType::SAT;

                if (auth.HasLabel("callsign")) {
                    m_config.authValue =
                        auth["callsign"].String();
                }
            }
        }
    }

    TTSLOG_INFO(
        "vishnu20 loaded TTS configuration from '%s'",
        TTS_CONFIG_FILE_PATH);
    return ProviderStatus::Ok;
}

std::string
XfinityOSProvider::getVoiceForLanguage(
        const std::string& language,
        bool local) const
{
    const auto& voiceMap =
        local ?
        m_ttsConfig.localVoices :
        m_ttsConfig.voices;

    auto it =
        voiceMap.find(language);

    if ((it != voiceMap.end()) &&
        !it->second.empty()) {
        return it->second.front();
    }

    return "";
}

void XfinityOSProvider::loadTTSConfiguration()
{
    std::string jsonText;

    if (!readTTSConfigFile(
                TTS_CONFIG_FILE_PATH,
                jsonText)) {

        TTSLOG_WARNING(
                "Failed to read %s",
                TTS_CONFIG_FILE_PATH);

        return;
    }

    JsonObject config;
    config.FromString(jsonText);

    if (config.HasLabel("speechrate")) {
        m_ttsConfig.speechRate =
            config["speechrate"].String();
    }

    if (config.HasLabel("rate")) {
        m_ttsConfig.rate =
            config["rate"].Number();
    }

    //
    // voices
    //
    if (config.HasLabel("voices")) {

        JsonObject voices =
            config["voices"].Object();

        for (JsonObject::Iterator it =
                    voices.Variants();
                it.Next();) {

            std::vector<std::string> voiceList;

            if (it.Current().Content() ==
                    WPEFramework::Core::JSON::Variant::type::ARRAY) {

                JsonArray voiceArray =
                    it.Current().Array();

                for (JsonArray::Iterator voiceIt =
                            voiceArray.Elements();
                        voiceIt.Next();) {

                    voiceList.push_back(
                        voiceIt.Current().String());
                }
            }
            else {

                std::string voice =
                    it.Current().String();

                if (!voice.empty()) {
                    voiceList.push_back(voice);
                }
            }

            m_ttsConfig.voices[it.Label()] =
                std::move(voiceList);
        }
    }

    //
    // local voices
    //
    if (config.HasLabel("local_voices")) {

        JsonObject voices =
            config["local_voices"].Object();

        for (JsonObject::Iterator it =
                    voices.Variants();
                it.Next();) {

            std::vector<std::string> voiceList;

            if (it.Current().Content() ==
                    WPEFramework::Core::JSON::Variant::type::ARRAY) {

                JsonArray voiceArray =
                    it.Current().Array();

                for (JsonArray::Iterator voiceIt =
                            voiceArray.Elements();
                        voiceIt.Next();) {

                    voiceList.push_back(
                        voiceIt.Current().String());
                }
            }
            else {

                std::string voice =
                    it.Current().String();

                if (!voice.empty()) {
                    voiceList.push_back(voice);
                }
            }

            m_ttsConfig.localVoices[it.Label()] =
                std::move(voiceList);
        }
    }

    TTSLOG_INFO(
            "Loaded speechrate=%s rate=%u",
            m_ttsConfig.speechRate.c_str(),
            m_ttsConfig.rate);
}

ProviderStatus
XfinityOSProvider::open()
{
    curl_global_init(CURL_GLOBAL_DEFAULT);

    return ProviderStatus::Ok;
}

ProviderStatus
XfinityOSProvider::close()
{
    cancelAll();

    curl_global_cleanup();

    return ProviderStatus::Ok;
}

void
XfinityOSProvider::cancelAll()
{
    std::lock_guard<std::mutex> lock(
        m_cancelMutex);

    if (m_cancelToken) {
        m_cancelToken->store(true);
    }
    m_cancelToken =
        std::make_shared<std::atomic<bool>>(false);
}

std::vector<Voice>
XfinityOSProvider::listVoices(
        ProviderStatus& status)
{
    std::vector<Voice> voices;

    for (const auto& entry : m_ttsConfig.voices) {

        const std::string& language =
            entry.first;

        bool firstVoice = true;

        for (const auto& voiceName :
                entry.second)
        {
            if (voiceName.empty()) {
                continue;
            }

            Voice voice;

            voice.language =
                language;

            voice.voice =
                voiceName;

            voice.isDefault =
                firstVoice;

            voices.emplace_back(
                std::move(voice));

             TTSLOG_INFO(
                "Added voice '%s' for language '%s' (default=%s)",
                voiceName.c_str(),
                language.c_str(),
                firstVoice ? "true" : "false");
            firstVoice = false;
           
        }
    }
    status = ProviderStatus::Ok;

    return voices;
}

bool
XfinityOSProvider::isRFCEnabled() const
{
    return WPEFramework::Plugin::TTS::RFCURLObserver::getInstance()
            ->isRFCEnabled();
}

bool
XfinityOSProvider::hasValidRFCEndpoint() const
{
    if (!WPEFramework::Plugin::TTS::RFCURLObserver::getInstance()
            ->isRFCEnabled())
    {
        return false;
    }

    const std::string endpoint =
        WPEFramework::Plugin::TTS::RFCURLObserver::getInstance()
            ->rfcEndpoint();

    return !isBlank(endpoint);
}

std::string
XfinityOSProvider::getRemoteEndpoint() const
{
    if (hasValidRFCEndpoint())
    {
        return WPEFramework::Plugin::TTS::RFCURLObserver::getInstance()
            ->rfcEndpoint();
    }

    return m_config.remoteEndpoint;
}

bool
XfinityOSProvider::isLocalEndpoint(
        const std::string& endpoint) const
{
    return
        endpoint.rfind(
            LOCALHOST_ENDPOINT,
            0) == 0
        ||
        endpoint.rfind(
            LOOPBACK_ENDPOINT,
            0) == 0;
}

void XfinityOSProvider::configureAudioFormat(
        const std::string& endpoint,
        AudioFormat& format)
{
    if (isLocalEndpoint(endpoint)) {

        format.type =
            AudioType::PCM;

        format.pcmConfig.format =
            "S16LE";

        format.pcmConfig.rateHz =
            22050;

        format.pcmConfig.channels =
            1;
    }
    else {

        format.type =
            AudioType::MP3;
    }
}

void XfinityOSProvider::startFallbackDownload(
        const std::string& language)
{
    bool alreadyRunning =
        m_fallbackDownloadRunning.exchange(true);

    TTSLOG_INFO(
        "Starting fallback download thread for language=%s "
        "alreadyRunning=%d joinable=%d",
        language.c_str(),
        alreadyRunning,
        m_fallbackThread.joinable());

    if (alreadyRunning)
    {
        TTSLOG_INFO(
            "Fallback download already in progress");

        return;
    }

    if (m_fallbackThread.joinable())
    {
        TTSLOG_INFO(
            "Joining previous fallback thread");

        m_fallbackThread.join();
    }

    //
    // Capture config values under lock.
    // Perform Thunder/Auth operations outside the lock.
    //
    std::string fallbackText;
    std::string endpoint;
    AuthType authType;
    std::string authValue;

    {
        std::lock_guard<std::mutex> lock(m_mutex);

        fallbackText =
            m_config.fallbackText;

        endpoint =
            getRemoteEndpoint();

        authType =
            m_config.authType;

        authValue =
            m_config.authValue;
    }

    const bool usePost =
    shouldUsePost(
        endpoint,
        authType);

    TTSLOG_INFO(
    "Fallback endpoint=%s authType=%d usePost=%d",
    endpoint.c_str(),
    static_cast<int>(authType),
    usePost);

    std::string fallbackUrl;
    std::vector<std::string> headers;

    SynthesisRequest req;
    req.language = language;
    req.text     = fallbackText;
    req.rate     = 1.0;

    if (!usePost)
    {
        fallbackUrl =
            buildGetUrl(
                req,
                endpoint);

        //
        // Build headers here on the caller thread.
        // Worker thread should only download.
        //
        headers =
            buildAuthHeaders();
    }
    else
    {
       if (!performPOSTRequest(
            endpoint,
            req,
            fallbackUrl))
        {
            m_fallbackDownloadRunning.store(false);

            TTSLOG_ERROR(
                "POST request failed for endpoint=%s",
                endpoint.c_str());

            return;
        }
    }
    m_fallbackThread =
        std::thread(
            [this,
             language,
             fallbackText,
             fallbackUrl,
             headers]()
            {
                TTSLOG_INFO(
                    "Fallback worker entered");

                try
                {
                    downloadFallbackAudio(
                        language,
                        fallbackText,
                        fallbackUrl,
                        headers);
                }
                catch (const std::exception& e)
                {
                    TTSLOG_ERROR(
                        "Fallback download exception: %s",
                        e.what());
                }
                catch (...)
                {
                    TTSLOG_ERROR(
                        "Unknown exception while downloading fallback audio");
                }

                m_fallbackDownloadRunning.store(false);

                TTSLOG_INFO(
                    "Fallback worker exiting");
            });
}


std::string
XfinityOSProvider::sanitizeText(
        const std::string& text)
{
    CURL* curl =
        curl_easy_init();

    if (!curl) {
        return text;
    }

    std::string escaped(text);

    char* output =
        curl_easy_escape(
            curl,
            text.c_str(),
            static_cast<int>(text.length()));

    if (output) {

        escaped.assign(output);

        curl_free(output);
    }

    curl_easy_cleanup(curl);

    return escaped;
}

std::string
XfinityOSProvider::buildGetUrl(
        const SynthesisRequest& params,
        const std::string& endpoint)
{
    std::stringstream ss;

    ss << endpoint;

    if (endpoint.find('?') ==
            std::string::npos)
    {
        ss << "?";
    }
    else {
        ss << "&";
    }

    ss << "language="
       << params.language;

    std::string voice;

    if (isLocalEndpoint(endpoint))
    {
        voice =
            getVoiceForLanguage(
            params.language,
            true);

        TTSLOG_INFO(
            "Selected local voice '%s' for language '%s'",
            voice.c_str(),
            params.language.c_str());
    }
    else
    {
        voice = params.voice;
        if (voice.empty())
        {
            voice =
                getVoiceForLanguage(
                    params.language,
                    false);

            TTSLOG_INFO(
            "Selected remote default voice '%s' for language '%s'",
            voice.c_str(),
            params.language.c_str());
        }
    }

    if (!voice.empty()) {
        ss << "&voice="
           << voice;
    }
    if (isLocalEndpoint(endpoint)) {

        ss << "&rate="
           << mapLocalRate(
                    params.rate);
    }
    else {

        ss << "&speaking_rate="
           << mapRemoteRate(
                    params.rate);
    }

    ss << "&text="
       << sanitizeText(
                params.text);

    return ss.str();
}

std::string
XfinityOSProvider::buildPostBody(
        const SynthesisRequest& params)
{
    JsonObject body;

    body["input"] =
        params.text;

    body["language"] =
        params.language;

    std::string voice =
    params.voice;
    if (voice.empty()) {

        voice =
            getVoiceForLanguage(
                params.language,
                false);
    }
    
    body["voice"] =
        voice;

    body["encoding"] =
        "mp3";

    std::string payload; 
    body.ToString(payload);
    TTSLOG_INFO(
        "Built POST body for TTS synthesis: %s",
        payload.c_str());

    return payload;
}

void XfinityOSProvider::downloadFallbackAudio(
        const std::string& language,
        const std::string& fallbackText,
        const std::string& fallbackUrl,
        const std::vector<std::string>& headers)
{
    TTSLOG_INFO(
        "Fallback thread started");

    if (!m_fallbackDownloader.needsRefresh(
            language,
            fallbackText))
    {
        TTSLOG_INFO(
            "Fallback audio for language '%s' is up-to-date",
            language.c_str());

        return;
    }

    bool success = false;

    TTSLOG_INFO(
            "Downloading fallback audio using GET");

    success =
            m_fallbackDownloader.downloadFile(
                fallbackUrl,
                headers);

    if (success)
    {
        m_fallbackDownloader.saveMeta(
            language,
            fallbackText);

        TTSLOG_INFO(
            "Fallback MP3 downloaded successfully "
            "for language '%s'",
            language.c_str());
    }
    else
    {
        TTSLOG_ERROR(
            "Failed to download fallback MP3 "
            "for language '%s'",
            language.c_str());
    }

    TTSLOG_INFO(
        "Fallback thread completed");
}

std::vector<std::string>
XfinityOSProvider::buildAuthHeaders() const
{
    std::vector<std::string> headers;

    const bool rfcEnabled =
        hasValidRFCEndpoint();

    if (rfcEnabled)
    {
        std::string token =
            WPEFramework::Plugin::TTS::SatToken::
                getInstance(
                    m_config.authValue)
                        ->getSAT();

        headers.emplace_back(
            "Authorization: Bearer " +
            token);
    }
    else if (m_config.authType ==
             AuthType::SAT)
    {
        std::string token =
            WPEFramework::Plugin::TTS::SatToken::
                getInstance(
                    m_config.authValue)
                        ->getSAT();

        headers.emplace_back(
            "Authorization: Bearer " +
            token);
    }
    else if (m_config.authType ==
             AuthType::API_KEY)
    {
        headers.emplace_back(
            "x-api-key: " +
            m_config.authValue);
    }

    return headers;
}

bool
XfinityOSProvider::performPOSTRequest(
        const std::string& endpoint,
        const SynthesisRequest& params,
        std::string& mp3Url)
{
    CURL* curl =
        curl_easy_init();

    if (!curl)
    {
        return false;
    }

    std::string response;

    struct curl_slist* hlist =
        nullptr;

    hlist =
        curl_slist_append(
            hlist,
            "content-type: application/json");

    for (const auto& header :
            buildAuthHeaders())
    {
        hlist =
            curl_slist_append(
                hlist,
                header.c_str());
    }

    std::string body =
        buildPostBody(params);

    curl_easy_setopt(
        curl,
        CURLOPT_URL,
        endpoint.c_str());

    curl_easy_setopt(
        curl,
        CURLOPT_POST,
        1L);

    curl_easy_setopt(
        curl,
        CURLOPT_POSTFIELDS,
        body.c_str());

    curl_easy_setopt(
        curl,
        CURLOPT_HTTPHEADER,
        hlist);

    curl_easy_setopt(
        curl,
        CURLOPT_WRITEFUNCTION,
        WriteCallback);

    curl_easy_setopt(
        curl,
        CURLOPT_WRITEDATA,
        &response);

    curl_easy_setopt(
        curl,
        CURLOPT_CONNECTTIMEOUT,
        5L);

    curl_easy_setopt(
        curl,
        CURLOPT_TIMEOUT,
        15L);

    CURLcode rc =
        curl_easy_perform(curl);

    curl_slist_free_all(hlist);
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK)
    {
        TTSLOG_ERROR(
            "POST request failed");

        return false;
    }

    JsonObject json;

    if (!json.FromString(response))
    {
        TTSLOG_ERROR(
            "Invalid JSON response");

        return false;
    }

    if (!json.HasLabel("url"))
    {
        TTSLOG_ERROR(
            "POST response missing URL");

        return false;
    }

    mp3Url =
        json["url"].String();

    return true;
}

std::unique_ptr<IAudioSource>
XfinityOSProvider::synthesize(
        const SynthesisRequest& params,
        AudioFormat& format,
        SynthesisStatus& status)
{
    cancelAll();
    {
        std::lock_guard<std::mutex> lock(
            m_cancelMutex);

        m_cancelToken =
            std::make_shared<std::atomic<bool>>(
            false);
     }
    status =
        SynthesisStatus::Ok;

    TTSLOG_INFO(
    "vishnu synthesize(): language='%s', voice='%s', rate=%lf, volume=%lf, pitch=%lf, text='%s'",
    params.language.c_str(),
    params.voice.c_str(),
    params.rate,
    params.volume,
    params.pitch,
    params.text.c_str());


    std::string endpoint;

    const bool internetAvailable =
        WPEFramework::Plugin::TTS::NetworkStatusObserver::getInstance()
            ->isConnected();

    if (m_config.localEndpoint.empty() &&
    !m_config.fallbackText.empty() &&
    internetAvailable)
    {
        TTSLOG_INFO(
            "vishnu using fallback text download: %s",
            m_config.fallbackText.c_str());
        const std::string language =
        params.language.empty()
            ? "en-US"
            : params.language;

        if (m_fallbackDownloader.needsRefresh(
            language,
            m_config.fallbackText))
        {
            startFallbackDownload(language);
        }
    }

    if (!internetAvailable) {

        TTSLOG_INFO(
            "Internet not available, using local endpoint if configured");
        if (!m_config.localEndpoint.empty()) {

            endpoint = m_config.localEndpoint;
        }
        else
        {
            if (m_fallbackDownloader.isAvailable())
            {
                TTSLOG_INFO(
                    "Using fallback audio file");

                format.type =
                    AudioType::MP3;

                 auto fallbackSource =
                std::make_unique<HttpAudioSource>(
                "http://localhost:50050/TTS_fallback.mp3",
                std::vector<std::string>{},
                m_cancelToken);

                 TTSLOG_INFO(
                "Starting fallback HttpAudioSource");

                fallbackSource->start();

                return fallbackSource;  
            }

            status =
                SynthesisStatus::NetworkError;

                return nullptr;
        }
        
    }
    else {

        endpoint =
            getRemoteEndpoint();
            TTSLOG_INFO(
                "Using remote endpoint: %s",
                endpoint.c_str());
    }
    configureAudioFormat(endpoint,format);

    std::vector<std::string> headers;
    const bool localEndpoint =
    isLocalEndpoint(endpoint);
    
    const bool usePost =
    shouldUsePost(
        endpoint,
        m_config.authType);

    //
    // Local endpoint does not require authentication headers
    //
    if (!localEndpoint) {
        headers = buildAuthHeaders();
    }

    std::string finalUrl;
    //validate language and voice
    if (!params.language.empty() && !isValidLanguage(params.language))
    {
        TTSLOG_ERROR(
            "Unsupported language '%s'",
            params.language.c_str());

        status = SynthesisStatus::InternalError;
        return nullptr;
    }
    if (!params.voice.empty() && !isValidVoice(params.language, params.voice))
    {
        TTSLOG_ERROR(
        "Unsupported voice '%s' for language '%s'.",
        params.voice.c_str(),
        params.language.c_str());
        status = SynthesisStatus::InternalError;    
        return nullptr;
    }

    if (!usePost) {

        TTSLOG_INFO(
            "Using GET request for TTS synthesis");
        finalUrl =
            buildGetUrl(
                params,
                endpoint);
        TTSLOG_INFO(
            "Built GET URL: %s",
            finalUrl.c_str());
    }
    else {

        TTSLOG_INFO(
            "Using POST request for TTS synthesis");

        std::string mp3Url;

        if (!performPOSTRequest(
            endpoint,
            params,
            mp3Url))
        {
            status =
            SynthesisStatus::NetworkError;
            return nullptr;
        }

        finalUrl = mp3Url;
    }

    TTSLOG_INFO(
        "Final URL for TTS synthesis: %s",
        finalUrl.c_str());
    auto source =
        std::make_unique<HttpAudioSource>(
                finalUrl,
                headers,
                m_cancelToken);

    if (!source->start() || !source->waitForConnection(3000) ) {

        TTSLOG_WARNING(
        "Remote endpoint unavailable");
        if (!isLocalEndpoint(endpoint) && !m_config.localEndpoint.empty())
        {
            endpoint =
                m_config.localEndpoint;

            configureAudioFormat(endpoint,format);

            finalUrl = buildGetUrl(params,endpoint);

            auto localSource =
                    std::make_unique<HttpAudioSource>(finalUrl,std::vector<std::string>{}, m_cancelToken);
            if (localSource->start() && localSource->waitForConnection(3000))
            {
                return localSource;
            }
        }
        
        if (m_config.localEndpoint.empty() &&
        m_fallbackDownloader.isAvailable())
        {
            TTSLOG_INFO(
            "Using cached fallback MP3");

            format.type =
            AudioType::MP3;

            auto fallbackSource =
            std::make_unique<HttpAudioSource>(
            "http://localhost:50050/TTS_fallback.mp3",
            std::vector<std::string>{},
            m_cancelToken);

            TTSLOG_INFO(
            "Starting fallback HttpAudioSource");

            fallbackSource->start();

            return fallbackSource;        
        }

        status =
            SynthesisStatus::InternalError;

        return nullptr;
    }

    return source;
}
