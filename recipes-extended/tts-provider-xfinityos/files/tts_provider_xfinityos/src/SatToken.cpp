#include "SatToken.h"

#if defined(SECURITY_TOKEN_ENABLED) && \
   ((SECURITY_TOKEN_ENABLED == 0) || (SECURITY_TOKEN_ENABLED == false))

#define GetSecurityToken(a, b) 0
#define GetToken(a, b, c) 0

#else

#include <WPEFramework/securityagent/securityagent.h>
#include <WPEFramework/securityagent/SecurityTokenUtil.h>

#endif

#ifdef UNIT_TESTING
#include "WPEFramework/interfaces/IAuthService.h"
#endif

#include <algorithm>

#define MAX_SECURITY_TOKEN_SIZE 1024
#define CALLSIGN_VER ".1"

namespace WPEFramework {
namespace Plugin {
namespace TTS {

std::mutex SatToken::s_instanceMutex;

std::map<
    std::string,
    std::unique_ptr<SatToken>>
SatToken::s_instances;

SatToken* SatToken::getInstance(
        const std::string& callsign)
{
    std::lock_guard<std::mutex> lock(
            s_instanceMutex);

    auto it = s_instances.find(callsign);

    if (it != s_instances.end()) {
        return it->second.get();
    }

    /*auto instance =
        std::make_unique<SatToken>(
                callsign); */
    auto instance = std::unique_ptr<SatToken>(
    new SatToken(callsign));

    SatToken* ptr =
        instance.get();

    s_instances.emplace(
            callsign,
            std::move(instance));

    return ptr;
}

SatToken::SatToken(
        const std::string& callsign)
{
    m_callsign = callsign;
    m_callsign.append(CALLSIGN_VER);

    std::string token =
        getSecurityToken();

    if (token.empty()) {

        m_authService =
            new WPEFramework::JSONRPC::LinkType<
                WPEFramework::Core::JSON::IElement>(
                    _T(m_callsign.c_str()),
                    "");
    }
    else {

        m_authService =
            new WPEFramework::JSONRPC::LinkType<
                WPEFramework::Core::JSON::IElement>(
                    _T(m_callsign.c_str()),
                    "",
                    false,
                    token);
    }

    getServiceAccessToken();
}

SatToken::~SatToken()
{
    if (m_authService != nullptr) {

        if (m_eventRegistered) {

            m_authService->Unsubscribe(
                    1000,
                    "serviceAccessTokenChanged");

            m_eventRegistered = false;
        }

        delete m_authService;
        m_authService = nullptr;
    }
}

std::string SatToken::getSecurityToken()
{
    std::string token = "token=";

    int tokenLength = 0;

    unsigned char buffer[MAX_SECURITY_TOKEN_SIZE] =
        {0};

    static std::string endpoint;

    if (endpoint.empty()) {

        Core::SystemInfo::GetEnvironment(
                _T("THUNDER_ACCESS"),
                endpoint);
    }

    if (endpoint.empty()) {

        Core::File file(
                "/etc/WPEFramework/config.json");

        if (file.Open(true)) {

            JsonObject config;

            if (config.IElement::FromFile(file)) {

                std::string binding =
                    config.Get("binding")
                        .String();

                std::string port =
                    config.Get("port")
                        .String();

                if (!binding.empty() &&
                    !port.empty()) {

                    endpoint =
                        binding + ":" + port;
                }
            }

            file.Close();
        }

        if (endpoint.empty()) {
            endpoint = "127.0.0.1:9998";
        }

        Core::SystemInfo::SetEnvironment(
                _T("THUNDER_ACCESS"),
                endpoint);
    }

    std::string payload =
        "http://localhost";

    if (payload.empty()) {

        tokenLength =
            GetSecurityToken(
                    sizeof(buffer),
                    buffer);
    }
    else {

        int payloadLength =
            std::min(
                static_cast<int>(
                    sizeof(buffer)),
                static_cast<int>(
                    payload.length()));

        memcpy(
            buffer,
            payload.c_str(),
            payloadLength);

        tokenLength =
            GetToken(
                sizeof(buffer),
                payloadLength,
                buffer);
    }

    if (tokenLength > 0) {

        token.append(
            reinterpret_cast<char*>(
                buffer));
    }
    else {

        token.clear();
    }

    return token;
}

std::string SatToken::getSAT()
{
    if (m_tokenUpdated.load(
            std::memory_order_acquire))
    {
        getServiceAccessToken();

        m_tokenUpdated.store(
                false,
                std::memory_order_release);
    }

    std::lock_guard<std::mutex> lock(
            m_mutex);

    return m_SatToken;
}

void SatToken::getServiceAccessToken()
{
    if (m_authService == nullptr) {
        return;
    }

    JsonObject params;
    JsonObject result;

#ifndef UNIT_TESTING

    uint32_t status =
        m_authService->Invoke<
            JsonObject,
            JsonObject>(
                1000,
                "getServiceAccessToken",
                params,
                result);

#else

    WPEFramework::Exchange::IAuthService*
        authMock = nullptr;

    WPEFramework::Exchange::IAuthService::
        GetServiceAccessTokenResult satResult;

    uint32_t status =
        authMock->GetServiceAccessToken(
                satResult);

    if (status ==
            Core::ERROR_NONE)
    {
        result["token"] =
            satResult.token;
    }

#endif

    if ((status == Core::ERROR_NONE) &&
        result.HasLabel("token"))
    {
        std::lock_guard<std::mutex> lock(
                m_mutex);

        m_SatToken =
            result["token"].String();
    }

#ifndef UNIT_TESTING

    if (!m_eventRegistered)
    {
        uint32_t subscribeStatus =
            m_authService->Subscribe<
                JsonObject>(
                    1000,
                    "serviceAccessTokenChanged",
                    &SatToken::
                       serviceAccessTokenChangedEventHandler,
                    this);

        if (subscribeStatus ==
                Core::ERROR_NONE)
        {
            m_eventRegistered = true;
        }
    }

#else

    m_eventRegistered = true;

#endif
}

void SatToken::serviceAccessTokenChangedEventHandler(
        const JsonObject&)
{
    m_tokenUpdated.store(
            true,
            std::memory_order_release);
}

} // namespace TTS
} // namespace Plugin
} // namespace WPEFramework
