#include "RFCURLObserver.h"

#include "UtilsgetRFCConfig.h"
//#include "UtilsLogging.h"
#include "Logger.h"


#define SYSTEMSERVICE_CALLSIGN "org.rdk.System"

#if defined(SECURITY_TOKEN_ENABLED) && \
    ((SECURITY_TOKEN_ENABLED == 0) || \
     (SECURITY_TOKEN_ENABLED == false))

#define GetSecurityToken(a, b) 0
#define GetToken(a, b, c) 0

#else

#include <WPEFramework/securityagent/securityagent.h>
#include <WPEFramework/securityagent/SecurityTokenUtil.h>

#endif

#define MAX_SECURITY_TOKEN_SIZE 1024

#define SYSTEMSERVICE_CALLSIGN \
    "org.rdk.System"

#define SYSTEMSERVICE_CALLSIGN_VER \
    SYSTEMSERVICE_CALLSIGN ".1"

#define RETRY_DELAY_MS 2000

namespace WPEFramework {
namespace Plugin {
namespace TTS {

RFCURLObserver*
RFCURLObserver::getInstance()
{
    static RFCURLObserver instance;

    return &instance;
}

void RFCURLObserver::start()
{
    std::call_once(
        m_startOnce,
        [this]()
        {
            fetchURLFromConfig();

            m_subscriptionThread =
                std::thread(
                    &RFCURLObserver::registerNotification,
                    this);
        });
}

std::string RFCURLObserver::rfcEndpoint() const
{
    std::lock_guard<std::mutex> lock(
        m_mutex);

    return m_rfcEndpoint;
}

bool RFCURLObserver::isRFCEnabled() const
{
    std::lock_guard<std::mutex> lock(
        m_mutex);

    return !m_rfcEndpoint.empty();
}

void RFCURLObserver::fetchURLFromConfig()
{
    RFC_ParamData_t param;
    bool rfcURLSet = false;

#ifndef UNIT_TESTING
    rfcURLSet =
        Utils::getRFCConfig(
            "Device.DeviceInfo."
            "X_RDKCENTRAL-COM_RFC."
            "TextToSpeech.URL",
            param);
#endif

    if (!rfcURLSet)
    {
        TTSLOG_ERROR(
            "Reading TTS URL RFC failed");

        return;
    }

    {
        std::lock_guard<std::mutex> lock(
            m_mutex);

        m_rfcEndpoint = param.value;
    }

    TTSLOG_INFO(
        "RFC endpoint updated: %s",
        param.value);
}

std::string RFCURLObserver::getSecurityToken()
{
    std::string token = "token=";

    int tokenLength = 0;

    unsigned char buffer[
        MAX_SECURITY_TOKEN_SIZE] = {0};

    static std::string endpoint;

    if (endpoint.empty())
    {
        Core::SystemInfo::GetEnvironment(
            _T("THUNDER_ACCESS"),
            endpoint);

        TTSLOG_INFO(
            "Thunder endpoint from env - %s",
            endpoint.c_str());
    }

    if (endpoint.empty())
    {
        Core::File file(
            "/etc/WPEFramework/config.json");

        if (file.Open(true))
        {
            JsonObject config;

            if (config.IElement::FromFile(file))
            {
                Core::JSON::String port =
                    config.Get("port");

                Core::JSON::String binding =
                    config.Get("binding");

                if (!binding.Value().empty() &&
                    !port.Value().empty())
                {
                    endpoint =
                        binding.Value() +
                        ":" +
                        port.Value();
                }
            }

            file.Close();
        }

        if (endpoint.empty())
        {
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

    if (payload.empty())
    {
        tokenLength =
            GetSecurityToken(
                sizeof(buffer),
                buffer);
    }
    else
    {
        int length =
            std::min(
                static_cast<int>(sizeof(buffer)),
                static_cast<int>(payload.length()));

        ::memcpy(
            buffer,
            payload.c_str(),
            length);

        tokenLength =
            GetToken(
                sizeof(buffer),
                length,
                buffer);
    }

    if (tokenLength > 0)
    {
        token.append(
            reinterpret_cast<char*>(buffer));
    }
    else
    {
        token.clear();
    }

    return token;
}

void RFCURLObserver::registerNotification()
{
    if (m_eventRegistered.load())
    {
        return;
    }

    const std::string token =
        getSecurityToken();

    if (token.empty())
    {
        m_systemService =
            std::make_unique<
                JSONRPC::LinkType<
                    Core::JSON::IElement>>(
                        _T(
                            SYSTEMSERVICE_CALLSIGN_VER),
                        "");
    }
    else
    {
        m_systemService =
            std::make_unique<
                JSONRPC::LinkType<
                    Core::JSON::IElement>>(
                        _T(
                            SYSTEMSERVICE_CALLSIGN_VER),
                        "",
                        false,
                        token);
    }

    while (!m_shutdown.load() &&
       !m_eventRegistered.load())
    {
        uint32_t status =
            m_systemService->Subscribe<
                JsonObject>(
                    3000,
                    "onDeviceMgtUpdateReceived",
                    &RFCURLObserver::
                        onDeviceMgtUpdateReceivedHandler,
                    this);

        if (status == Core::ERROR_NONE)
        {
            m_eventRegistered.store(
                true);

            TTSLOG_INFO(
                "Subscribed to "
                "onDeviceMgtUpdateReceived");

            break;
        }

        TTSLOG_ERROR(
            "Failed to subscribe to "
            "onDeviceMgtUpdateReceived. "
            "Retrying...");

        std::this_thread::sleep_for(
            std::chrono::milliseconds(
                RETRY_DELAY_MS));
    }
}

void RFCURLObserver::
onDeviceMgtUpdateReceivedHandler(
    const JsonObject& parameters)
{
    if (parameters["source"].String() ==
        "rfc")
    {
        fetchURLFromConfig();

        TTSLOG_INFO(
            "RFC update notification "
            "received");
    }
}

RFCURLObserver::~RFCURLObserver()
{
    m_shutdown.store(true);

    if (m_subscriptionThread.joinable())
    {
        m_subscriptionThread.join();
    }

    if (m_systemService &&
        m_eventRegistered.load())
    {
        m_systemService->Unsubscribe(
            3000,
            "onDeviceMgtUpdateReceived");
    }

    m_systemService.reset();
}

} // namespace TTS
} // namespace Plugin
} // namespace WPEFramework