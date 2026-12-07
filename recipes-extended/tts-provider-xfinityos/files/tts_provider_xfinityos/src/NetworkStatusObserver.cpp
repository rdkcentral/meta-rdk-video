#include "NetworkStatusObserver.h"
#include "Logger.h"

#if defined(SECURITY_TOKEN_ENABLED) && \
   ((SECURITY_TOKEN_ENABLED == 0) || (SECURITY_TOKEN_ENABLED == false))

#define GetSecurityToken(a,b) 0
#define GetToken(a,b,c) 0

#else

#include <WPEFramework/securityagent/securityagent.h>
#include <WPEFramework/securityagent/SecurityTokenUtil.h>

#endif

#ifdef UNIT_TESTING
#include "WPEFramework/interfaces/INetworkManager.h"
#endif

#include <algorithm>

#define MAX_SECURITY_TOKEN_SIZE 1024

#define NETWORK_CALLSIGN "org.rdk.Network"
#define NETWORK_CALLSIGN_VER NETWORK_CALLSIGN ".1"

namespace WPEFramework {
namespace Plugin {
namespace TTS {

NetworkStatusObserver*
NetworkStatusObserver::getInstance()
{
    static NetworkStatusObserver* instance =
            new NetworkStatusObserver();

    return instance;
}

NetworkStatusObserver::~NetworkStatusObserver()
{
    if (m_networkService != nullptr) {

        if (m_eventRegistered) {

            m_networkService->Unsubscribe(
                    3000,
                    "onInternetStatusChange");

            m_eventRegistered = false;
        }

        delete m_networkService;
        m_networkService = nullptr;
    }
}

std::string
NetworkStatusObserver::getSecurityToken()
{
    std::string token = "token=";

    int tokenLength = 0;

    unsigned char buffer[MAX_SECURITY_TOKEN_SIZE] = {0};

    static std::string endpoint;

    if (endpoint.empty()) {

        Core::SystemInfo::GetEnvironment(
                _T("THUNDER_ACCESS"),
                endpoint);

        TTSLOG_INFO(
                "Thunder endpoint from env - %s",
                endpoint.c_str());
    }

    if (endpoint.empty()) {

        Core::File file(
                "/etc/WPEFramework/config.json");

        if (file.Open(true)) {

            JsonObject config;

            if (config.IElement::FromFile(file)) {

                std::string binding =
                        config.Get("binding").String();

                std::string port =
                        config.Get("port").String();

                if (!binding.empty() &&
                    !port.empty())
                {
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

        TTSLOG_INFO(
                "Thunder endpoint from config - %s",
                endpoint.c_str()); 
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
                        static_cast<int>(sizeof(buffer)),
                        static_cast<int>(payload.length()));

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
                reinterpret_cast<char*>(buffer));
    }
    else {

        token.clear();
    }

    return token;
}

bool
NetworkStatusObserver::isConnected()
{
    if (m_networkService == nullptr) {

        std::string token =
                getSecurityToken();

        if (token.empty()) {

            m_networkService =
                new WPEFramework::JSONRPC::LinkType<
                    WPEFramework::Core::JSON::IElement>(
                        _T(NETWORK_CALLSIGN_VER),
                        "");
        }
        else {

            m_networkService =
                new WPEFramework::JSONRPC::LinkType<
                    WPEFramework::Core::JSON::IElement>(
                        _T(NETWORK_CALLSIGN_VER),
                        "",
                        false,
                        token);
        }

        JsonObject params;
        JsonObject result;

#ifndef UNIT_TESTING

        uint32_t status =
            m_networkService->Invoke<
                    JsonObject,
                    JsonObject>(
                        3000,
                        "isConnectedToInternet",
                        params,
                        result);

#else

        WPEFramework::Exchange::INetworkManager*
                networkManager = nullptr;

        std::string ipVersion;
        std::string iface;

        WPEFramework::Exchange::INetworkManager::
                InternetStatus internetStatus;

        uint32_t status =
            networkManager->IsConnectedToInternet(
                    ipVersion,
                    iface,
                    internetStatus);

        if (status == Core::ERROR_NONE) {

            result["connectedToInternet"] = true;
        }

#endif

        if ((status == Core::ERROR_NONE) &&
            result.HasLabel("connectedToInternet"))
        {
            m_isConnected =
                    result["connectedToInternet"]
                            .Boolean();
        }
        else {

            TTSLOG_ERROR(
                    "%s invocation failed (%d)",
                    NETWORK_CALLSIGN_VER,
                    status);

            m_isConnected = false;
        }
    }

    if (!m_eventRegistered &&
        m_networkService != nullptr)
    {
        if (m_networkService->Subscribe<JsonObject>(
                    3000,
                    "onInternetStatusChange",
                    &NetworkStatusObserver::
                        onConnectionStatusChangedEventHandler,
                    this)
                == Core::ERROR_NONE)
        {
            m_eventRegistered = true;

            TTSLOG_INFO(
                    "Subscribed to "
                    "onInternetStatusChange");
        }
        else {

            TTSLOG_ERROR(
                    "Failed to subscribe to "
                    "onInternetStatusChange");
        }
    }
   
   TTSLOG_INFO(
            "vishnu debug Current internet connection status: %s",
            m_isConnected ? "CONNECTED" : "DISCONNECTED");

    return true;
}

void
NetworkStatusObserver::onConnectionStatusChangedEventHandler(
        const JsonObject& parameters)
{
    if (!parameters.HasLabel("status")) {
        return;
    }

    std::string status =
            parameters["status"].String();

    m_isConnected =
            (status == "FULLY_CONNECTED");

    TTSLOG_INFO(
            "Internet status changed to %s",
            status.c_str());
}

} // namespace TTS
} // namespace Plugin
} // namespace WPEFramework
