/*
* If not stated otherwise in this file or this component's LICENSE file the
* following copyright and licenses apply:
*
* Copyright 2024 RDK Management
*
* Licensed under the Apache License, Version 2.0 (the "License");
* you may not use this file except in compliance with the License.
* You may obtain a copy of the License at
*
* http://www.apache.org/licenses/LICENSE-2.0
*
* Unless required by applicable law or agreed to in writing, software
* distributed under the License is distributed on an "AS IS" BASIS,
* WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
* See the License for the specific language governing permissions and
* limitations under the License.
*/

#include <iomanip>      /* for std::setw, std::setfill */
#include <atomic>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sys/stat.h>
#ifdef APP_MANAGER_RESOURCE_MONITOR
#include <sys/statvfs.h>
#endif
#include <json/json.h>
#include "AppManagerImplementation.h"
#include "AppManagerTelemetryReporting.h"
#include "UtilsAppManagerTelemetry.h"

#define TIME_DATA_SIZE           200
#define AICONFIGURATION_JSON_PATH "/etc/rdk/rdkappmanagers.json"
static std::atomic<bool> sRunning{false};

#ifdef APP_MANAGER_RESOURCE_MONITOR
namespace {
void loadHibernationSettings(std::string& storagePath, bool& hibernationEnabled)
{
    std::ifstream configFile(AICONFIGURATION_JSON_PATH);
    if (!configFile.is_open())
        return;

    Json::Value root;
    Json::CharReaderBuilder builder;
    builder["allowComments"] = true;
    builder["strictRoot"] = false;
    std::string errors;
    if (!Json::parseFromStream(builder, configFile, &root, &errors))
    {
        LOGWARN("Could not parse '%s' for hibernation settings: %s",
                AICONFIGURATION_JSON_PATH, errors.c_str());
        return;
    }

    if (!root.isObject() || !root["apps"].isObject())
        return;
    const Json::Value& hibernate = root["apps"]["hibernate"];
    if (!hibernate.isObject())
        return;

    if (hibernate["enable"].isBool())
        hibernationEnabled = hibernate["enable"].asBool();
    if (hibernate["flashStoragePath"].isString())
        storagePath = hibernate["flashStoragePath"].asString();
}
} // namespace
#endif

RDKAM_DEFINE_TELEMETRY_CLIENT(WPEFramework::Plugin::AppManagerTelemetryReporting, "appManagerBootstrapTime")

