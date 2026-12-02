#pragma once

//#include "TTSCommon.h"
#ifndef MODULE_NAME
#define MODULE_NAME ttsproviderxfinityos
#endif

#include <WPEFramework/core/core.h>
#include <WPEFramework/plugins/Service.h>

namespace WPEFramework {
namespace Plugin {
namespace TTS {

class NetworkStatusObserver
{
public:

    static NetworkStatusObserver* getInstance();

    bool isConnected();

    ~NetworkStatusObserver();

private:

    NetworkStatusObserver() = default;

    NetworkStatusObserver(
            const NetworkStatusObserver&) = delete;

    NetworkStatusObserver& operator=(
            const NetworkStatusObserver&) = delete;

private:

    std::string getSecurityToken();

    void onConnectionStatusChangedEventHandler(
            const JsonObject& parameters);

private:

    WPEFramework::JSONRPC::LinkType<
            WPEFramework::Core::JSON::IElement>*
            m_networkService{nullptr};

    bool m_isConnected{false};

    bool m_eventRegistered{false};
};

} // namespace TTS
} // namespace Plugin
} // namespace WPEFramework
