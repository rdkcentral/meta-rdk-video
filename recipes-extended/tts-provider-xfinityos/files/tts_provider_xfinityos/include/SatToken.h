#pragma once

//#include "TTSCommon.h"
#ifndef MODULE_NAME
#define MODULE_NAME ttsproviderxfinityos
#endif

#include <WPEFramework/core/core.h>
#include <WPEFramework/core/core.h>
#include <WPEFramework/plugins/Service.h>
#include <string>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>

namespace WPEFramework {
namespace Plugin {
namespace TTS {

class SatToken
{
public:

    static SatToken* getInstance(
            const std::string& callsign);

    ~SatToken();

    std::string getSAT();

private:

    explicit SatToken(
            const std::string& callsign);

    SatToken(
            const SatToken&) = delete;

    SatToken& operator=(
            const SatToken&) = delete;

private:

    std::string getSecurityToken();

    void getServiceAccessToken();

    void serviceAccessTokenChangedEventHandler(
            const JsonObject& parameters);

private:

    static std::mutex s_instanceMutex;

    static std::map<
            std::string,
            std::unique_ptr<SatToken>>
            s_instances;

private:

    WPEFramework::JSONRPC::LinkType<
            WPEFramework::Core::JSON::IElement>*
            m_authService{nullptr};

    std::string m_SatToken;

    std::string m_callsign;

    std::mutex m_mutex;

    bool m_eventRegistered{false};

    std::atomic<bool> m_tokenUpdated{false};
};

} // namespace TTS
} // namespace Plugin
} // namespace WPEFramework