namespace WPEFramework {
namespace Plugin {

SERVICE_REGISTRATION(AppManagerImplementation, 1, 0);
AppManagerImplementation* AppManagerImplementation::_instance = nullptr;

AppManagerImplementation::AppManagerImplementation()
: mAdminLock()
, mAppManagerNotification()
, mLifecycleInterfaceConnector(nullptr)
, mPersistentStoreRemoteStoreObject(nullptr)
, mPackageManagerHandlerObject(nullptr)
, mPackageManagerInstallerObject(nullptr)
, mStorageManagerRemoteObject(nullptr) 
#ifdef APP_MANAGER_RESOURCE_MONITOR
, mResourceMonitorRemoteObject(nullptr)
#endif
, mCurrentservice(nullptr)
, mPackageManagerNotification(*this)
#ifdef APP_MANAGER_RESOURCE_MONITOR
, mResourceMonitorNotification(*this)
#endif
, mEnhancedLoggingEnabled(false)
, mAppManagerWorkerThread()
#ifdef APP_MANAGER_RESOURCE_MONITOR
, mHibernationStoragePath("/media/apps/memcr")
#endif
{
    LOGINFO("Create AppManagerImplementation Instance");
#ifdef APP_INFRA_ENHANCED_LOGGING_INDICATOR
    struct stat buffer;
    mEnhancedLoggingEnabled = (stat(APP_INFRA_ENHANCED_LOGGING_INDICATOR, &buffer) == 0);
    LOGINFO("Enhanced logging enabled: %s (indicator: %s)",
            mEnhancedLoggingEnabled ? "true" : "false",
            APP_INFRA_ENHANCED_LOGGING_INDICATOR);
#endif
    if (nullptr == AppManagerImplementation::_instance)
    {
        AppManagerImplementation::_instance = this;
    }
}

AppManagerImplementation* AppManagerImplementation::getInstance()
{
    return _instance;
}

AppManagerImplementation::~AppManagerImplementation()
{
    LOGINFO("Delete AppManagerImplementation Instance");
    _instance = nullptr;
    sRunning.store(false);
    mAppRequestListCV.notify_all();
#ifdef APP_MANAGER_RESOURCE_MONITOR
    {
        std::lock_guard<std::mutex> preloadLock(mPendingPreloadLock);
        mPendingPreloads.clear();
    }
#endif
    if (mAppManagerWorkerThread.joinable())
    {
        mAppManagerWorkerThread.join();
        LOGINFO("App Manager Worker Thread joined successfully");
    }

#ifdef APP_MANAGER_RESOURCE_MONITOR
    if (mStateTransitionManager)
    {
        mStateTransitionManager->Stop();
        mStateTransitionManager.reset();
    }
#endif
    if (nullptr != mLifecycleInterfaceConnector)
    {
        mLifecycleInterfaceConnector->releaseLifecycleManagerRemoteObject();
        delete mLifecycleInterfaceConnector;
        mLifecycleInterfaceConnector = nullptr;
    }
    releasePersistentStoreRemoteStoreObject();
    releasePackageManagerObject();
    releaseStorageManagerRemoteObject();
#ifdef APP_MANAGER_RESOURCE_MONITOR
    releaseResourceMonitorRemoteObject();
#endif
    if (nullptr != mCurrentservice)
    {
       mCurrentservice->Release();
       mCurrentservice = nullptr;
    }

    // Clear all AppInfo entries so stale data does not leak across
    // plugin deactivate/activate cycles (AppInfoManager is a
    // process-wide singleton that outlives this instance).
    AppInfoManager::getInstance().clear();
    SYSLOG(Logging::Shutdown, (_T("AppManagerImplementation: AppInfoManager cleared")));
}

/**
 * Register a notification callback
 */
Core::hresult AppManagerImplementation::Register(Exchange::IAppManager::INotification *notification)
{
    ASSERT (nullptr != notification);

    mAdminLock.Lock();

    if (std::find(mAppManagerNotification.begin(), mAppManagerNotification.end(), notification) == mAppManagerNotification.end())
    {
        LOGINFO("Register notification");
        mAppManagerNotification.push_back(notification);
        notification->AddRef();
    }

    mAdminLock.Unlock();

    return Core::ERROR_NONE;
}

void AppManagerImplementation::AppManagerWorkerThread(void)
{
    while (sRunning.load())
    {
        std::shared_ptr<AppManagerRequest> request = nullptr;
        {
            std::unique_lock<std::mutex> lock(mAppManagerLock);
            mAppRequestListCV.wait(lock, [this] { return !mAppRequestList.empty() || !sRunning.load(); });

            if (!sRunning.load() || mAppRequestList.empty()) {
                continue;
            }

            request = mAppRequestList.front();
            mAppRequestList.pop_front();
        }

        if (request != nullptr)
        {
            CurrentAction action = request->mRequestAction;

            switch (action)
            {
                case APP_ACTION_LAUNCH:
                case APP_ACTION_PRELOAD:
                {
                    if (nullptr == request->mRequestParam)
                    {
                        LOGERR("Invalid request payload: action=%d requestParam=null", static_cast<int>(action));
                    }
                    else if (auto appRequestParam = std::static_pointer_cast<AppLaunchRequestParam>(request->mRequestParam))
                    {
                        string appId = appRequestParam->appId;
                        // Capture timestamp before packageLock to include packageManager lock time
                        AppManagerTelemetryReporting& appManagerTelemetryReporting = AppManagerTelemetryReporting::getInstance();
                        time_t actualStartTime = appManagerTelemetryReporting.getCurrentTimestampMs();
                        PackageInfo packageData;
                        packageData.version = appRequestParam->packageVersion;
                        Exchange::IPackageHandler::LockReason lockReason = Exchange::IPackageHandler::LockReason::LAUNCH;
                        bool deferredReplacementLockCandidate = false;
                        std::string deferredReplacementVersion;
                        if ((APP_ACTION_LAUNCH == action) && (false == packageData.version.empty()) && (nullptr != mLifecycleInterfaceConnector))
                        {
                            bool loadedForLaunch = false;
                            const Core::hresult loadedStatus = mLifecycleInterfaceConnector->isAppLoaded(appId, loadedForLaunch);
                            if ((Core::ERROR_NONE == loadedStatus) && loadedForLaunch &&
                                (Exchange::IAppManager::AppLifecycleState::APP_STATE_SUSPENDED ==
                                 AppInfoManager::getInstance().getAppNewState(appId)))
                            {
                                const std::string runningVersion = AppInfoManager::getInstance().getPackageInfoVersion(appId);
                                if ((false == runningVersion.empty()) && (0 != runningVersion.compare(packageData.version)))
                                {
                                    deferredReplacementLockCandidate = true;
                                    deferredReplacementVersion = packageData.version;
                                }
                            }
                        }
                        if ((APP_ACTION_PRELOAD == action) && (false == packageData.version.empty()) && (nullptr != mLifecycleInterfaceConnector))
                        {
                            bool loadedForPreload = false;
                            const Core::hresult loadedStatus = mLifecycleInterfaceConnector->isAppLoaded(appId, loadedForPreload);
                            if ((Core::ERROR_NONE == loadedStatus) && loadedForPreload &&
                                (Exchange::IAppManager::AppLifecycleState::APP_STATE_SUSPENDED ==
                                 AppInfoManager::getInstance().getAppNewState(appId)))
                            {
                                const std::string runningVersion = AppInfoManager::getInstance().getPackageInfoVersion(appId);
                                if ((false == runningVersion.empty()) && (0 != runningVersion.compare(packageData.version)))
                                {
                                    LOGINFO("Preload requested version %s for suspended loaded appId=%s running version=%s; using running version",
                                        packageData.version.c_str(), appId.c_str(), runningVersion.c_str());
                                    packageData.version = runningVersion;
                                }
                            }
                        }

                        bool packageLockAcquired = false;
                        Core::hresult status = packageLock(appId, packageData, lockReason, &packageLockAcquired);
                        bool launchInvoked = false;
                        const bool deferredReplacementLockAcquired = (deferredReplacementLockCandidate && (Core::ERROR_NONE == status) && (false == packageLockAcquired));
                        if (status == Core::ERROR_NONE)
                        {
                            // Update timestamp after packageLock succeeds (app entry now exists in mAppInfo)
                            updateCurrentActionTime(appId, actualStartTime, action);
                            std::string runtimeConfigPayload = packageData.configMetadata;
                            std::string payloadError;
                            Utils::RuntimeConfigPayload runtimeConfig;
                            if (!runtimeConfig.Parse(runtimeConfigPayload, payloadError))
                            {
                                LOGERR("Invalid runtime configuration payload for appId=%s: %s", appId.c_str(), payloadError.c_str());
                                appManagerTelemetryReporting.reportTelemetryErrorData(appId, action, AppManagerImplementation::ERROR_PACKAGE_INVALID);
                                status = Core::ERROR_INVALID_PARAMETER;
                            }
                            else
                            {
                                runtimeConfig.SetString("unpackedPath", packageData.unpackedPath);
#ifdef RALF_PACKAGE_SUPPORT_ENABLED
                                uint64_t userId = 0;
                                uint64_t groupId = 0;
                                bool userIdPresent = false;
                                bool groupIdPresent = false;
                                if (!runtimeConfig.GetUnsigned("userId", userId, userIdPresent, payloadError)
                                    || !runtimeConfig.GetUnsigned("groupId", groupId, groupIdPresent, payloadError))
                                {
                                    LOGERR("Invalid RALF runtime configuration for appId=%s: %s", appId.c_str(), payloadError.c_str());
                                    status = Core::ERROR_INVALID_PARAMETER;
                                }
                                else
                                {
                                    if (userIdPresent)
                                        runtimeConfig.SetUnsigned("userId", userId);
                                    if (groupIdPresent)
                                        runtimeConfig.SetUnsigned("groupId", groupId);
                                }
#endif // RALF_PACKAGE_SUPPORT_ENABLED
                                getCustomValues(runtimeConfig);
                                string launchArgs = appRequestParam->launchArgs;
                                JsonObject launchArgsObj;
                                launchArgsObj.FromString(launchArgs);
                                bool debugLaunchRequested = false;
                                if (launchArgsObj.HasLabel("debugger"))
                                {
                                    const JsonValue debuggerValue = launchArgsObj["debugger"];
                                    if (JsonValue::type::BOOLEAN == debuggerValue.Content())
                                    {
                                        debugLaunchRequested = debuggerValue.Boolean();
                                    }
                                    else if (JsonValue::type::STRING == debuggerValue.Content())
                                    {
                                        const std::string debuggerToken = debuggerValue.String();
                                        debugLaunchRequested = (!debuggerToken.empty() && (debuggerToken != "false") && (debuggerToken != "0"));
                                    }
                                }
                                runtimeConfig.SetBoolean("enableDebugger", debugLaunchRequested);
                                if (debugLaunchRequested)
                                {
                                    LOGINFO("Debugger launch requested for appId=%s", appId.c_str());
                                }

				AppInfoManager::getInstance().setRequestedLaunchVersion(appId, packageData.version);

                                // Preserve legacy behavior by appending launchArgs["env"] only for preload requests.
                                if ((Core::ERROR_NONE == status) && launchArgsObj.HasLabel("env"))
                                {
                                    if (launchArgsObj["env"].Content() != JsonValue::type::ARRAY)
                                    {
                                        payloadError = "launchArgs.env must be an array of strings";
                                        status = Core::ERROR_INVALID_PARAMETER;
                                    }
                                    else
                                    {
                                        const JsonArray& extraEnv = launchArgsObj["env"].Array();
                                        auto it = extraEnv.Elements();
                                        while (it.Next() && (status == Core::ERROR_NONE))
                                        {
                                            if (it.Current().Content() != JsonValue::type::STRING)
                                            {
                                                payloadError = "launchArgs.env must be an array of strings";
                                                status = Core::ERROR_INVALID_PARAMETER;
                                            }
                                            else if (!runtimeConfig.AppendString("envVariables", it.Current().String(), payloadError))
                                            {
                                                LOGERR("Failed to append launch environment for appId=%s: %s", appId.c_str(), payloadError.c_str());
                                                status = Core::ERROR_GENERAL;
                                            }
                                        }
                                    }
                                }
                                if ((status == Core::ERROR_NONE) && !runtimeConfig.Serialize(runtimeConfigPayload, payloadError))
                                {
                                    LOGERR("Failed to serialize runtime configuration for appId=%s: %s", appId.c_str(), payloadError.c_str());
                                    status = Core::ERROR_GENERAL;
                                }

                                if (status == Core::ERROR_NONE)
                                {
                                    mAdminLock.Lock();
                                    if (nullptr == mLifecycleInterfaceConnector)
                                    {
                                        LOGERR("mLifecycleInterfaceConnector is null, cannot process app %s", appId.c_str());
                                        status = Core::ERROR_GENERAL;
                                    }
                                    else if (action == APP_ACTION_LAUNCH)
                                    {
                                        launchInvoked = true;
                                        status = mLifecycleInterfaceConnector->launch(appId, appRequestParam->intent, launchArgs, runtimeConfigPayload);
                                        LOGINFO("Application Launch from thread returns with status %d", status);

                                        if (status != Core::ERROR_NONE)
                                        {
                                            LOGERR("launch failed status %d", status);
                                        }
                                    }
                                    else if (action == APP_ACTION_PRELOAD)
                                    {
                                        launchInvoked = true;
                                        string errorReason;
                                        status = mLifecycleInterfaceConnector->preLoadApp(appId, appRequestParam->intent, launchArgs, runtimeConfigPayload, errorReason);
                                        LOGINFO("Application preLoad from thread returns with status %d error %s", status, errorReason.c_str());

                                        if ((!errorReason.empty()) || (status != Core::ERROR_NONE))
                                        {
                                            LOGERR("preLoadApp failed reason %s status %d", errorReason.c_str(), status);
                                        }
                                    }
                                    mAdminLock.Unlock();
                                }
                            }
                            if ((Core::ERROR_NONE != status) && packageLockAcquired)
                            {
                                packageUnLock(appId);
                                handleOnAppLifecycleStateChanged(appId, "",
                                    Exchange::IAppManager::APP_STATE_UNKNOWN,
                                    Exchange::IAppManager::APP_STATE_UNLOADED,
                                    (Core::ERROR_INVALID_PARAMETER == status) ? Exchange::IAppManager::APP_ERROR_INVALID_PARAM : Exchange::IAppManager::APP_ERROR_UNKNOWN);
                                removeAppInfoByAppId(appId);
                            }
                            else if ((Core::ERROR_NONE != status) && deferredReplacementLockAcquired && (false == launchInvoked))
                            {
                                const Core::hresult releaseStatus = releaseDeferredReplacementLock(appId, deferredReplacementVersion);
                                if (Core::ERROR_NONE != releaseStatus)
                                {
                                    LOGERR("Failed to release deferred replacement lock after pre-launch failure for appId=%s requestedVersion=%s status=%d",
                                        appId.c_str(), deferredReplacementVersion.c_str(), releaseStatus);
                                }
                            }
                        }
                        else
                        {
                            bool installed = false;

                            IsInstalled(appId, installed);
                            LOGERR("packageLock failed for appId=%s installed=%d lockReason=%d status=%d", appId.c_str(), installed, static_cast<int>(lockReason), status);
                            handleOnAppLifecycleStateChanged(appId, "",
                                Exchange::IAppManager::APP_STATE_UNKNOWN,
                                Exchange::IAppManager::APP_STATE_UNLOADED,
                                (installed == true) ? Exchange::IAppManager::APP_ERROR_PACKAGE_LOCK : Exchange::IAppManager::APP_ERROR_NOT_INSTALLED);
                        }
                    }
                    break; /* APP_ACTION_LAUNCH | APP_ACTION_PRELOAD */
                }

                default:
                {
                    LOGERR("Invalid request action in worker thread: action=%d", static_cast<int>(action));
                }
                break;
            }
        }

    }
    {
        std::lock_guard<std::mutex> lock(mAppManagerLock);
        mAppRequestList.clear();
    }
}

/**
 * Unregister a notification callback
 */
Core::hresult AppManagerImplementation::Unregister(Exchange::IAppManager::INotification *notification )
{
    Core::hresult status = Core::ERROR_GENERAL;

    ASSERT (nullptr != notification);

    mAdminLock.Lock();

    auto itr = std::find(mAppManagerNotification.begin(), mAppManagerNotification.end(), notification);
    if (itr != mAppManagerNotification.end())
    {
        (*itr)->Release();
        LOGINFO("Unregister notification");
        mAppManagerNotification.erase(itr);
        status = Core::ERROR_NONE;
    }
    else
    {
        LOGERR("notification not found");
    }

    mAdminLock.Unlock();

    return status;
}

void AppManagerImplementation::dispatchEvent(EventNames event, const JsonObject &params)
{
    bool schedule = false;
    {
        std::lock_guard<std::mutex> lock(mEventQueueLock);
        mEventQueue.emplace_back(event, params);
        if (false == mEventDispatchScheduled)
        {
            mEventDispatchScheduled = true;
            schedule = true;
        }
    }
    if (schedule)
    {
        Core::IWorkerPool::Instance().Submit(Job::Create(this));
    }
}

void AppManagerImplementation::drainEvents()
{
    while (true)
    {
        std::pair<EventNames, JsonObject> next;
        {
            std::lock_guard<std::mutex> lock(mEventQueueLock);
            if (mEventQueue.empty())
            {
                mEventDispatchScheduled = false;
                return;
            }
            next = std::move(mEventQueue.front());
            mEventQueue.pop_front();
        }
        Dispatch(next.first, next.second);
    }
}

void AppManagerImplementation::Dispatch(EventNames event, const JsonObject params)
{
    string appId = "";
    string appInstanceId = "";

    switch(event)
    {
        case APP_EVENT_LIFECYCLE_STATE_CHANGED:
        {
            AppLifecycleState newState = Exchange::IAppManager::AppLifecycleState::APP_STATE_UNKNOWN;
            AppLifecycleState oldState = Exchange::IAppManager::AppLifecycleState::APP_STATE_UNKNOWN;
            AppErrorReason errorReason = Exchange::IAppManager::AppErrorReason::APP_ERROR_NONE;

            if (!(params.HasLabel("appId") && !(appId = params["appId"].String()).empty()))
            {
                LOGERR("appId not present or empty");
            }
            else if (!params.HasLabel("newState"))
            {
                LOGERR("newState not present");
            }
            else if (!params.HasLabel("oldState"))
            {
                LOGERR("oldState not present");
            }
            else if (!params.HasLabel("errorReason"))
            {
                LOGERR("errorReason not present");
            }
            else
            {
                appInstanceId = params.HasLabel("appInstanceId") ? params["appInstanceId"].String() : "";
                newState = static_cast<AppLifecycleState>(params["newState"].Number());
                oldState = static_cast<AppLifecycleState>(params["oldState"].Number());
                errorReason = static_cast<AppErrorReason>(params["errorReason"].Number());
                mAdminLock.Lock();
                bool flushAvailable = false;
                if (params.HasLabel("flush"))
                {  
                    flushAvailable = params["flush"].Boolean();
                }
                
                if (!flushAvailable)
                {
                    for (auto& notification : mAppManagerNotification)
                    {
                        notification->OnAppLifecycleStateChanged(appId, appInstanceId, newState, oldState, errorReason);
                    }
                }
                if ((Exchange::IAppManager::AppLifecycleState::APP_STATE_LOADING == oldState) && (Exchange::IAppManager::AppLifecycleState::APP_STATE_LOADING == newState))
                {
                    LOGERR("Transition from loading state failed. Killing the application ....");
                    Core::hresult status = Core::ERROR_UNAVAILABLE;
                    if (mLifecycleInterfaceConnector != nullptr)
                    {
                        status = mLifecycleInterfaceConnector->killApp(appId);
                    }
                    else
                    {
                        LOGERR("mLifecycleInterfaceConnector is null, cannot kill app %s", appId.c_str());
                    }
                    LOGERR("Kill app status in loading state [%d]....", static_cast<int>(status));
                }
                mAdminLock.Unlock();
            }
            break;
        }
        case APP_EVENT_INSTALLATION_STATUS:
        {
            string version = "";
            string installStatus = "";
            /* Check if 'packageId' exists and is not empty */
            appId = params.HasLabel("packageId") ? params["packageId"].String() : "";
            if (appId.empty())
            {
                LOGERR("appId is missing or empty");
            }
            else
            {
                installStatus = params.HasLabel("state") ? params["state"].String() : "";
                mAdminLock.Lock();
                for (auto& notification : mAppManagerNotification)
                {
                    if (installStatus == "INSTALLED")
                    {
                        version = params.HasLabel("version") ? params["version"].String() : "";
                        if (version.empty())
                        {
                            LOGERR("version is empty for installed app");
                        }
                        LOGINFO("OnAppInstalled appId %s version %s", appId.c_str(), version.c_str());
                        notification->OnAppInstalled(appId, version);
                    }
                    else if (installStatus == "UNINSTALLED")
                    {
                        LOGINFO("OnAppUninstalled appId %s", appId.c_str());
                        notification->OnAppUninstalled(appId);
                    }
                    else
                    {
                        LOGWARN("install status '%s' for appId %s", installStatus.c_str(), appId.c_str());
                    }
                }
                mAdminLock.Unlock();
            }
            break;
        }
        case APP_EVENT_LAUNCH_REQUEST:
        {
            string intent = "";
            string source = "";

            appId = params.HasLabel("appId") ? params["appId"].String() : "";
            if (appId.empty())
            {
                LOGERR("appId is missing or empty");
            }
            else
            {
                intent = params.HasLabel("intent") ? params["intent"].String() : "";
                if (intent.empty())
                {
                    LOGERR("intent is empty for launch request (appId=%s)", appId.c_str());
                }
                source = params.HasLabel("source") ? params["source"].String() : "";
                if (source.empty())
                {
                    LOGERR("source is empty for launch request (appId=%s)", appId.c_str());
                }
                mAdminLock.Lock();
                for (auto& notification : mAppManagerNotification)
                {
                    notification->OnAppLaunchRequest(appId, intent, source);
                }
                mAdminLock.Unlock();
            }
            break;
        }
        case APP_EVENT_UNLOADED:
        {
            appId = params.HasLabel("appId") ? params["appId"].String() : "";
            appInstanceId = params.HasLabel("appInstanceId") ? params["appInstanceId"].String() : "";
            if (appId.empty())
            {
                LOGERR("appId is missing or empty");
            }
            else if (appInstanceId.empty())
            {
                LOGERR("appInstanceId is empty for Unloaded appId=%s",
                    appId.c_str());
            }
            else
            {
                const string storedAppInstanceId = AppInfoManager::getInstance().getAppInstanceId(appId);
                if (storedAppInstanceId == appInstanceId)
                {
                    mAdminLock.Lock();
                    Core::hresult unlockStatus = packageUnLock(appId);

                    LOGINFO("Package unlock triggered for old instance appId=%s appInstanceId=%s status=%d",
                    appId.c_str(), appInstanceId.c_str(), unlockStatus);

                   for (auto& notification : mAppManagerNotification)
                   {
                       notification->OnAppUnloaded(appId, appInstanceId);
                   }
                   mAdminLock.Unlock();

                   removeAppInfoByAppId(appId);

                   if (nullptr != mLifecycleInterfaceConnector)
                   {
                      mLifecycleInterfaceConnector->handlePendingRelaunch(appInstanceId);
                   }
                   else
                   {
                      LOGERR("Cannot process pending relaunch because mLifecycleInterfaceConnector is null for appId=%s", appId.c_str());
                   }
                }
                else
                {
                     LOGWARN("Skipping stale unload cleanup for appId=%s unloadedInstanceId=%s storedInstanceId=%s",
                     appId.c_str(), appInstanceId.c_str(), storedAppInstanceId.c_str());
                }
            }
            break;
        }
        default:
        LOGERR("Unknown event: %d", static_cast<int>(event));
        break;
    }

}

/*
 * @brief Notify client on App state change.
 * @Params[in]  : const string& appId, const string& appInstanceId, const AppLifecycleState newState, const AppLifecycleState oldState, const AppErrorReason errorReason
 * @Params[out] : None
 * @return      : void
 */
void AppManagerImplementation::handleOnAppLifecycleStateChanged(const string& appId, const string& appInstanceId, const Exchange::IAppManager::AppLifecycleState newState,
                                                 const Exchange::IAppManager::AppLifecycleState oldState, const Exchange::IAppManager::AppErrorReason errorReason, bool flush)
{
    JsonObject eventDetails;

#ifdef APP_MANAGER_RESOURCE_MONITOR
    if (mStateTransitionManager)
    {
        mStateTransitionManager->OnStateChanged(appId, newState);
    }
#endif

    eventDetails["appId"] = appId;
    eventDetails["appInstanceId"] = appInstanceId;
    eventDetails["newState"] = static_cast<int>(newState);
    eventDetails["oldState"] = static_cast<int>(oldState);
    eventDetails["errorReason"] = static_cast<int>(errorReason);

    LOGINFO("Notify App Lifecycle state change for appId %s: appInstanceId %s oldState=%d, newState=%d",
        appId.c_str(), (appInstanceId.empty()?" ":appInstanceId.c_str()), static_cast<int>(oldState), static_cast<int>(newState));

    if (!flush)
    {
        eventDetails["flush"] = false;
        dispatchEvent(APP_EVENT_LIFECYCLE_STATE_CHANGED, eventDetails);
    }
    else
    {
        eventDetails["flush"] = true;
        for (auto& notification : mAppManagerNotification)
        {
            notification->OnAppLifecycleStateChanged(appId, appInstanceId, newState, oldState, errorReason);
        }
        dispatchEvent(APP_EVENT_LIFECYCLE_STATE_CHANGED, eventDetails);
    }
}

/*
 * @brief Notify client on App Unloaded
 * @Params[in]  : const string& appId, const string& appInstanceId
 * @Params[out] : None
 * @return      : void
 */
void AppManagerImplementation::handleOnAppUnloaded(const string& appId, const string& appInstanceId)
{
    JsonObject eventDetails;

    if(appId.empty())
    {
        LOGERR("appId not present or empty");
    }
    else
    {
        eventDetails["appId"] = appId;
        eventDetails["appInstanceId"] = appInstanceId;

        LOGINFO("Notify App Unloaded for appId %s: appInstanceId %s",
        appId.c_str(), appInstanceId.c_str());

        dispatchEvent(APP_EVENT_UNLOADED, eventDetails);
    }
}

/*
 * @brief Notify client on App LaunchRequest
 * @Params[in]  : const string& appId, const string& intent, const string &source
 * @Params[out] : None
 * @return      : void
 */
void AppManagerImplementation::handleOnAppLaunchRequest(const string& appId, const string& intent, const string& source)
{
    JsonObject eventDetails;

    if(appId.empty())
    {
        LOGERR("appId not present or empty");
    }
    else
    {
        eventDetails["appId"] = appId;
        eventDetails["intent"] = intent;
        eventDetails["source"] = source;

        LOGINFO("Notify onAppLaunchRequest for appId %s: intent=%s",
        appId.c_str(),intent.c_str());

        dispatchEvent(APP_EVENT_LAUNCH_REQUEST, eventDetails);
    }
}

uint32_t AppManagerImplementation::Configure(PluginHost::IShell* service)
{
    uint32_t result = Core::ERROR_GENERAL;

    if (service != nullptr)
    {
        mCurrentservice = service;
        mCurrentservice->AddRef();

        mAdminLock.Lock();
        if (nullptr == (mLifecycleInterfaceConnector = new LifecycleInterfaceConnector(mCurrentservice)))
        {
            LOGERR("Failed to create LifecycleInterfaceConnector");
        }
        else if (Core::ERROR_NONE != mLifecycleInterfaceConnector->createLifecycleManagerRemoteObject())
        {
            LOGERR("Failed to create LifecycleInterfaceConnector");
        }
        else
        {
            LOGINFO("created LifecycleManagerRemoteObject");
        }
        mAdminLock.Unlock();

        if (Core::ERROR_NONE != createPersistentStoreRemoteStoreObject())
        {
            LOGERR("Failed to create createPersistentStoreRemoteStoreObject");
        }
        else
        {
            LOGINFO("created createPersistentStoreRemoteStoreObject");
        }

        if (Core::ERROR_NONE != createPackageManagerObject())
        {
            LOGERR("Failed to create createPackageManagerObject");
        }
        else
        {
            LOGINFO("created createPackageManagerObject");
        }

        if (Core::ERROR_NONE != createStorageManagerRemoteObject())
        {
            LOGERR("Failed to create createStorageManagerRemoteObject");
        }
        else
        {
            LOGINFO("created createStorageManagerRemoteObject");
        }

    #ifdef APP_MANAGER_RESOURCE_MONITOR
        if (Core::ERROR_NONE != createResourceMonitorRemoteObject())
        {
            LOGWARN("ResourceMonitor is unavailable; reconciliation requests will fail");
        }

        uint32_t pausedToSuspendedTimeout = 60;
        uint32_t suspendedToHibernatedTimeout = 15;
        JsonObject configuration;
        if (configuration.FromString(service->ConfigLine()))
        {
            if (configuration.HasLabel("pausedToSuspendedTimeout"))
            {
                pausedToSuspendedTimeout = static_cast<uint32_t>(configuration["pausedToSuspendedTimeout"].Number());
            }
            if (configuration.HasLabel("suspendedToHibernatedTimeout"))
            {
                suspendedToHibernatedTimeout = static_cast<uint32_t>(configuration["suspendedToHibernatedTimeout"].Number());
            }
        }

        loadHibernationSettings(mHibernationStoragePath, mHibernationEnabled);

        mStateTransitionManager.reset(new AppStateTransitionManager(*this));
        mStateTransitionManager->Configure(pausedToSuspendedTimeout, suspendedToHibernatedTimeout);
        mStateTransitionManager->Start();
    #endif
        RDKAM_TELEMETRY_INIT(service);
        sRunning.store(true);
        /* Create the worker thread */
        try
        {
            mAppManagerWorkerThread = std::thread(&AppManagerImplementation::AppManagerWorkerThread, this);
            LOGINFO("App Manager Worker thread created");
            result = Core::ERROR_NONE;
        }
        catch (const std::system_error& e)
        {
            LOGERR("Failed to create App Manager worker thread: %s", e.what());
        }
    }
    else
    {
        LOGERR("service is null \n");
    }

    return result;
}

Core::hresult AppManagerImplementation::createPersistentStoreRemoteStoreObject()
{
    Core::hresult status = Core::ERROR_GENERAL;

    if (nullptr == mCurrentservice)
    {
        LOGERR("mCurrentservice is null \n");
    }
    else if (nullptr == (mPersistentStoreRemoteStoreObject = mCurrentservice->QueryInterfaceByCallsign<WPEFramework::Exchange::IStore2>("org.rdk.PersistentStore")))
    {
        LOGERR("mPersistentStoreRemoteStoreObject is null \n");
    }
    else
    {
        LOGINFO("created PersistentStore Object\n");
        status = Core::ERROR_NONE;
    }
    return status;
}

void AppManagerImplementation::releasePersistentStoreRemoteStoreObject()
{
    ASSERT(nullptr != mPersistentStoreRemoteStoreObject);
    if(mPersistentStoreRemoteStoreObject)
    {
        mPersistentStoreRemoteStoreObject->Release();
        mPersistentStoreRemoteStoreObject = nullptr;
    }
}

Core::hresult AppManagerImplementation::createPackageManagerObject()
{
    Core::hresult status = Core::ERROR_GENERAL;

    if (nullptr == mCurrentservice)
    {
        LOGERR("mCurrentservice is null \n");
    }
    else if (nullptr == (mPackageManagerHandlerObject = mCurrentservice->QueryInterfaceByCallsign<WPEFramework::Exchange::IPackageHandler>("org.rdk.AppPackageManager")))
    {
        LOGERR("mPackageManagerHandlerObject is null \n");
    }
    else if (nullptr == (mPackageManagerInstallerObject = mCurrentservice->QueryInterfaceByCallsign<WPEFramework::Exchange::IPackageInstaller>("org.rdk.AppPackageManager")))
    {
        LOGERR("mPackageManagerInstallerObject is null \n");
    }
    else
    {
        LOGINFO("created PackageManager Object\n");
        mPackageManagerInstallerObject->AddRef();
        mPackageManagerInstallerObject->Register(&mPackageManagerNotification);
        status = Core::ERROR_NONE;
    }
    return status;
}

void AppManagerImplementation::releasePackageManagerObject()
{
    ASSERT(nullptr != mPackageManagerHandlerObject);
    if(mPackageManagerHandlerObject)
    {
        mPackageManagerHandlerObject->Release();
        mPackageManagerHandlerObject = nullptr;
    }
    ASSERT(nullptr != mPackageManagerInstallerObject);
    if(mPackageManagerInstallerObject)
    {
        mPackageManagerInstallerObject->Unregister(&mPackageManagerNotification);
        mPackageManagerInstallerObject->Release();
        mPackageManagerInstallerObject = nullptr;
    }
}

Core::hresult AppManagerImplementation::createStorageManagerRemoteObject()
{
    Core::hresult status = Core::ERROR_GENERAL;

    if (nullptr == mCurrentservice)
    {
        LOGERR("mCurrentservice is null");
    }
    else
    {
        mStorageManagerRemoteObject = mCurrentservice->QueryInterfaceByCallsign<WPEFramework::Exchange::IAppStorageManager>("org.rdk.AppStorageManager");

        if (nullptr != mStorageManagerRemoteObject)
        {
            status = Core::ERROR_NONE;
        }
        else
        {
            LOGERR("Failed to create Storage Manager Object");
        }
    }
    return status;
}

void AppManagerImplementation::releaseStorageManagerRemoteObject()
{
    ASSERT(nullptr != mStorageManagerRemoteObject);
    if(mStorageManagerRemoteObject)
    {
        mStorageManagerRemoteObject->Release();
        mStorageManagerRemoteObject = nullptr;
    }
}

#ifdef APP_MANAGER_RESOURCE_MONITOR
void AppManagerImplementation::ResourceMonitorNotification::OnReconciliationComplete(const string& appId, const bool targetRamAchieved)
{
    mParent.OnReconciliationComplete(appId, targetRamAchieved);
}

Core::hresult AppManagerImplementation::createResourceMonitorRemoteObject()
{
    std::lock_guard<std::mutex> resourceMonitorLock(mResourceMonitorLock);
    return createResourceMonitorRemoteObjectLocked();
}

Core::hresult AppManagerImplementation::createResourceMonitorRemoteObjectLocked()
{
    if (nullptr != mResourceMonitorRemoteObject)
    {
        return Core::ERROR_NONE;
    }

    if (nullptr == mCurrentservice)
    {
        return Core::ERROR_GENERAL;
    }

    mResourceMonitorRemoteObject = mCurrentservice->QueryInterfaceByCallsign<Exchange::IResourceMonitor>("org.rdk.ResourceMonitor");
    if (nullptr == mResourceMonitorRemoteObject)
    {
        return Core::ERROR_UNAVAILABLE;
    }

    const Core::hresult status = mResourceMonitorRemoteObject->Register(&mResourceMonitorNotification);
    if (Core::ERROR_NONE != status)
    {
        mResourceMonitorRemoteObject->Release();
        mResourceMonitorRemoteObject = nullptr;
    }
    return status;
}

void AppManagerImplementation::releaseResourceMonitorRemoteObject()
{
    std::lock_guard<std::mutex> resourceMonitorLock(mResourceMonitorLock);
    if (nullptr != mResourceMonitorRemoteObject)
    {
        mResourceMonitorRemoteObject->Unregister(&mResourceMonitorNotification);
        mResourceMonitorRemoteObject->Release();
        mResourceMonitorRemoteObject = nullptr;
    }
}

Core::hresult AppManagerImplementation::Reconcile(const string& appId, uint32_t ramTargetMB, bool allowTerminate)
{
    Exchange::IResourceMonitor* resourceMonitor = nullptr;
    {
        std::lock_guard<std::mutex> resourceMonitorLock(mResourceMonitorLock);
        if (nullptr == mResourceMonitorRemoteObject &&
            Core::ERROR_NONE != createResourceMonitorRemoteObjectLocked())
        {
            return Core::ERROR_UNAVAILABLE;
        }
        mResourceMonitorRemoteObject->AddRef();
        resourceMonitor = mResourceMonitorRemoteObject;
    }

    const Core::hresult status = resourceMonitor->Reconcile(appId, ramTargetMB, allowTerminate);
    resourceMonitor->Release();
    return status;
}

void AppManagerImplementation::OnReconciliationComplete(const string& appId, bool targetRamAchieved)
{
    if (CompletePendingPreload(appId, targetRamAchieved))
    {
        return;
    }
}

bool AppManagerImplementation::CompletePendingPreload(const string& appId, bool targetRamAchieved)
{
    std::shared_ptr<AppLaunchRequestParam> preloadRequest;
    {
        std::lock_guard<std::mutex> preloadLock(mPendingPreloadLock);
        const std::map<std::string, std::shared_ptr<AppLaunchRequestParam>>::iterator pendingPreload = mPendingPreloads.find(appId);
        if (mPendingPreloads.end() == pendingPreload)
        {
            return false;
        }
        preloadRequest = pendingPreload->second;
        mPendingPreloads.erase(pendingPreload);
    }

    if (!targetRamAchieved)
    {
        LOGERR("Insufficient RAM to preload appId %s", appId.c_str());
        handleOnAppLifecycleStateChanged(appId, "", Exchange::IAppManager::APP_STATE_UNKNOWN,
            Exchange::IAppManager::APP_STATE_UNLOADED, Exchange::IAppManager::APP_ERROR_UNKNOWN);
        return true;
    }

    std::shared_ptr<AppManagerRequest> request = std::make_shared<AppManagerRequest>();
    if (nullptr == request)
    {
        LOGERR("Failed to allocate preload request for appId %s", appId.c_str());
        handleOnAppLifecycleStateChanged(appId, "", Exchange::IAppManager::APP_STATE_UNKNOWN,
            Exchange::IAppManager::APP_STATE_UNLOADED, Exchange::IAppManager::APP_ERROR_UNKNOWN);
        return true;
    }

    request->mRequestAction = APP_ACTION_PRELOAD;
    request->mRequestParam = preloadRequest;
    std::lock_guard<std::mutex> requestLock(mAppManagerLock);
    mAppRequestList.push_back(std::move(request));
    mAppRequestListCV.notify_one();
    return true;
}

uint32_t AppManagerImplementation::GetAppRamTargetMB(const string& appId) const
{
    const PackageInfo packageInfo = AppInfoManager::getInstance().getPackageInfo(appId);
    const uint32_t bytesPerMB = 1024 * 1024;
    
    /* Decode systemMemoryLimit from opaque configMetadata JSON string */
    int64_t systemMemoryLimit = 0;
    if (!packageInfo.configMetadata.empty())
    {
        try
        {
            Json::Value root;
            Json::Reader reader;
            if (reader.parse(packageInfo.configMetadata, root))
            {
                if (root.isMember("systemMemoryLimit") && root["systemMemoryLimit"].isInt64())
                {
                    systemMemoryLimit = root["systemMemoryLimit"].asInt64();
                }
            }
        }
        catch (...)
        {
            LOGERR("Failed to parse configMetadata for appId=%s", appId.c_str());
        }
    }
    
    if (systemMemoryLimit <= 0)
    {
        return 0;
    }
    return static_cast<uint32_t>((static_cast<uint64_t>(systemMemoryLimit) + bytesPerMB - 1) / bytesPerMB);
}

#endif // APP_MANAGER_RESOURCE_MONITOR

bool AppManagerImplementation::SupportsHibernation(const string& appId)
{
    const PackageInfo packageInfo = AppInfoManager::getInstance().getPackageInfo(appId);
    if (!packageInfo.configMetadata.empty())
    {
        Json::Value runtimeConfig;
        Json::Reader reader;
        if (reader.parse(packageInfo.configMetadata, runtimeConfig) &&
            runtimeConfig.isObject() && runtimeConfig.isMember("capabilities"))
        {
            const Json::Value& capabilities = runtimeConfig["capabilities"];
            const auto hasHibernateModeToken = [](const std::string& serializedCapabilities) {
                std::string entry;
                bool escaped = false;
                const auto matches = [](std::string value) {
                    const size_t parameterStart = value.find('=');
                    if (parameterStart != std::string::npos)
                        value.erase(parameterStart);

                    const auto notSpace = [](unsigned char ch) { return !std::isspace(ch); };
                    value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
                    value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
                    std::transform(value.begin(), value.end(), value.begin(),
                        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    return value == "hibernate-mode";
                };

                for (const char ch : serializedCapabilities)
                {
                    if (escaped)
                    {
                        entry.push_back(ch);
                        escaped = false;
                    }
                    else if (ch == '\\')
                    {
                        escaped = true;
                    }
                    else if (ch == ',')
                    {
                        if (matches(entry))
                            return true;
                        entry.clear();
                    }
                    else
                    {
                        entry.push_back(ch);
                    }
                }
                if (escaped)
                    entry.push_back('\\');
                return matches(entry);
            };

            // configMetadata is the package's RuntimeConfig. Its capabilities
            // field is the canonical comma-separated widget capability list.
            if (capabilities.isString())
                return hasHibernateModeToken(capabilities.asString());
            if (capabilities.isArray())
            {
                for (Json::ArrayIndex index = 0; index < capabilities.size(); ++index)
                {
                    const Json::Value& capability = capabilities[index];
                    if (capability.isString() && hasHibernateModeToken(capability.asString()))
                        return true;
                }
                return false;
            }
            // A present but malformed capability field is not affirmative
            // evidence that this widget supports hibernation.
            return false;
        }
    }

    // Keep compatibility with installations that still publish capability
    // state through PersistentStore instead of package RuntimeConfig metadata.
    string value;
    if (GetAppProperty(appId, "APPLICATION_CAN_RUN_IN_HIBERNATE_MODE", value) != Core::ERROR_NONE)
    {
        if (GetAppProperty(appId, "supportsHibernation", value) != Core::ERROR_NONE)
        {
            return false;
        }
    }
    return ("1" == value) || ("true" == value) || ("TRUE" == value);
}

#ifdef APP_MANAGER_RESOURCE_MONITOR
bool AppManagerImplementation::IsHibernationEnabled() const
{
    return mHibernationEnabled;
}

bool AppManagerImplementation::HasHibernationFlashSpace(const string& appId) const
{
    const PackageInfo packageInfo = AppInfoManager::getInstance().getPackageInfo(appId);
    
    /* Decode dataImageSize from opaque configMetadata JSON string */
    uint64_t dataImageSize = 0;
    if (!packageInfo.configMetadata.empty())
    {
        try
        {
            Json::Value root;
            Json::Reader reader;
            if (reader.parse(packageInfo.configMetadata, root))
            {
                if (root.isMember("dataImageSize") && root["dataImageSize"].isUInt64())
                {
                    dataImageSize = root["dataImageSize"].asUInt64();
                }
            }
        }
        catch (...)
        {
            LOGERR("Failed to parse configMetadata for appId=%s", appId.c_str());
        }
    }
    
    const uint64_t requiredBytes = dataImageSize;
    if (requiredBytes == 0)
    {
        return false;
    }

    struct statvfs filesystemInfo;
    if (mHibernationStoragePath.empty() || statvfs(mHibernationStoragePath.c_str(), &filesystemInfo) != 0)
    {
        return false;
    }
    const uint64_t availableBytes = static_cast<uint64_t>(filesystemInfo.f_bavail) * filesystemInfo.f_frsize;
    return availableBytes >= requiredBytes;
}

Core::hresult AppManagerImplementation::SetInactiveTargetState(const string& appId, Exchange::ILifecycleManager::LifecycleState state)
{
    if (nullptr == mLifecycleInterfaceConnector)
    {
        return Core::ERROR_UNAVAILABLE;
    }
    return mLifecycleInterfaceConnector->setTargetAppState(appId, state);
}
#endif

bool AppManagerImplementation::createOrUpdatePackageInfoByAppId(const string& appId, PackageInfo &packageData)
{
    bool result = false;
    if( packageData.version.empty() || packageData.unpackedPath.empty())
    {
        LOGWARN("AppId[%s] unpacked path is empty! or version is empty ", appId.c_str());
    }
    else
    {
        AppManagerTypes::ApplicationType packageType = AppManagerTypes::APPLICATION_TYPE_UNKNOWN;
        if (!packageData.configMetadata.empty())
        {
            Json::Value config;
            Json::Reader reader;
            if (reader.parse(packageData.configMetadata, config) && config.isObject())
            {
                if (config["appType"].isString())
                {
                    const std::string appType = config["appType"].asString();
                    if ("SYSTEM" == appType)
                    {
                        packageType = AppManagerTypes::APPLICATION_TYPE_SYSTEM;
                    }
                    else if ("INTERACTIVE" == appType)
                    {
                        packageType = AppManagerTypes::APPLICATION_TYPE_INTERACTIVE;
                    }
                }
            }
            else
            {
                LOGWARN("Unable to parse package config metadata for appId=%s", appId.c_str());
            }
        }

        /* Atomically insert-or-update the PackageInfo for this appId */
        AppInfoManager::getInstance().upsert(appId, [&](AppInfo& a) {
            AppManagerTypes::PackageInfo pi = a.getPackageInfo();
            pi.version        = packageData.version;
            pi.lockId         = packageData.lockId;
            pi.unpackedPath   = packageData.unpackedPath;
            pi.configMetadata = packageData.configMetadata;
            pi.appMetadata    = packageData.appMetadata;
            if (AppManagerTypes::APPLICATION_TYPE_UNKNOWN != packageType)
            {
                pi.type = packageType;
            }
            a.setPackageInfo(pi);
        });
        LOGINFO("Package entry upserted for appId: %s version: %s lockId: %d unpackedPath: %s appMetadata: %s",
                appId.c_str(), packageData.version.c_str(), packageData.lockId,
                packageData.unpackedPath.c_str(), packageData.appMetadata.c_str());
        result = true;
    }

    return result;
}

bool AppManagerImplementation::removeAppInfoByAppId(const string &appId)
{
    bool result = false;

#ifdef APP_MANAGER_RESOURCE_MONITOR
    if (mStateTransitionManager)
    {
        mStateTransitionManager->Remove(appId);
    }
    {
        std::lock_guard<std::mutex> preloadLock(mPendingPreloadLock);
        mPendingPreloads.erase(appId);
    }
#endif

    AppInfo snap;
    if (AppInfoManager::getInstance().get(appId, snap))
    {
        const auto& pi = snap.getPackageInfo();
        LOGINFO("Removing package entry for appId: %s version: %s lockId: %d unpackedPath: %s appMetadata: %s",
                appId.c_str(), pi.version.c_str(), pi.lockId, pi.unpackedPath.c_str(), pi.appMetadata.c_str());
        AppInfoManager::getInstance().remove(appId);
        result = true;
    }
    else
    {
        LOGWARN("AppId[%s] PackageInfo not found", appId.c_str());
    }
    return result;
}
Core::hresult AppManagerImplementation::packageLock(const string& appId, PackageInfo &packageData, Exchange::IPackageHandler::LockReason lockReason, bool* lockAcquired)
{
    if (nullptr != lockAcquired)
    {
        *lockAcquired = false;
    }
    Core::hresult status = Core::ERROR_GENERAL;
    bool result = false;
    bool installed = false;
    bool loaded = false;
    std::vector<WPEFramework::Exchange::IPackageInstaller::Package> packageList;
    AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();

    mAdminLock.Lock();

    if (nullptr != mLifecycleInterfaceConnector)
    {
        status = mLifecycleInterfaceConnector->isAppLoaded(appId, loaded);
    }

    if ((Core::ERROR_NONE == status) && (false == loaded))
    {
        if (packageData.version.empty())
        {
            /* Fetch list of App packages */
            status = fetchAppPackageList(packageList);

            if (status == Core::ERROR_NONE)
            {
                /* Check if appId is installed */
                checkInstallDetails(appId, installed, packageData.version, packageList);
            }
            else
            {
                LOGERR("Failed to Get the list of Packages");
                appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_PACKAGE_LIST_FETCH);
                status = Core::ERROR_GENERAL;
            }
        }
        else
        {
            installed = true;
            LOGINFO("Using prefetched package version '%s' for appId: %s", packageData.version.c_str(), appId.c_str());
        }

        if ((status == Core::ERROR_NONE) && installed)
        {
                LOGINFO("packageData call lock  %s", packageData.version.c_str());
                /* Ensure package version is valid before proceeding with the Lock */
                if ((nullptr != mPackageManagerHandlerObject) && !packageData.version.empty())
                {
                    Exchange::IPackageHandler::ILockIterator *appMetadata = nullptr;
                    status = mPackageManagerHandlerObject->Lock(appId, packageData.version, lockReason, packageData.lockId, packageData.unpackedPath, packageData.configMetadata, appMetadata);
                    if (Core::ERROR_NONE == status)
                    {
                        if (nullptr != lockAcquired)
                        {
                            *lockAcquired = true;
                        }
                        LOGINFO("Fetching package entry updated for appId: %s version: %s lockId: %d unpackedPath: %s appMetadata: %s",
                                 appId.c_str(), packageData.version.c_str(), packageData.lockId, packageData.unpackedPath.c_str(), packageData.appMetadata.c_str());
                        result = createOrUpdatePackageInfoByAppId(appId, packageData);

                        /* If package info update failed, set error status */
                        if (!result)
                        {
                            LOGERR("Failed to createOrUpdate the PackageInfo");
                            appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_PACKAGE_INVALID);
                            status = Core::ERROR_GENERAL;
                        }
                    }
                    else
                    {
                        LOGERR("Failed to PackageManager Lock %s", appId.c_str());
                        appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_PACKAGE_LOCK);
                        packageData.version.clear();  /* Clear version on failure */
                    }
                }
                else
                {
                    LOGERR("PackageManager handler is %s", (nullptr != mPackageManagerHandlerObject) ? "valid, but package version is empty" : "null");
                    CurrentActionError errorCode = (packageData.version.empty()?AppManagerImplementation::ERROR_PACKAGE_INVALID:AppManagerImplementation::ERROR_INTERNAL);
                    appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, errorCode);
                    status = Core::ERROR_GENERAL;
                }
        }
        else if (status == Core::ERROR_NONE)
        {
            LOGERR("isInstalled Failed for appId: %s", appId.c_str());
            appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_PACKAGE_NOT_INSTALLED);
            status = Core::ERROR_GENERAL;
        }
    }
    else if (Core::ERROR_NONE == status)
    {
        const PackageInfo cachedPackageData = AppInfoManager::getInstance().getPackageInfo(appId);

        if (cachedPackageData.version.empty())
        {
            LOGERR("Skipping packageLock for loaded appId %s failed: cached packageData is empty", appId.c_str());
            status = Core::ERROR_GENERAL;
        }
        else if ((true == packageData.version.empty()) || (0 == cachedPackageData.version.compare(packageData.version)))
        {
            packageData = cachedPackageData;
            LOGINFO("Skipping packageLock for appId %s because app is already loaded", appId.c_str());
            status = Core::ERROR_NONE;
        }
        else if (Exchange::IAppManager::AppLifecycleState::APP_STATE_SUSPENDED != AppInfoManager::getInstance().getAppNewState(appId))
        {
            packageData = cachedPackageData;
            status = Core::ERROR_NONE;
        }
        else
        {
            LOGINFO("Loaded appId %s requested with new package version %s while running %s; locking requested version",
                appId.c_str(), packageData.version.c_str(), cachedPackageData.version.c_str());

            if ((nullptr != mPackageManagerHandlerObject) && (false == packageData.version.empty()))
            {
                Exchange::IPackageHandler::ILockIterator* appMetadata = nullptr;
                status = mPackageManagerHandlerObject->Lock(appId, packageData.version, lockReason, packageData.lockId, packageData.unpackedPath, packageData.configMetadata, appMetadata);
                if (nullptr != appMetadata)
                {
                    appMetadata->Release();
                    appMetadata = nullptr;
                }
                if (Core::ERROR_NONE == status)
                {
                    LOGINFO("Locked requested package version for loaded appId %s; AppInfo update deferred until replacement launch", appId.c_str());
                }
                else
                {
                    LOGERR("Failed to lock requested package version %s for loaded appId %s", packageData.version.c_str(), appId.c_str());
                    appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_PACKAGE_LOCK);
                    packageData.version.clear();
                }
            }
            else
            {
                LOGERR("PackageManager handler is %s", ((nullptr != mPackageManagerHandlerObject) ? "valid, but package version is empty" : "null"));
                CurrentActionError errorCode = (packageData.version.empty() ? AppManagerImplementation::ERROR_PACKAGE_INVALID : AppManagerImplementation::ERROR_INTERNAL);
                appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, errorCode);
                status = Core::ERROR_GENERAL;
            }
        }
    }
    else
    {
        const char* failureReason = (nullptr == mLifecycleInterfaceConnector) ? "lifecycle connector missing" : "isAppLoaded failed";
        LOGERR("Failed to determine loaded state for appId %s, status: %d, reason: %s", appId.c_str(), status, failureReason);
    }

    mAdminLock.Unlock();

    return status;
}

