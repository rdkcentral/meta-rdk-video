#include "HttpAudioSource.h"
#include "Logger.h"

#include <algorithm>
#include <cstring>

namespace rdk::tts {

HttpAudioSource::HttpAudioSource(
        const std::string& url,
        const std::vector<std::string>& headers,
        std::shared_ptr<std::atomic<bool>> cancelToken)
    : m_url(url)
    , m_headers(headers)
    , m_cancelToken(std::move(cancelToken))
{

    TTSLOG_INFO(
        "HttpAudioSource created for URL=%s",
        url.c_str());

}

HttpAudioSource::~HttpAudioSource()
{
    cancel();
  
    if (m_thread.joinable()) {
        m_thread.join();
    }
    TTSLOG_INFO(
        "HttpAudioSource destructor called");
}

bool HttpAudioSource::start()
{
    TTSLOG_INFO(
    "HttpAudioSource starting URL=%s",
    m_url.c_str());
    
    if (m_url.empty()) {
        TTSLOG_INFO(
            "HttpAudioSource URL is empty");
        m_status = SynthesisStatus::InternalError;
        return false;
    }

    try {
        TTSLOG_INFO(
            "HttpAudioSource starting download thread");
        m_thread = std::thread(
            &HttpAudioSource::downloadWorker,
            this);
    }
    catch (...) {
        TTSLOG_INFO(
            "HttpAudioSource failed to start download thread");
        m_status = SynthesisStatus::InternalError;
        return false;
    }

    return true;
}

size_t HttpAudioSource::writeCallback(
        void* ptr,
        size_t size,
        size_t nmemb,
        void* userdata)
{
    HttpAudioSource* self =
        static_cast<HttpAudioSource*>(userdata);

    if (self == nullptr) {
        return 0;
    }

    if ((self->m_cancelToken &&
        self->m_cancelToken->load()) ||
    self->m_cancelled.load())
    {
         self->m_status =
        SynthesisStatus::Cancelled;
        return 0;
    }

    const size_t bytes = size * nmemb;
    // First successful data received means the connection worked
    {
        std::lock_guard<std::mutex> lock(
            self->m_connectMutex);

        if (!self->m_connectionComplete)
        {
            TTSLOG_INFO(
            "First audio chunk received - connection established");
            self->m_connectionComplete = true;
            self->m_connectionSuccessful = true;
        }
    }
    self->m_connectCV.notify_all();

    {
        std::unique_lock<std::mutex> lock(
            self->m_mutex);

        self->m_cv.wait(
            lock,
            [self, bytes]()
            {
                return self->m_cancelled.load() ||
                        (self->m_cancelToken &&
                        self->m_cancelToken->load()) ||
                       (self->m_buffer.size() + bytes <
                        BUFFER_LIMIT);
            });

        if (self->m_cancelled.load() || 
            (self->m_cancelToken && self->m_cancelToken->load())) {
             self->m_status =
            SynthesisStatus::Cancelled;
            return 0;
        }

        const uint8_t* data =
            reinterpret_cast<uint8_t*>(ptr);

        self->m_buffer.insert(
            self->m_buffer.end(),
            data,
            data + bytes);
    }

    self->m_cv.notify_all();
    TTSLOG_INFO(
        "HttpAudioSource wrote %zu bytes to buffer",
        bytes);

    return bytes;
}

void HttpAudioSource::downloadWorker()
{
    CURL* curl = curl_easy_init();
    TTSLOG_INFO(
        "HttpAudioSource starting download from URL: %s",
        m_url.c_str());
    if (curl == nullptr) {

        {
            std::lock_guard<std::mutex> lock(
                m_mutex);

            m_status =
                SynthesisStatus::InternalError;

            m_eos = true;
        }

        m_cv.notify_all();
        return;
    }

    struct curl_slist* headerList = nullptr;

    for (const auto& header : m_headers) {
        headerList =
            curl_slist_append(
                headerList,
                header.c_str());
    }

    curl_easy_setopt(
        curl,
        CURLOPT_URL,
        m_url.c_str());

    curl_easy_setopt(
        curl,
        CURLOPT_FOLLOWLOCATION,
        1L);

    curl_easy_setopt(
        curl,
        CURLOPT_NOSIGNAL,
        1L);

    curl_easy_setopt(
        curl,
        CURLOPT_WRITEFUNCTION,
        &HttpAudioSource::writeCallback);

    curl_easy_setopt(
        curl,
        CURLOPT_WRITEDATA,
        this);

    curl_easy_setopt(
        curl,
        CURLOPT_CONNECTTIMEOUT,
        5L);

    curl_easy_setopt(
        curl,
        CURLOPT_TIMEOUT,
        0L);

    curl_easy_setopt(
        curl,
        CURLOPT_FAILONERROR,
        1L);

    if (headerList != nullptr) {
        curl_easy_setopt(
            curl,
            CURLOPT_HTTPHEADER,
            headerList);
    }

    CURLcode rc =
        curl_easy_perform(curl);

    {
        std::lock_guard<std::mutex> lock(
            m_connectMutex);

        if (!m_connectionComplete)
        {
            m_connectionComplete = true;
            m_connectionSuccessful =
                (rc == CURLE_OK);
        }
    }
    m_connectCV.notify_all();

    //
    // Cancelled by provider or source
    //
    if (m_cancelled.load() ||
        (m_cancelToken &&
        m_cancelToken->load()))
    {
        m_status =
            SynthesisStatus::Cancelled;
    }
    else if (rc != CURLE_OK) {

        TTSLOG_ERROR(
            "Download failed for URL=%s rc=%d error=%s",
            m_url.c_str(),
            rc,
            curl_easy_strerror(rc));

        switch (rc) {

        case CURLE_OPERATION_TIMEDOUT:
            m_status =
            SynthesisStatus::Timeout;
            break;

        case CURLE_COULDNT_CONNECT:
        case CURLE_COULDNT_RESOLVE_HOST:
        case CURLE_COULDNT_RESOLVE_PROXY:
        case CURLE_SSL_CONNECT_ERROR:
            m_status =
                SynthesisStatus::NetworkError;
            break;

         default:
            m_status =
                SynthesisStatus::ServerError;
         break;
        }
    }
    else {
        m_status =
            SynthesisStatus::Ok;
    }

    if (headerList != nullptr) {
        curl_slist_free_all(
            headerList);
    }

    curl_easy_cleanup(curl);

    {
        std::lock_guard<std::mutex> lock(
            m_mutex);

        m_eos = true;
    }
    TTSLOG_INFO(
        "HttpAudioSource finished");
    m_cv.notify_all();

}
bool HttpAudioSource::waitForConnection(
        uint32_t timeoutMs)
{
    std::unique_lock<std::mutex> lock(
        m_connectMutex);

    if (!m_connectCV.wait_for(
            lock,
            std::chrono::milliseconds(timeoutMs),
            [this]()
            {
                return m_connectionComplete;
            }))
    {
        return false;
    }

    return m_connectionSuccessful;
}

int HttpAudioSource::read(
        uint8_t* dst,
        size_t max)
{
    if (dst == nullptr || max == 0) {
        return -1;
    }

    std::unique_lock<std::mutex> lock(
        m_mutex);

    m_cv.wait(
        lock,
        [this]()
        {
            return
                !m_buffer.empty() ||
                m_eos ||
                m_cancelled.load() || 
                (m_cancelToken && 
                m_cancelToken->load());
        });
    TTSLOG_INFO(
        "HttpAudioSource buffer state: %zu bytes available",
        m_buffer.size());
    if (m_cancelled.load() || (m_cancelToken && m_cancelToken->load())) {

        m_status =
            SynthesisStatus::Cancelled;

        return -1;
    }

    if (m_buffer.empty() && m_eos) {
        return 0;
    }

    const size_t bytesToCopy =
        std::min(
            max,
            m_buffer.size());

    for (size_t i = 0; i < bytesToCopy; ++i) {
        dst[i] = m_buffer.front();
        m_buffer.pop_front();
    }

    lock.unlock();

    m_cv.notify_all();
    TTSLOG_INFO(
        "HttpAudioSource read %d bytes",
        static_cast<int>(bytesToCopy));

    return static_cast<int>(bytesToCopy);
}

void HttpAudioSource::cancel()
{
    m_cancelled.store(true);

    {
        std::lock_guard<std::mutex> lock(
            m_mutex);

        m_status =
            SynthesisStatus::Cancelled;
    }
    TTSLOG_INFO(
        "HttpAudioSource cancelled");
    m_cv.notify_all();
}

SynthesisStatus
HttpAudioSource::lastStatus() const
{
    TTSLOG_INFO(
        "Last status requested: %d",
        static_cast<int>(m_status));
    return m_status;
}

} // namespace rdk::tts