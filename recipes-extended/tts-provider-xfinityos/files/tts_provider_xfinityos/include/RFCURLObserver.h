#pragma once

//#include "TTSCommon.h"
#ifndef MODULE_NAME
#define MODULE_NAME ttsproviderxfinityos
#endif

#include <WPEFramework/core/core.h>
#include <mutex>
#include <memory>
#include <string>
#include <WPEFramework/plugins/Service.h>
#include <WPEFramework/interfaces/ISystemServices.h>

namespace WPEFramework {
namespace Plugin {
namespace TTS {

class RFCURLObserver
{
public:
    static RFCURLObserver* getInstance();

    void start();

    std::string rfcEndpoint() const;
    bool isRFCEnabled() const;

    ~RFCURLObserver();

private:
    RFCURLObserver() = default;

    RFCURLObserver(
        const RFCURLObserver&) = delete;

    RFCURLObserver& operator=(
        const RFCURLObserver&) = delete;

    void fetchURLFromConfig();

    std::string getSecurityToken();

    void registerNotification();

    void onDeviceMgtUpdateReceivedHandler(
        const JsonObject& parameters);

private:
    mutable std::mutex m_mutex;

    std::string m_rfcEndpoint;

    std::atomic<bool> m_eventRegistered{ false };
    std::atomic<bool> m_shutdown{false};

    std::once_flag m_startOnce;
    std::thread m_subscriptionThread;

    std::unique_ptr<
        WPEFramework::JSONRPC::LinkType<
            WPEFramework::Core::JSON::IElement>>
        m_systemService;
};

} // namespace TTS
} // namespace Plugin
} // namespace WPEFramework