Core::hresult AppManagerImplementation::packageUnLock(const string& appId)
{
        Core::hresult status = Core::ERROR_GENERAL;
        AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();

        const std::string pkgVersion = AppInfoManager::getInstance().getPackageInfoVersion(appId);
        if (!pkgVersion.empty() || AppInfoManager::getInstance().exists(appId))
        {
            if (nullptr != mPackageManagerHandlerObject)
            {
                status = mPackageManagerHandlerObject->Unlock(appId, pkgVersion);

                if(Core::ERROR_NONE != status)
                {
                    LOGERR("Failed to PackageManager Unlock ");
                    appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_CLOSE, AppManagerImplementation::ERROR_PACKAGE_UNLOCK);
                }
            }
            else
            {
                LOGERR("PackageManager handler is %s",((nullptr != mPackageManagerHandlerObject) ? "valid": "null"));
                appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_CLOSE, AppManagerImplementation::ERROR_INTERNAL);
            }
        }
        if (!AppInfoManager::getInstance().exists(appId))
        {
            LOGERR("AppId not found in map to get the version");
            appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_CLOSE, AppManagerImplementation::ERROR_INVALID_PARAMS);
        }
        return status;
}

Core::hresult AppManagerImplementation::releaseDeferredReplacementLock(const string& appId, const string& requestedVersion)
{
    if (true == requestedVersion.empty())
    {
        return Core::ERROR_NONE;
    }

    if (nullptr == mPackageManagerHandlerObject)
    {
        LOGERR("Cannot release deferred replacement lock: package handler null for appId=%s version=%s", appId.c_str(), requestedVersion.c_str());
        AppManagerTelemetryReporting::getInstance().reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_PACKAGE_UNLOCK);
        return Core::ERROR_GENERAL;
    }

    const Core::hresult status = mPackageManagerHandlerObject->Unlock(appId, requestedVersion);
    if (Core::ERROR_NONE != status)
    {
        LOGERR("Failed to release deferred replacement lock for appId=%s version=%s status=%d", appId.c_str(), requestedVersion.c_str(), status);
        AppManagerTelemetryReporting::getInstance().reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_PACKAGE_UNLOCK);
    }
    return status;
}

