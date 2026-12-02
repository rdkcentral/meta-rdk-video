#pragma once

#include "ITTSProvider.h"

#include <curl/curl.h>

#include <thread>
#include <mutex>
#include <deque>
#include <condition_variable>
#include <atomic>

namespace rdk::tts {

class HttpAudioSource : public IAudioSource
{
public:

    HttpAudioSource(
            const std::string& url,
            const std::vector<std::string>& headers,
            std::shared_ptr<std::atomic<bool>> cancelToken);

    ~HttpAudioSource();

    bool start();

    int read(
            uint8_t* dst,
            size_t max) override;

    void cancel() override;

    SynthesisStatus lastStatus() const override;

    bool waitForConnection(
        uint32_t timeoutMs);

private:

    static size_t writeCallback(
            void* ptr,
            size_t size,
            size_t nmemb,
            void* userdata);

    void downloadWorker();

private:

    std::string m_url;

    std::vector<std::string> m_headers;

    std::thread m_thread;

    std::deque<uint8_t> m_buffer;

    std::mutex m_mutex;
    std::mutex m_connectMutex;
    std::condition_variable m_cv;
    std::condition_variable m_connectCV;
    std::shared_ptr<std::atomic<bool>> m_cancelToken;

    bool m_eos{false};
    bool m_connectionComplete {false};
    bool m_connectionSuccessful {false};

    std::atomic<bool> m_cancelled{false};

    SynthesisStatus m_status{
        SynthesisStatus::Ok
    };

    CURL* m_curl{nullptr};

    static constexpr size_t BUFFER_LIMIT =
            64 * 1024;
};

}