/*
 * @brief Launch App requested by client.
 * @Params[in]  : const string& appId , const string& intent, const string& launchArgs
 * @Params[out] : None
 * @return      : Core::hresult
 */
Core::hresult AppManagerImplementation::LaunchApp(const string& appId , const string& intent , const string& launchArgs)
{
    Core::hresult status = Core::ERROR_GENERAL;
    Core::hresult result = Core::ERROR_NONE;
    AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();
    time_t launchStartTime = appManagerTelemetryReporting.getCurrentTimestampMs();
    LOGINFO("appId=%s intentSize=%zu launchArgsSize=%zu", appId.c_str(), intent.size(), launchArgs.size());
    bool installed = false;
    PackageInfo packageData;
    mAdminLock.Lock();
    if (appId.empty())
    {
        LOGERR("application Id is empty");
        status = Core::ERROR_INVALID_PARAMETER;
    }
    else if (nullptr == mLifecycleInterfaceConnector) {
        LOGERR("LifecycleInterfaceConnector is null");
        status = Core::ERROR_GENERAL;
    }
    else
    {
        std::vector<WPEFramework::Exchange::IPackageInstaller::Package> packageList;
        result = fetchAppPackageList(packageList);
        if (result == Core::ERROR_NONE)
        {
            checkInstallDetails(appId, installed, packageData.version, packageList);
        }
    }

    if (status == Core::ERROR_INVALID_PARAMETER) {
        // Validation error already reported.
    }
    else if (nullptr == mLifecycleInterfaceConnector) {
        // Lifecycle connector error already reported.
    }
    else if (result == Core::ERROR_NONE && !installed) {
        LOGERR("App %s is not installed. Cannot launch.", appId.c_str());
        status = Core::ERROR_GENERAL;
    }
    else if (result != Core::ERROR_NONE ) {
        LOGERR("fetchAppPackageList returned error for appId %s", appId.c_str());
        status = Core::ERROR_GENERAL;
    }
    else if (packageData.version.empty()) {
        LOGERR("Installed package version is empty for app %s.", appId.c_str());
        status = Core::ERROR_GENERAL;
    }
    else if (nullptr != mLifecycleInterfaceConnector) {
        std::shared_ptr<AppManagerRequest> request = std::make_shared<AppManagerRequest>();

        if (request != nullptr)
        {
            request->mRequestAction = APP_ACTION_LAUNCH;
            request->mRequestParam = std::make_shared<AppLaunchRequestParam>(AppLaunchRequestParam{appId, launchArgs, intent, packageData.version});
            if (request->mRequestParam != nullptr)
            {
#ifdef APP_MANAGER_RESOURCE_MONITOR
                mAdminLock.Unlock();
                const Core::hresult reconcileStatus = Reconcile(appId, GetAppRamTargetMB(appId), true);
                mAdminLock.Lock();
                if (Core::ERROR_NONE != reconcileStatus)
                {
                    LOGWARN("Resource reconciliation could not be started for launch of appId %s", appId.c_str());
                }
#endif
                mAppManagerLock.lock();
                mAppRequestList.push_back(std::move(request));
                if (mEnhancedLoggingEnabled) { LOGINFO("Queued launch request: appId=%s action=%d queueDepth=%zu", appId.c_str(), APP_ACTION_LAUNCH, mAppRequestList.size()); }
                mAppManagerLock.unlock();
                mAppRequestListCV.notify_one();
                status = Core::ERROR_NONE;
            }
            else
            {
                LOGERR("Failed to perform operation due to no memory");
            }
        }
        else
        {
            LOGERR("Failed to perform operation due to no memory");
        }
    }
    if(status == Core::ERROR_NONE)
    {
        time_t launchEndTime = appManagerTelemetryReporting.getCurrentTimestampMs();
        appManagerTelemetryReporting.recordLaunchTime(appId, (int)(launchEndTime - launchStartTime));
    }
    mAdminLock.Unlock();

    LOGINFO(" LaunchApp returns with status %d", status);
    return status;
}

/*
 * This function handles the process of closing an app by moving it from the ACTIVE state to the RUNNING state.
 * The state change is performed by the Lifecycle Manager.
 * If the app's state is not ACTIVE, the function does nothing.
 *
 * Input:
 * - const string& appId: The ID of the application to be closed.
 *
 * Output:
 * - Returns a Core::hresult status code:
 *     - Core::ERROR_NONE on success.
 *     - Core::ERROR_GENERAL on error.
 */
Core::hresult AppManagerImplementation::CloseApp(const string& appId)
{
    Core::hresult status = Core::ERROR_GENERAL;
    AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();
    time_t requestTime = appManagerTelemetryReporting.getCurrentTimestampMs();
    LOGINFO("CloseApp Entered with appId %s", appId.c_str());

    if (!appId.empty())
    {
        mAdminLock.Lock();
        if (nullptr != mLifecycleInterfaceConnector)
        {
            status = mLifecycleInterfaceConnector->closeApp(appId);
        }
        else
        {
            LOGERR("CloseApp failed: appId=%s lifecycleConnector=null", appId.c_str());
        }
        if(status == Core::ERROR_NONE)
        {
            updateCurrentActionTime(appId, requestTime, AppManagerImplementation::APP_ACTION_CLOSE);
            appManagerTelemetryReporting.reportTelemetryData(appId, AppManagerImplementation::APP_ACTION_CLOSE);
        }
        mAdminLock.Unlock();
    }
    else
    {
        LOGERR("appId is empty");
    }
    return status;
}

/*
 * This function Starts terminating a running app. Lifecycle Manager will move the state into
 * TERMINATE_REQUESTED
 *.This will trigger a clean shutdown
 *
 * Input:
 * - const string& appId: The ID of the application to be closed.
 *
 * Output:
 * - Returns a Core::hresult status code:
 *     - Core::ERROR_NONE on success.
 *     - Core::ERROR_GENERAL on error.
 */
Core::hresult AppManagerImplementation::TerminateApp(const string& appId )
{
    Core::hresult status = Core::ERROR_GENERAL;
    AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();
    time_t requestTime = appManagerTelemetryReporting.getCurrentTimestampMs();
    LOGINFO(" TerminateApp Entered with appId %s", appId.c_str());

    if (!appId.empty())
    {
        mAdminLock.Lock();
        if (nullptr != mLifecycleInterfaceConnector)
        {
            status = mLifecycleInterfaceConnector->terminateApp(appId);
        }
        else
        {
            LOGERR("TerminateApp failed: appId=%s lifecycleConnector=null", appId.c_str());
        }
        if(status == Core::ERROR_NONE)
        {
            updateCurrentActionTime(appId, requestTime, AppManagerImplementation::APP_ACTION_TERMINATE);
            appManagerTelemetryReporting.reportTelemetryData(appId, AppManagerImplementation::APP_ACTION_TERMINATE);
        }
        mAdminLock.Unlock();
    }
    else
    {
        LOGERR("appId is empty");
    }
    return status;
}

Core::hresult AppManagerImplementation::KillApp(const string& appId)
{
    Core::hresult status = Core::ERROR_NONE;
    AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();
    time_t requestTime = appManagerTelemetryReporting.getCurrentTimestampMs();
    LOGINFO("KillApp entered appId: '%s'", appId.c_str());

    mAdminLock.Lock();
    if (nullptr != mLifecycleInterfaceConnector)
    {
        status = mLifecycleInterfaceConnector->killApp(appId);
    }
    if(status == Core::ERROR_NONE)
    {
        updateCurrentActionTime(appId, requestTime, AppManagerImplementation::APP_ACTION_KILL);
        appManagerTelemetryReporting.reportTelemetryData(appId, AppManagerImplementation::APP_ACTION_KILL);
    }
    mAdminLock.Unlock();

    LOGINFO("KillApp exited");
    return status;
}

Core::hresult AppManagerImplementation::GetLoadedApps(Exchange::IAppManager::ILoadedAppInfoIterator*& appData)
{
    Core::hresult status = Core::ERROR_GENERAL;
    LOGINFO("GetLoadedApps Entered");
    mAdminLock.Lock();
    if (nullptr != mLifecycleInterfaceConnector)
    {
        status = mLifecycleInterfaceConnector->getLoadedApps(appData);
    }
    mAdminLock.Unlock();

    LOGINFO(" GetLoadedApps returns with status %d", status);
    return status;
}

Core::hresult AppManagerImplementation::SendIntent(const string& appId , const string& intent)
{
    Core::hresult status = Core::ERROR_NONE;

    LOGINFO("SendIntent entered with appId '%s' and intent '%s'", appId.c_str(), intent.c_str());

    mAdminLock.Lock();
    if (nullptr != mLifecycleInterfaceConnector)
    {
        status = mLifecycleInterfaceConnector->sendIntent(appId, intent);
    }
    else
    {
        LOGERR("SendIntent failed: appId=%s lifecycleConnector=null", appId.c_str());
    }
    mAdminLock.Unlock();

    LOGINFO("SendIntent exited");
    return status;
}

/***
 * @brief Preloads an Application.
 * Preloads an Application and app will be in the RUNNING state (hidden).
 *
 * @param[in] appId     : App identifier for the application
 * @param[in] intent(optional) : Specifies the intent or message to be available during preload
 * @param[in] launchArgs(optional) : Additional parameters passed to the application
 * @param[out] error : if success = false it holds the appropriate error reason
 *
 * @return              : Core::<StatusCode>
 */

Core::hresult AppManagerImplementation::PreloadApp(const string& appId , const string& intent , const string& launchArgs ,string& error)
{
    Core::hresult status = Core::ERROR_GENERAL;
    Core::hresult result = Core::ERROR_NONE;
    AppManagerTelemetryReporting& appManagerTelemetryReporting = AppManagerTelemetryReporting::getInstance();
    time_t launchStartTime = appManagerTelemetryReporting.getCurrentTimestampMs();
    LOGINFO(" PreloadApp enter with appId %s", appId.c_str());
    error.clear();
    bool installed = false;
    PackageInfo packageData;
    mAdminLock.Lock();
    if (appId.empty())
    {
        LOGERR("application Id is empty");
        error = "application Id is empty";
        status = Core::ERROR_INVALID_PARAMETER;
    }
    else if (nullptr == mLifecycleInterfaceConnector) {
        LOGERR("LifecycleInterfaceConnector is null");
        error = "LifecycleInterfaceConnector is null";
        status = Core::ERROR_GENERAL;
    }
    else
    {
        std::vector<WPEFramework::Exchange::IPackageInstaller::Package> packageList;
        result = fetchAppPackageList(packageList);
        if (result == Core::ERROR_NONE)
        {
            checkInstallDetails(appId, installed, packageData.version, packageList);
        }
    }

    if (Core::ERROR_INVALID_PARAMETER == status) {
        // Validation error already reported.
    }
    else if (nullptr == mLifecycleInterfaceConnector) {
        // Lifecycle connector error already reported.
    }
    else if (result == Core::ERROR_NONE && !installed) {
        LOGERR("App %s is not installed. Cannot preload.", appId.c_str());
        error = "App is not installed";
        status = Core::ERROR_GENERAL;
    }
    else if (Core::ERROR_NONE != result ) {
        LOGERR("fetchAppPackageList returned error for appId %s", appId.c_str());
        error = "Failed to fetch installed package list";
        status = Core::ERROR_GENERAL;
    }
    else if (packageData.version.empty()) {
        LOGERR("Installed package version is empty for app %s.", appId.c_str());
        error = "Installed package version is empty";
        status = Core::ERROR_GENERAL;
    }
    else if (nullptr != mLifecycleInterfaceConnector)
    {
#ifdef APP_MANAGER_RESOURCE_MONITOR
        status = Core::ERROR_NONE;
        const std::shared_ptr<AppLaunchRequestParam> preloadRequest = std::make_shared<AppLaunchRequestParam>(AppLaunchRequestParam{appId, launchArgs, intent, packageData.version});
        if (nullptr == preloadRequest)
        {
            error = "Failed to perform operation due to no memory";
            status = Core::ERROR_GENERAL;
        }
        else
        {
            std::lock_guard<std::mutex> preloadLock(mPendingPreloadLock);
            if (mPendingPreloads.end() != mPendingPreloads.find(appId))
            {
                error = "Preload reconciliation already pending";
                status = Core::ERROR_GENERAL;
            }
            else
            {
                mPendingPreloads[appId] = preloadRequest;
            }
        }

        if (Core::ERROR_NONE == status)
        {
            mAdminLock.Unlock();
            const Core::hresult reconcileStatus = Reconcile(appId, GetAppRamTargetMB(appId), false);
            mAdminLock.Lock();

            if (Core::ERROR_NONE != reconcileStatus)
            {
                std::lock_guard<std::mutex> preloadLock(mPendingPreloadLock);
                mPendingPreloads.erase(appId);
                LOGERR("Unable to start resource reconciliation for preload of appId %s", appId.c_str());
                error = "Unable to start resource reconciliation";
                status = Core::ERROR_GENERAL;
                handleOnAppLifecycleStateChanged(appId, "", Exchange::IAppManager::APP_STATE_UNKNOWN,
                    Exchange::IAppManager::APP_STATE_UNLOADED, Exchange::IAppManager::APP_ERROR_UNKNOWN);
            }
            else
            {
                status = Core::ERROR_NONE;
            }
        }
#else
        std::shared_ptr<AppManagerRequest> request = std::make_shared<AppManagerRequest>();

        if (nullptr != request)
        {
            LOGINFO(" PreloadApp enter with appId %s", appId.c_str());
            request->mRequestAction = APP_ACTION_PRELOAD;
            request->mRequestParam = std::make_shared<AppLaunchRequestParam>(AppLaunchRequestParam{appId, launchArgs, intent, packageData.version});
            if (request->mRequestParam != nullptr)
            {
                mAppManagerLock.lock();
                mAppRequestList.push_back(std::move(request));
                mAppManagerLock.unlock();
                mAppRequestListCV.notify_one();
                status = Core::ERROR_NONE;
            }
            else
            {
                LOGERR("Failed to perform operation due to no memory");
                error = "Failed to perform operation due to no memory";
            }
        }
#endif
    }
    if(status == Core::ERROR_NONE)
    {
        time_t launchEndTime = appManagerTelemetryReporting.getCurrentTimestampMs();
        appManagerTelemetryReporting.recordLaunchTime(appId, (int)(launchEndTime - launchStartTime));
    }
    mAdminLock.Unlock();

    LOGINFO(" PreloadApp returns with status %d", status);
    return status;
}

/***
 * @brief Gets a property for a given app.
 * Gets a property for a given app based on the appId and key.
 *
 * @param[in] appId     : App identifier for the application
 * @param[in] key       : the name of the property to get
 * @param[out] value    : value of the key queried, this can be a boolean, number, string or object type
 *
 * @return              : Core::<StatusCode>
 */
Core::hresult AppManagerImplementation::GetAppProperty(const string& appId , const string& key , string& value )
{
    LOGINFO("GetAppProperty Entered");
    Core::hresult status = Core::ERROR_GENERAL;
    uint32_t ttl = 0;
    if(appId.empty())
    {
        LOGERR("Empty appId");
    }
    else if(key.empty())
    {
        LOGERR("Empty Key");
    }
    else
    {
        mAdminLock.Lock();
        /* Checking if mPersistentStoreRemoteStoreObject is not valid then create the object, not required to destroy this object as it is handled in Destructor */
        if (nullptr == mPersistentStoreRemoteStoreObject)
        {
            LOGINFO("Create PersistentStore Remote store object");
            if (Core::ERROR_NONE != createPersistentStoreRemoteStoreObject())
            {
                LOGERR("Failed to create createPersistentStoreRemoteStoreObject");
            }
        }
        ASSERT (nullptr != mPersistentStoreRemoteStoreObject);
        if (nullptr != mPersistentStoreRemoteStoreObject)
        {
            status = mPersistentStoreRemoteStoreObject->GetValue(Exchange::IStore2::ScopeType::DEVICE, appId, key, value, ttl);
            LOGINFO("Key[%s] value[%s] status[%d]", key.c_str(), value.c_str(), status);
            if (Core::ERROR_NONE != status)
            {
                LOGERR("GetValue Failed");
            }
        }
        else
        {
            LOGERR("PersistentStore object is not valid");
        }
        mAdminLock.Unlock();
    }
    LOGINFO("GetAppProperty Exited");

    return status;
}

/***
 * @brief Sets a property for a given app.
 * Sets a property for a given app based with given namespace, key and Value to persistentStore.
 *
 * @param[in] appId     : App identifier for the application
 * @param[in] key       : the name of the property to get
 * @param[in] value     : the property value(json string format) to set, this can be a boolean, number, string or object type
 *
 * @return              : Core::<StatusCode>
 */
Core::hresult AppManagerImplementation::SetAppProperty(const string& appId, const string& key, const string& value)
{
    Core::hresult status = Core::ERROR_GENERAL;

    if (appId.empty())
    {
        LOGERR("appId is empty");
    }
    else if (key.empty())
    {
        LOGERR("key is empty");
    }
    else if (value.empty())
    {
       LOGERR("value is empty");
    }
    else
    {
        mAdminLock.Lock();

        /* Checking if mPersistentStoreRemoteStoreObject is not valid then create the object */
        if (nullptr == mPersistentStoreRemoteStoreObject)
        {
            LOGINFO("Create PersistentStore Remote store object");
            if (Core::ERROR_NONE != createPersistentStoreRemoteStoreObject())
            {
                LOGERR("Failed to create createPersistentStoreRemoteStoreObject");
            }
        }

        ASSERT (nullptr != mPersistentStoreRemoteStoreObject);
        if (nullptr != mPersistentStoreRemoteStoreObject)
        {
            status = mPersistentStoreRemoteStoreObject->SetValue(Exchange::IStore2::ScopeType::DEVICE, appId, key, value, 0);
        }
        else
        {
            LOGERR("PersistentStore object is not valid");
        }

        mAdminLock.Unlock();
    }
    return status;
}

Core::hresult AppManagerImplementation::fetchAppPackageList(std::vector<WPEFramework::Exchange::IPackageInstaller::Package>& packageList)
{
    Core::hresult status = Core::ERROR_GENERAL;
    packageList.clear();
    if (nullptr == mPackageManagerInstallerObject)
    {
        LOGINFO("Create PackageManager Remote store object");
        if (Core::ERROR_NONE != createPackageManagerObject())
        {
            LOGERR("Failed to create PackageManagerObject");
        }
    }
    ASSERT (nullptr != mPackageManagerInstallerObject);
    if (mPackageManagerInstallerObject != nullptr)
    {
        Exchange::IPackageInstaller::IPackageIterator* packages = nullptr;

        if (mPackageManagerInstallerObject->ListPackages(packages) != Core::ERROR_NONE || packages == nullptr)
        {
            LOGERR("ListPackage is returning Error or Packages is nullptr");
            goto End;
        }

        WPEFramework::Exchange::IPackageInstaller::Package package;
        while (packages->Next(package)) {
            packageList.push_back(package);
        }
        status = Core::ERROR_NONE;
        packages->Release();
    }
    else
    {
        LOGERR("mPackageManagerInstallerObject is null ");
    }
End:
    return status;
}

std::string AppManagerImplementation::getInstallAppType(ApplicationType type)
{
    switch (type)
    {
        case ApplicationType::APPLICATION_TYPE_INTERACTIVE : return "INTERACTIVE_APP";
        case ApplicationType::APPLICATION_TYPE_SYSTEM : return "SYSTEM_APP";
        default: return "";
    }
}

Core::hresult AppManagerImplementation::GetInstalledApps(std::string& apps)
{
    Core::hresult status = Core::ERROR_GENERAL;
    apps.clear();
    std::vector<WPEFramework::Exchange::IPackageInstaller::Package> packageList;
    JsonArray installedAppsArray;
    char timeData[TIME_DATA_SIZE];

    mAdminLock.Lock();

    status = fetchAppPackageList(packageList);
    if (status == Core::ERROR_NONE)
    {
        for (const auto& pkg : packageList)
        {
            /* Proceed only if the package is in the INSTALLED state */
            if ((Exchange::IPackageInstaller::InstallState::INSTALLED == pkg.state)
                && ("runtime" != pkg.packageType))
            {
                JsonObject package;
                package["appId"] = pkg.packageId;
                package["versionString"] = pkg.version;
                const ApplicationType packageType = ("system" == pkg.packageType)
                    ? APPLICATION_TYPE_SYSTEM : APPLICATION_TYPE_INTERACTIVE;
                package["type"] = getInstallAppType(packageType);
                AppInfo pkgSnap;
                if (AppInfoManager::getInstance().get(pkg.packageId, pkgSnap))
                {
                    const auto& timestamp = pkgSnap.getLastActiveStateChangeTime();

                    if (strftime(timeData, sizeof(timeData), "%D %T", gmtime(&timestamp.tv_sec)))
                    {
                        std::ostringstream lastActiveTime;
                        lastActiveTime << timeData << "." << std::setw(9) << std::setfill('0') << timestamp.tv_nsec;
                        package["lastActiveTime"] = lastActiveTime.str();
                    }
                    else
                    {
                        package["lastActiveTime"] = "";
                    }
                    package["lastActiveIndex"]=pkgSnap.getLastActiveIndex();
                }
                else
                {
                    package["lastActiveTime"] ="";
                    package["lastActiveIndex"]="";
                }
                installedAppsArray.Add(package);
            }
        }
        installedAppsArray.ToString(apps);
        LOGINFO("total installed apps=%zu", static_cast<size_t>(installedAppsArray.Length()));
    }

    mAdminLock.Unlock();

    return status;
}

/* Method to check if the app is installed and fetch its installed version */
void AppManagerImplementation::checkInstallDetails(const std::string& appId, bool& installed, std::string& version,
    const std::vector<WPEFramework::Exchange::IPackageInstaller::Package>& packageList)
{
    installed = false;
    version.clear();

    for (const auto& package : packageList)
    {
        /* Check if the package matches the appId and is in the INSTALLED state */
        if ((!package.packageId.empty()) && (package.packageId == appId) && (package.state == Exchange::IPackageInstaller::InstallState::INSTALLED))
        {
            LOGINFO("%s is installed ",appId.c_str());
            installed = true;
            version = std::string(package.version);
            break;
        }
    }
    return;
}

Core::hresult AppManagerImplementation::IsInstalled(const std::string& appId, bool& installed)
{
    Core::hresult status = Core::ERROR_GENERAL;
    installed = false;

    mAdminLock.Lock();
    if(appId.empty())
    {
        LOGERR("appId not present or empty");
    }
    else
    {
        std::vector<WPEFramework::Exchange::IPackageInstaller::Package> packageList;
        status = fetchAppPackageList(packageList);
        if (status == Core::ERROR_NONE)
        {
            std::string version;
            checkInstallDetails(appId, installed, version, packageList);
            if(installed)
            {
                LOGINFO("%s is installed ",appId.c_str());
            }
            else
            {
                LOGINFO("%s is not installed ",appId.c_str());
            }
        }
    }
    mAdminLock.Unlock();
    return status;
}

Core::hresult AppManagerImplementation::StartSystemApp(const string& appId)
{
    Core::hresult status = Core::ERROR_NONE;

    LOGINFO("StartSystemApp Entered");

    return status;
}

Core::hresult AppManagerImplementation::StopSystemApp(const string& appId)
{
    Core::hresult status = Core::ERROR_NONE;

    LOGINFO("StopSystemApp Entered");

    return status;
}

Core::hresult AppManagerImplementation::ClearAppData(const string& appId)
{
    Core::hresult status = Core::ERROR_NONE;

    LOGINFO("ClearAppData Entered");

    if (appId.empty())
    {
        LOGERR("appId is empty");
        status = Core::ERROR_GENERAL;
        return status;
    }

    mAdminLock.Lock(); //required??
    if (nullptr != mStorageManagerRemoteObject)
    {
        std::string errorReason;
        status = mStorageManagerRemoteObject->Clear(appId,errorReason);
        if (status != Core::ERROR_NONE)
        {
            LOGERR("Failed to clear app data for appId: %s errorReason : %s", appId.c_str(), errorReason.c_str());
        }
    }
    else
    {
        LOGERR("StorageManager Remote Object is null");
        status = Core::ERROR_GENERAL;
    }
    mAdminLock.Unlock();

    return status;
}

Core::hresult AppManagerImplementation::ClearAllAppData()
{
    Core::hresult status = Core::ERROR_NONE;

    LOGINFO("ClearAllAppData Entered");

    mAdminLock.Lock(); //required??
    if (nullptr != mStorageManagerRemoteObject)
    {
        std::string errorReason;
        std::string exemptedAppIds = "";
        status = mStorageManagerRemoteObject->ClearAll(exemptedAppIds,errorReason);
        if (status != Core::ERROR_NONE)
        {
            LOGERR("Failed to clear all app data errorReason : %s", errorReason.c_str());
        }
    }
    else
    {
        LOGERR("StorageManager Remote Object is null");
        status = Core::ERROR_GENERAL;
    }
    mAdminLock.Unlock();

    return status;
}

Core::hresult AppManagerImplementation::GetAppMetadata(const string& appId, const string& metaData, string& result)
{
    Core::hresult status = Core::ERROR_NONE;

    LOGINFO("GetAppMetadata Entered");

    return status;
}

Core::hresult AppManagerImplementation::GetMaxRunningApps(int32_t& maxRunningApps) const
{
    LOGINFO("GetMaxRunningApps Entered");

    maxRunningApps = -1;

    return Core::ERROR_NONE;
}

Core::hresult AppManagerImplementation::GetMaxHibernatedApps(int32_t& maxHibernatedApps) const
{
    LOGINFO("GetMaxHibernatedApps Entered");

    maxHibernatedApps = -1;

    return Core::ERROR_NONE;
}

Core::hresult AppManagerImplementation::GetMaxHibernatedFlashUsage(int32_t& maxHibernatedFlashUsage) const
{
    LOGINFO("GetMaxHibernatedFlashUsage Entered");

    maxHibernatedFlashUsage = -1;

    return Core::ERROR_NONE;
}

Core::hresult AppManagerImplementation::GetMaxInactiveRamUsage(int32_t& maxInactiveRamUsage) const
{
    LOGINFO("GetMaxInactiveRamUsage Entered");

    maxInactiveRamUsage = -1;

    return Core::ERROR_NONE;
}

void AppManagerImplementation::OnAppInstallationStatus(const string& jsonresponse)
{
    LOGINFO("Received installation status payload: bytes=%zu", jsonresponse.size());

    if (!jsonresponse.empty())
    {
        JsonArray list;
        if (list.FromString(jsonresponse))
        {
            for (size_t i = 0; i < list.Length(); ++i)
            {
                JsonObject params = list[i].Object();
                dispatchEvent(APP_EVENT_INSTALLATION_STATUS, params);
            }
        }
        else
        {
            LOGERR("Failed to parse JSON string\n");
        }
    }
    else
    {
        LOGERR("jsonresponse string is empty");
    }
}

void AppManagerImplementation::getCustomValues(Utils::RuntimeConfigPayload& runtimeConfigPayload)
{
        FILE* fp = fopen("/tmp/aipath", "r");
        bool aipathchange = false;
        std::string apppath, runtimepath, command;
        if (fp != NULL)
        {
            aipathchange = true;
            char* line = NULL;
            size_t len = 0;
            bool first = true, second = true, third = true;
            while ((getline(&line, &len, fp)) != -1)
            {
                if (first)
                {
                    apppath = line;
                    first = false;
                }
                else if (second)
                {
                    runtimepath = line;
                    second = false;
                }
                else if (third)
                {
                    command = line;
                    third = false;
                }
            }
            fclose(fp);
        }
        if (aipathchange)
        {
            if (!apppath.empty())
                apppath.pop_back();
            if (!runtimepath.empty())
                runtimepath.pop_back();
            if (!command.empty())
                command.pop_back();
            runtimeConfigPayload.SetString("appPath", apppath);
            runtimeConfigPayload.SetString("runtimePath", runtimepath);
            runtimeConfigPayload.SetString("command", command);
            runtimeConfigPayload.SetString("appType", "INTERACTIVE");
            runtimeConfigPayload.SetBoolean("resourceManagerClientEnabled", true);
        }
}

void AppManagerImplementation::updateCurrentAction(const std::string& appId, CurrentAction action)
{
    bool found = AppInfoManager::getInstance().update(appId, [&](AppInfo& a) {
        a.setCurrentAction(action);
    });
    if (found)
    {
        LOGINFO("Updated currentAction for appId %s to %d", appId.c_str(), static_cast<int>(action));
    }
    else
    {
        LOGERR("App ID %s not found while updating currentAction", appId.c_str());
    }
}
void AppManagerImplementation::updateCurrentActionTime(const std::string& appId, time_t currentActionTime, CurrentAction currentAction)
{
    bool updated = false;
    AppInfoManager::getInstance().update(appId, [&](AppInfo& a) {
        if (currentAction == a.getCurrentAction())
        {
            a.setCurrentActionTime(currentActionTime);
            updated = true;
        }
    });
    if (updated)
    {
        LOGINFO("Updated currentActionTime for appId %s", appId.c_str());
    }
    else
    {
        LOGERR("Failed to update currentActionTime for appId %s (entry missing or action mismatch)", appId.c_str());
    }
}

bool AppManagerImplementation::checkInstallUninstallBlock(const std::string& appId)
{
    bool blocked = false;
    int duplicateCount = 0;

    std::vector<WPEFramework::Exchange::IPackageInstaller::Package> packageList;
    Core::hresult status = fetchAppPackageList(packageList);

    if (status != Core::ERROR_NONE) {
        LOGERR("Failed to fetch package list for appId: %s", appId.c_str());
        return false;
    }

    for (const auto& package : packageList) {
        if ((!package.packageId.empty()) && (package.packageId == appId)) {
            duplicateCount++;
            if (package.state == Exchange::IPackageInstaller::InstallState::INSTALLATION_BLOCKED ||
                package.state == Exchange::IPackageInstaller::InstallState::UNINSTALL_BLOCKED) {
                blocked = true;
                LOGINFO("checkInstallUninstallBlock: appId=%s,package_state=%d", appId.c_str(), static_cast<int>(package.state));
                break;
            }
        }
    }
    LOGINFO("checkInstallUninstallBlock: appId=%s duplicateCount=%d blocked=%d", appId.c_str(), duplicateCount, blocked);
    return blocked;
}
} /* namespace Plugin */
} /* namespace WPEFramework */

