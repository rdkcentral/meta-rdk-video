/**
* If not stated otherwise in this file or this component's LICENSE
* file the following copyright and licenses apply:
*
* Copyright 2020 RDK Management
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
**/

#include "Module.h"
#include "LifecycleInterfaceConnector.h"
#include "AppInfoManager.h"
#include "RuntimeConfigPayload.h"
#include <algorithm>
#include <string>
#include <memory>
#include <mutex>
#include <thread>
#include <fstream>
#include <sstream>
#include <list>
#include <utility>
#include <vector>
#include <unistd.h>
#include <cstddef>
#include <json/json.h>
#include <plugins/System.h>

#include <interfaces/ILifecycleManager.h>
#include "AppManagerImplementation.h"
#include "UtilsLaunchArgs.h"
#include "UtilsString.h"
#include "AppManagerTelemetryReporting.h"

#define PAUSE_STATE_WAITTIME       1000

using namespace std;
using namespace Utils;

namespace WPEFramework
{
    namespace Plugin
    {
        LifecycleInterfaceConnector* LifecycleInterfaceConnector::_instance = nullptr;
        static uint32_t gAppsActiveCounter = 0;

        std::string LifecycleInterfaceConnector::base64Encode(const std::string& in)
        {
            static const char* T =
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string out;
            out.reserve(((in.size() + 2) / 3) * 4);
            const uint8_t* b = reinterpret_cast<const uint8_t*>(in.data());
            std::size_t n = in.size(), i = 0;
            for (; i + 2 < n; i += 3) {
                uint32_t v = (b[i] << 16) | (b[i + 1] << 8) | b[i + 2];
                out += T[(v >> 18) & 0x3F]; out += T[(v >> 12) & 0x3F];
                out += T[(v >>  6) & 0x3F]; out += T[ v        & 0x3F];
            }
            if (i + 1 == n) {
                uint32_t v = b[i] << 16;
                out += T[(v >> 18) & 0x3F]; out += T[(v >> 12) & 0x3F]; out += '='; out += '=';
            } else if (i + 2 == n) {
                uint32_t v = (b[i] << 16) | (b[i + 1] << 8);
                out += T[(v >> 18) & 0x3F]; out += T[(v >> 12) & 0x3F]; out += T[(v >> 6) & 0x3F]; out += '=';
            }
            return out;
        }

                LifecycleInterfaceConnector::LifecycleInterfaceConnector(PluginHost::IShell* service)
                : mLifecycleManagerRemoteObject(nullptr),
                    mLifecycleManagerStateRemoteObject(nullptr),
                    mNotification(*this),
                    mAppStateChangeNotification(*this),
                    mCurrentservice(nullptr),
                    mStopLifecycleThread(false),
                    mAppIdAwaitingPause("")
        {
            LOGINFO("Create LifecycleInterfaceConnector Instance");
            LifecycleInterfaceConnector::_instance = this;
            if (nullptr != service)
            {
                mCurrentservice = service;
                mCurrentservice->AddRef();
            }
            mLifecycleWorkerThread = std::thread(&LifecycleInterfaceConnector::lifecycleWorker, this);
        }

        LifecycleInterfaceConnector::~LifecycleInterfaceConnector()
        {
            mStopLifecycleThread = true;
            mLifecycleQueueCV.notify_all();
            if (mLifecycleWorkerThread.joinable())
            {
               mLifecycleWorkerThread.join();
            }

            if (nullptr != mCurrentservice)
            {
               mCurrentservice->Release();
               mCurrentservice = nullptr;
            }
            LifecycleInterfaceConnector::_instance = nullptr;

            //clear action list
            mAppCurrentActionList.clear();
            mPendingRelaunches.clear();
        }

        Core::hresult LifecycleInterfaceConnector::createLifecycleManagerRemoteObject()
        {
            Core::hresult status = Core::ERROR_GENERAL;

            if (nullptr == mCurrentservice)
            {
                LOGERR("mCurrentservice is null");
            }
            else if (nullptr == (mLifecycleManagerRemoteObject = mCurrentservice->QueryInterfaceByCallsign<WPEFramework::Exchange::ILifecycleManager>("org.rdk.LifecycleManager")))
            {
                LOGERR("Failed to create LifecycleManager Remote object: callsign=org.rdk.LifecycleManager");
            }
            else if (nullptr == (mLifecycleManagerStateRemoteObject = mCurrentservice->QueryInterfaceByCallsign<WPEFramework::Exchange::ILifecycleManagerState>("org.rdk.LifecycleManager")))
            {
                LOGERR("Failed to create LifecycleManagerState Remote object: callsign=org.rdk.LifecycleManager");
            }
            else
            {
                LOGINFO("Created LifecycleManager Remote Object \n");
                mLifecycleManagerRemoteObject->AddRef();
                mLifecycleManagerRemoteObject->Register(&mAppStateChangeNotification);

                LOGINFO("Created LifecycleManagerState Remote Object \n");
                mLifecycleManagerStateRemoteObject->AddRef();
                mLifecycleManagerStateRemoteObject->Register(&mNotification);
                LOGINFO("LifecycleManagerState notification registered");

                status = Core::ERROR_NONE;
            }
            return status;
        }

        void LifecycleInterfaceConnector::releaseLifecycleManagerRemoteObject()
        {
            ASSERT(nullptr != mLifecycleManagerRemoteObject );
            if(mLifecycleManagerRemoteObject )
            {
                mLifecycleManagerRemoteObject->Unregister(&mAppStateChangeNotification);
                mLifecycleManagerRemoteObject ->Release();
                mLifecycleManagerRemoteObject = nullptr;
            }

            ASSERT(nullptr != mLifecycleManagerStateRemoteObject );
            if(mLifecycleManagerStateRemoteObject )
            {
                mLifecycleManagerStateRemoteObject->Unregister(&mNotification);
                mLifecycleManagerStateRemoteObject ->Release();
                mLifecycleManagerStateRemoteObject = nullptr;
            }
        }

        Core::hresult LifecycleInterfaceConnector::isAppLoaded(const string& appId, bool& loaded)
        {
            Core::hresult status = Core::ERROR_GENERAL;
            mAdminLock.Lock();
            /* Checking if mLifecycleManagerRemoteObject is not valid then create the object */
            if (nullptr == mLifecycleManagerRemoteObject)
            {
                LOGINFO("Create LifecycleManager Remote store object");
                if (Core::ERROR_NONE != createLifecycleManagerRemoteObject())
                {
                    LOGERR("Failed to create LifecycleInterfaceConnector");
                }
            }
            ASSERT (nullptr != mLifecycleManagerRemoteObject);

            if (nullptr != mLifecycleManagerRemoteObject)
            {
                status = mLifecycleManagerRemoteObject->IsAppLoaded(appId, loaded);
            }
            mAdminLock.Unlock();
            return status;
        }

        bool LifecycleInterfaceConnector::appendLaunchParametersEnv(const std::string& launchArgs, std::string& runtimeConfigPayload, std::string& error) const
        {
            Utils::RuntimeConfigPayload payload;
            if (!payload.Parse(runtimeConfigPayload, error))
            {
                return false;
            }

            std::string normalizedLaunchArgs = ::Utils::LaunchArgs::normalizeLaunchArgs(launchArgs);
            if (normalizedLaunchArgs == "{}" || normalizedLaunchArgs == "{ }") {
                normalizedLaunchArgs.clear();
            }

            if (!payload.UpsertEnvironment(std::string("APPLICATION_LAUNCH_PARAMETERS=") + LifecycleInterfaceConnector::base64Encode(normalizedLaunchArgs), error)
                || !payload.Serialize(runtimeConfigPayload, error))
            {
                return false;
            }
            LOGINFO("launch: APPLICATION_LAUNCH_PARAMETERS set");
            return true;
        }

        Core::hresult LifecycleInterfaceConnector::launchRequestedPackage(const string& appId, const string& intent,
            const string& launchArgs, std::string& runtimeConfigPayload)
        {
            Core::hresult status = Core::ERROR_GENERAL;
            string appInstanceId = "";
            string errorReason = "";
            bool success = true;
            Exchange::ILifecycleManager::LifecycleState state = Exchange::ILifecycleManager::LifecycleState::ACTIVE;
            AppManagerImplementation* appManagerImplInstance = AppManagerImplementation::getInstance();
            AppManagerTelemetryReporting& appManagerTelemetryReporting = AppManagerTelemetryReporting::getInstance();

            if (nullptr == appManagerImplInstance)
            {
                LOGERR("launchRequestedPackage failed: AppManagerImplementation instance is null");
                appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_INTERNAL);
                return Core::ERROR_GENERAL;
            }

            appManagerImplInstance->updateCurrentAction(appId, AppManagerImplementation::APP_ACTION_LAUNCH);
            string source = "";
            appManagerImplInstance->handleOnAppLaunchRequest(appId, intent, source);

            if (!appendLaunchParametersEnv(launchArgs, runtimeConfigPayload, errorReason))
            {
               LOGERR("Invalid runtime configuration payload: %s", errorReason.c_str());
               status = Core::ERROR_INVALID_PARAMETER;
            }
            else
            {
               LOGINFO("spawnApp called ,state %u",state);
                if (mLifecycleManagerRemoteObject == nullptr)
                {
                    LOGERR("launchRequestedPackage failed: LifecycleManager remote object is null");
                    appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_INTERNAL);
                    return Core::ERROR_GENERAL;
                }
               status = mLifecycleManagerRemoteObject->SpawnApp(appId, intent, state, runtimeConfigPayload, launchArgs, appInstanceId, errorReason, success);
            }

            if ((Core::ERROR_NONE == status) && (true == success))
            {
                LOGINFO("Update App Info");
                const string capturedInstanceId = appInstanceId;
                const Exchange::IAppManager::AppLifecycleState targetState =
                    Exchange::IAppManager::AppLifecycleState::APP_STATE_ACTIVE;
                AppInfoManager::getInstance().upsert(appId, [&](AppInfo& a) {
                    a.setAppInstanceId(capturedInstanceId);
                    a.setAppIntent(intent);
                    if (AppManagerTypes::APPLICATION_TYPE_SYSTEM != a.getPackageInfoMutable().type)
                    {
                        a.getPackageInfoMutable().type = AppManagerTypes::APPLICATION_TYPE_INTERACTIVE;
                    }
                    a.setTargetAppState(targetState);
                });
            }
            else
            {
                LOGERR("spawnApp failed: appId=%s status=%d success=%d errorReason=%s",
                    appId.c_str(), status, success, errorReason.c_str());
                appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_SPAWN_APP);
                if (Core::ERROR_NONE == status)
                {
                    status = Core::ERROR_GENERAL;
                }
            }

            return status;
        }

        Core::hresult LifecycleInterfaceConnector::restartSuspendedWithRequestedVersion(const string& appId,
            const string& intent, const string& launchArgs, std::string& runtimeConfigPayload,
            const string& suspendedAppInstanceId, const string& requestedVersion)
        {
            (void)intent;
            (void)launchArgs;
            (void)runtimeConfigPayload;
            Core::hresult status = Core::ERROR_GENERAL;
            string errorReason = "";
            bool success = true;
            AppManagerImplementation* appManagerImplInstance = AppManagerImplementation::getInstance();
            AppManagerTelemetryReporting& appManagerTelemetryReporting = AppManagerTelemetryReporting::getInstance();

            if (nullptr == appManagerImplInstance)
            {
                LOGERR("restartSuspendedWithRequestedVersion failed: AppManagerImplementation instance is null");
                appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_INTERNAL);
                return Core::ERROR_GENERAL;
            }
            if (nullptr == mLifecycleManagerRemoteObject)
            {
               LOGERR("restartSuspendedWithRequestedVersion failed: LifecycleManager remote object is null for appId=%s", appId.c_str());
               Core::SafeSyncType<Core::CriticalSection> lock(mAdminLock);
	       mPendingRelaunches.erase(suspendedAppInstanceId);

               const Core::hresult releaseStatus = appManagerImplInstance->releaseDeferredReplacementLock(appId, requestedVersion);

               if (Core::ERROR_NONE != releaseStatus)
               {
                   LOGERR("Failed to release deferred replacement lock after LifecycleManager unavailable for appId=%s requestedVersion=%s status=%d",
                   appId.c_str(), requestedVersion.c_str(), releaseStatus);
               }

               appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_INTERNAL);

               return Core::ERROR_GENERAL;
             }


            appManagerImplInstance->updateCurrentAction(appId, AppManagerImplementation::APP_ACTION_KILL);
            status = mLifecycleManagerRemoteObject->KillApp(suspendedAppInstanceId, errorReason, success);

            if ((Core::ERROR_NONE != status) || (false == success))
            {
                LOGERR("Failed to kill old suspended app instance for replacement appId=%s status=%d success=%d errorReason=%s",
                    appId.c_str(), status, success, errorReason.c_str());
                Core::SafeSyncType<Core::CriticalSection> lock(mAdminLock);
                mPendingRelaunches.erase(suspendedAppInstanceId);
		const Core::hresult releaseStatus = appManagerImplInstance->releaseDeferredReplacementLock(
                appId, requestedVersion);

               if (Core::ERROR_NONE != releaseStatus)
               {
                  LOGERR("Failed to release deferred replacement lock after KillApp failure for appId=%s requestedVersion=%s status=%d",
                  appId.c_str(), requestedVersion.c_str(), releaseStatus);
               }
               appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_KILL_APP);
               if (Core::ERROR_NONE == status)
               {
                   status = Core::ERROR_GENERAL;
               }
            }
            else
            {
                LOGINFO("Kill succeeded for appId=%s suspendedAppInstanceId=%s, waiting for UNLOADED event to process pending relaunch",
                    appId.c_str(), suspendedAppInstanceId.c_str());
                status = Core::ERROR_NONE;
            }

            return status;
        }

        bool LifecycleInterfaceConnector::tryGetPendingRelaunch(const string& suspendedAppInstanceId,
            PendingRelaunchRequest& pendingRelaunch)
        {
            Core::SafeSyncType<Core::CriticalSection> lock(mAdminLock);
            std::map<std::string, PendingRelaunchRequest>::iterator pendingRelaunchIter = mPendingRelaunches.find(suspendedAppInstanceId);
            if (mPendingRelaunches.end() == pendingRelaunchIter)
            {
                return false;
            }

            pendingRelaunch = pendingRelaunchIter->second;
            mPendingRelaunches.erase(pendingRelaunchIter);
            return true;
        }

        void LifecycleInterfaceConnector::handlePendingRelaunch(const string& suspendedAppInstanceId)
        {
            PendingRelaunchRequest pendingRelaunch;
            if (false == tryGetPendingRelaunch(suspendedAppInstanceId, pendingRelaunch))
            {
                LOGINFO("No pending relaunch found for suspendedAppInstanceId=%s",suspendedAppInstanceId.c_str());
                return;
            }
            LOGINFO("Relaunching appId=%s after old-instance cleanup for suspendedAppInstanceId=%s",
            pendingRelaunch.appId.c_str(),suspendedAppInstanceId.c_str());
            mAdminLock.Lock();
            AppInfoManager::getInstance().upsert(pendingRelaunch.appId, [&](AppInfo& a) {
            a.setPackageInfo(pendingRelaunch.packageInfo);
            a.setRequestedLaunchVersion(pendingRelaunch.requestedVersion);});
            std::string runtimeConfigPayload = pendingRelaunch.runtimeConfigPayload;
            Core::hresult status = launchRequestedPackage(pendingRelaunch.appId, pendingRelaunch.intent,
                pendingRelaunch.launchArgs, runtimeConfigPayload);
            mAdminLock.Unlock();

            if (Core::ERROR_NONE != status)
            {
                LOGERR("Failed to relaunch appId=%s after unload confirmation status=%d", pendingRelaunch.appId.c_str(), status);
                AppManagerImplementation* appManagerImplInstance = AppManagerImplementation::getInstance();
                if (nullptr != appManagerImplInstance)
                {
                   const Core::hresult releaseStatus = appManagerImplInstance->releaseDeferredReplacementLock(
                    pendingRelaunch.appId, pendingRelaunch.requestedVersion);

                   if (Core::ERROR_NONE != releaseStatus)
                   {
                      LOGERR("Failed to release deferred replacement lock after relaunch failure for appId=%s requestedVersion=%s status=%d",
                      pendingRelaunch.appId.c_str(), pendingRelaunch.requestedVersion.c_str(), releaseStatus);
                   }
                }
                else
                {
                   LOGERR("Cannot release deferred replacement lock because AppManagerImplementation instance is null for appId=%s requestedVersion=%s",
                   pendingRelaunch.appId.c_str(), pendingRelaunch.requestedVersion.c_str());
                }
            }
        }


/*
 * @brief LaunchApp invokes this to call LifecycleManager API.
 * @Params  : const string& appId , const string& intent , const string& launchArgs
 * @return  : Core::hresult
 */
        Core::hresult LifecycleInterfaceConnector::launch(const string& appId, const string& intent, const string& launchArgs, std::string& runtimeConfigPayload)
        {
            Core::hresult status = Core::ERROR_GENERAL;
            const std::string normalizedLaunchArgs = ::Utils::LaunchArgs::normalizeLaunchArgs(launchArgs);
            AppManagerImplementation*appManagerImplInstance = AppManagerImplementation::getInstance();
            bool loaded = false;
            Exchange::ILifecycleManager::LifecycleState state = Exchange::ILifecycleManager::LifecycleState::UNLOADED;
            AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();

            if (appId.empty())
            {
                LOGERR("appId is empty");
            }
            else
            {
                mAdminLock.Lock();
                /* Checking if mLifecycleManagerRemoteObject is not valid then create the object */
                if (nullptr == mLifecycleManagerRemoteObject)
                {
                    LOGINFO("Create LifecycleManager Remote store object");
                    if (Core::ERROR_NONE != createLifecycleManagerRemoteObject())
                    {
                        LOGERR("Failed to create LifecycleInterfaceConnector");
                    }
                }
                ASSERT (nullptr != mLifecycleManagerRemoteObject);

                if (nullptr != mLifecycleManagerRemoteObject)
                {
                    status = isAppLoaded(appId, loaded);
                    if (nullptr != appManagerImplInstance)
                    {
                        AppInfo appInfoSnap;
                        bool appInMap = AppInfoManager::getInstance().get(appId, appInfoSnap);
                        const Exchange::IAppManager::AppLifecycleState currentState =
                            appInMap ? appInfoSnap.getAppNewState()
                                     : Exchange::IAppManager::AppLifecycleState::APP_STATE_UNLOADED;
                        const string runningVersion = appInfoSnap.getPackageInfo().version;
                        const string requestedVersion = appInfoSnap.getRequestedLaunchVersion();
                        const bool versionKnown = ((false == runningVersion.empty()) && (false == requestedVersion.empty()));
                        const bool versionChanged = (true == versionKnown) && (0 != runningVersion.compare(requestedVersion));
                        if ((true == loaded) &&
                            (Core::ERROR_NONE == status) &&
                            appInMap &&
                            ((Exchange::IAppManager::AppLifecycleState::APP_STATE_PAUSED == currentState) ||
                             (Exchange::IAppManager::AppLifecycleState::APP_STATE_SUSPENDED == currentState) ||
                             (Exchange::IAppManager::AppLifecycleState::APP_STATE_HIBERNATED == currentState)) && (false == versionChanged))
                        {
                            LOGINFO("Resume suspended app appId=%s appInstanceId=%s state=%d runningVersion=%s requestedVersion=%s versionChanged=%d",
                            appId.c_str(), appInfoSnap.getAppInstanceId().c_str(), static_cast<int>(appInfoSnap.getAppNewState()), runningVersion.c_str(),
                            requestedVersion.c_str(), versionChanged);
                            appManagerImplInstance->updateCurrentAction(appId, AppManagerImplementation::APP_ACTION_RESUME);
                            state = Exchange::ILifecycleManager::LifecycleState::ACTIVE;
                            LOGINFO("launchApp appInstanceId %s currentState %d", appInfoSnap.getAppInstanceId().c_str(), static_cast<int>(currentState));
                            status = mLifecycleManagerRemoteObject->SetTargetAppState(appInfoSnap.getAppInstanceId(), state, intent);

                            if (Core::ERROR_NONE == status)
                            {
                                LOGINFO("Update App Info");
                                AppInfoManager::getInstance().update(appId, [&](AppInfo& a) {
                                    a.setTargetAppState(Exchange::IAppManager::AppLifecycleState::APP_STATE_ACTIVE);
                                    a.setAppIntent(intent);
                                });
                            }
                            else
                            {
                                LOGERR("SetTargetAppState Failed");
                            }
                        }
                        else if ((true == loaded) &&
                            (Core::ERROR_NONE == status) &&
                            appInMap &&
                            (Exchange::IAppManager::AppLifecycleState::APP_STATE_SUSPENDED == appInfoSnap.getAppNewState()) &&
                            versionChanged)
                        {
                            if (true == appInfoSnap.getAppInstanceId().empty())
                            {
                                LOGERR("Suspended app replacement failed: empty appInstanceId for appId=%s", appId.c_str());
                                status = Core::ERROR_GENERAL;
                            }
                            else
                            {
                                const string suspendedAppInstanceId = appInfoSnap.getAppInstanceId();
                                Core::SafeSyncType<Core::CriticalSection> lock(mAdminLock);

                                std::map<std::string, PendingRelaunchRequest>::iterator pendingRelaunchIter = mPendingRelaunches.find(suspendedAppInstanceId);
                                if (mPendingRelaunches.end() != pendingRelaunchIter)
                                {
                                    LOGWARN("Pending relaunch already queued for appId=%s ""suspendedAppInstanceId=%s; ignoring duplicate request",
				             appId.c_str(),suspendedAppInstanceId.c_str());
                                    const Core::hresult releaseStatus = appManagerImplInstance->releaseDeferredReplacementLock(appId, requestedVersion);
                                    if (Core::ERROR_NONE != releaseStatus)
                                    {
                                        LOGERR("Failed to release duplicate replacement lock for appId=%s requestedVersion=%s status=%d",
                                        appId.c_str(), requestedVersion.c_str(), releaseStatus);

                                        status = releaseStatus;
                                    }
                                    else
                                    {
                                       status = Core::ERROR_NONE;
                                    }
                                }
                                else
                                {
                                   PendingRelaunchRequest pendingRelaunch;
                                   pendingRelaunch.appId = appId;
                                   pendingRelaunch.intent = intent;
                                   pendingRelaunch.launchArgs = launchArgs;
                                   pendingRelaunch.requestedVersion = requestedVersion;
                                   pendingRelaunch.runtimeConfigPayload = runtimeConfigPayload;
                                   pendingRelaunch.packageInfo = appInfoSnap.getPackageInfo();
                                   Core::SafeSyncType<Core::CriticalSection> lock(mAdminLock);
                                   mPendingRelaunches.emplace(suspendedAppInstanceId, pendingRelaunch);

                                   LOGINFO("Suspended app replacement for appId=%s runningVersion=%s requestedVersion=%s",
                                   appId.c_str(), runningVersion.c_str(), requestedVersion.c_str());
                                   LOGINFO("Queued pending relaunch before kill for appId=%s suspendedAppInstanceId=%s",
                                   appId.c_str(), suspendedAppInstanceId.c_str());
                                   status = restartSuspendedWithRequestedVersion(appId, intent, launchArgs, runtimeConfigPayload, suspendedAppInstanceId, requestedVersion);
				 }

                            }
                        }
                        else
                        {
                            LOGINFO("Launching app appId=%s state=%d loaded=%d appInMap=%d runningVersion=%s requestedVersion=%s versionChanged=%d",
                                appId.c_str(), static_cast<int>(appInfoSnap.getAppNewState()), loaded, appInMap, runningVersion.c_str(), requestedVersion.c_str(),
                                versionChanged);
                            status = launchRequestedPackage(appId, intent, normalizedLaunchArgs, runtimeConfigPayload);
                        }
                    }
                    else
                    {
                        appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_INTERNAL);
                    }
                }
                else
                {
                    appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_LAUNCH, AppManagerImplementation::ERROR_INTERNAL);
                }
                mAdminLock.Unlock();
            }
            return status;
        }

        /* PreloadApp invokes it */
        Core::hresult LifecycleInterfaceConnector::preLoadApp(const string& appId, const string& intent, const string& launchArgs, std::string& runtimeConfigPayload, string& error)
        {
            Core::hresult status = Core::ERROR_GENERAL;
            const std::string normalizedLaunchArgs = ::Utils::LaunchArgs::normalizeLaunchArgs(launchArgs);
            AppManagerImplementation *appManagerImplInstance = AppManagerImplementation::getInstance();
            AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();


            string appInstanceId = "";
            bool success = true;
            Exchange::ILifecycleManager::LifecycleState state = Exchange::ILifecycleManager::LifecycleState::UNLOADED;
            if (appId.empty())
            {
                LOGERR("appId is empty");
            }
            else
            {
                mAdminLock.Lock();
                /* Checking if mLifecycleManagerRemoteObject is not valid then create the object */
                if (nullptr == mLifecycleManagerRemoteObject)
                {
                    LOGINFO("Create LifecycleManager Remote store object");
                    if (Core::ERROR_NONE != createLifecycleManagerRemoteObject())
                    {
                        LOGERR("Failed to create LifecycleInterfaceConnector");
                    }
                }
                ASSERT (nullptr != mLifecycleManagerRemoteObject);
                if (nullptr != mLifecycleManagerRemoteObject)
                {
                    appManagerImplInstance->updateCurrentAction(appId, AppManagerImplementation::APP_ACTION_PRELOAD);
                    state = Exchange::ILifecycleManager::LifecycleState::PAUSED;
                    if (!appendLaunchParametersEnv(normalizedLaunchArgs, runtimeConfigPayload, error))
                    {
                        LOGERR("Invalid runtime configuration payload: %s", error.c_str());
                    }
                    else
                    {
                        status = mLifecycleManagerRemoteObject->SpawnApp(appId, intent, state, runtimeConfigPayload, normalizedLaunchArgs, appInstanceId, error, success);
                    }
                    if (Core::ERROR_NONE == status)
                    {
                        LOGINFO("Update App Info");

                        /*Insert/update loaded app info*/
                        if (nullptr != appManagerImplInstance)
                        {
                            const string capturedInstanceId = appInstanceId;
                            const Exchange::IAppManager::AppLifecycleState targetState =
                                Exchange::IAppManager::AppLifecycleState::APP_STATE_PAUSED;
                            AppInfoManager::getInstance().upsert(appId, [&](AppInfo& a) {
                                a.setAppInstanceId(capturedInstanceId);
								a.setAppIntent(intent);
                                if (AppManagerTypes::APPLICATION_TYPE_SYSTEM != a.getPackageInfoMutable().type)
                                {
                                    a.getPackageInfoMutable().type = AppManagerTypes::APPLICATION_TYPE_INTERACTIVE;
                                }
                                a.setTargetAppState(targetState);
                            });
                        }
                    }
                    else
                    {
                        LOGERR("PreLoad failed");
                        appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_PRELOAD, AppManagerImplementation::ERROR_SPAWN_APP);
                    }
                }
                else
                {
                    appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_PRELOAD, AppManagerImplementation::ERROR_INTERNAL);
                }
                mAdminLock.Unlock();
            }
            return status;
        }

        /* Close App invokes it */
        Core::hresult LifecycleInterfaceConnector::closeApp(const string& appId)
        {
            uint32_t status = Core::ERROR_GENERAL;
            std::string appInstanceId = "";
            std::string appIntent = "";
            AppManagerImplementation* appManagerImplInstance = AppManagerImplementation::getInstance();
            AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();
            bool isAppLoaded = false;

            LOGINFO("AppId retrieved: %s", appId.c_str());
            mAdminLock.Lock();

            if(nullptr != appManagerImplInstance)
            {
                AppInfo closeSnap;
                if (AppInfoManager::getInstance().get(appId, closeSnap))
                {
                    appInstanceId = closeSnap.getAppInstanceId();
                    appIntent     = closeSnap.getAppIntent();
                    isAppLoaded   = true;

                    if(nullptr != mLifecycleManagerRemoteObject)
                    {
                        appManagerImplInstance->updateCurrentAction(appId, AppManagerImplementation::APP_ACTION_CLOSE);

			    mAppCurrentActionList[appId] = Exchange::IAppManager::AppLifecycleState::APP_STATE_TERMINATING;

                            status = mLifecycleManagerRemoteObject->SetTargetAppState(appInstanceId, Exchange::ILifecycleManager::LifecycleState::PAUSED, appIntent);

                            if(Core::ERROR_NONE == status)
                            {
                                LOGINFO("Requested PAUSED state for appId: %s. Waiting for PAUSED confirmation...", appId.c_str());

                                {
                                    std::lock_guard<std::mutex> stateLock(mStateMutex);
                                    mAppIdAwaitingPause = appId;
                                }
                                mAdminLock.Unlock();
                                {
                                    std::unique_lock<std::mutex> lk(mStateMutex);
                                    mStateChangedCV.wait_for(lk, std::chrono::milliseconds(PAUSE_STATE_WAITTIME), [this, &appId]() {
                                        return mAppIdAwaitingPause != appId;
                                    });
                                }

                                mAdminLock.Lock();
                                AppInfo postWaitSnap;
                                bool postWaitFound = AppInfoManager::getInstance().get(appId, postWaitSnap);
                                if(postWaitFound &&
                                    Exchange::IAppManager::AppLifecycleState::APP_STATE_PAUSED == postWaitSnap.getAppNewState())
                                {
                                    {
                                        std::lock_guard<std::mutex> stateLock(mStateMutex);
                                        mAppIdAwaitingPause.clear();
                                    }

                                    if (AppInfoManager::getInstance().exists(appId))
                                    {	
					    // Check for install/uninstall block.
					bool installUninstallBlocked = appManagerImplInstance->checkInstallUninstallBlock(appId);
					if (installUninstallBlocked)
					{
						LOGINFO("Blocked state found for appId: %s. Initiating TERMINATE.", appId.c_str());
						mAdminLock.Unlock();
					        Core::hresult terminateStatus = appManagerImplInstance->TerminateApp(appId);
						LOGINFO("TerminateApp returned status: %d", terminateStatus);
						mAdminLock.Lock();
					}
                                    }
                                    else
                                    {
                                        LOGERR("AppId: %s not found after PAUSED wait", appId.c_str());
                                        appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_CLOSE, AppManagerImplementation::ERROR_INTERNAL);
                                        status = Core::ERROR_GENERAL;
                                    }
                                }
                                else
                                {
                                    LOGERR("Timed out waiting for appId: %s to reach PAUSED state", appId.c_str());
                                    appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_CLOSE, AppManagerImplementation::ERROR_INTERNAL);
                                    status = Core::ERROR_GENERAL;
#ifdef APP_MANAGER_RESOURCE_MONITOR
                                    mAdminLock.Unlock();
                                    terminateApp(appId);
                                    mAdminLock.Lock();
#endif
                                }
                            }
                            else
                            {
                                LOGERR("Failed to set PAUSED state for AppId: %s", appId.c_str());
                                appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_CLOSE, AppManagerImplementation::ERROR_SET_TARGET_APP_STATE);
#ifdef APP_MANAGER_RESOURCE_MONITOR
                                mAdminLock.Unlock();
                                terminateApp(appId);
                                mAdminLock.Lock();
#endif
                            }
                        }
                        else
                        {
                            appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_CLOSE, AppManagerImplementation::ERROR_INTERNAL);
                        }
                    }
                }

                if (!isAppLoaded)
                {
                    LOGERR("AppId %s not found in database", appId.c_str());
                    appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_CLOSE, AppManagerImplementation::ERROR_INVALID_PARAMS);
                }
            else
            {
                LOGERR("AppManagerImplementation instance is null");
                appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_CLOSE, AppManagerImplementation::ERROR_INTERNAL);
            }
            mAdminLock.Unlock();
            return status;
        }

        /* Terminate App invokes it */
        Core::hresult LifecycleInterfaceConnector::terminateApp(const string& appId)
        {
            uint32_t status = Core::ERROR_GENERAL;
            std::string appInstanceId = "";
            AppManagerImplementation* appManagerImplInstance = AppManagerImplementation::getInstance();
            AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();
            bool success = false;
            std::string errorReason = "";
            bool foundAppId = false;

            /* Retrieve the appId from the parameters object */
            LOGINFO("AppId retrieved: %s", appId.c_str());

            mAdminLock.Lock();
            if (nullptr != appManagerImplInstance)
            {
                AppInfo termSnap;
                if (AppInfoManager::getInstance().get(appId, termSnap))
                {
                    foundAppId    = true;
                    appInstanceId = termSnap.getAppInstanceId();
                    if (nullptr != mLifecycleManagerRemoteObject)
                    {
                        appManagerImplInstance->updateCurrentAction(appId, AppManagerImplementation::APP_ACTION_TERMINATE);
                        mAppCurrentActionList[appId] = Exchange::IAppManager::AppLifecycleState::APP_STATE_TERMINATING;
                        status = mLifecycleManagerRemoteObject->UnloadApp(appInstanceId, errorReason, success);
                        if (Core::ERROR_NONE != status)
                        {
                            LOGERR("UnloadApp failed with error reason: %s", errorReason.c_str());
                            appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_TERMINATE, AppManagerImplementation::ERROR_UNLOAD_APP);
                        }
                    }
                }
                if (!foundAppId)
                {
                    LOGERR("AppId %s not found in database", appId.c_str());
                    appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_TERMINATE, AppManagerImplementation::ERROR_INVALID_PARAMS);
                }
            }
            else
            {
                LOGERR("appManagerImplInstance is null");
                appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_TERMINATE, AppManagerImplementation::ERROR_INTERNAL);
            }
            mAdminLock.Unlock();
            return status;
        }

        /* Kill App invokes it */
        Core::hresult LifecycleInterfaceConnector::killApp(const string& appId)
        {
            LOGINFO("killApp entered");
            Core::hresult result = Core::ERROR_GENERAL;
            AppManagerImplementation* appManagerImplInstance = AppManagerImplementation::getInstance();
            AppManagerTelemetryReporting& appManagerTelemetryReporting =AppManagerTelemetryReporting::getInstance();

            if (appId.empty())
            {
                LOGERR("appId is empty");
                return result;
            }

            if (nullptr == mLifecycleManagerRemoteObject)
            {
                LOGINFO("Create LifecycleManager Remote store object");
                if (Core::ERROR_NONE != createLifecycleManagerRemoteObject())
                {
                    LOGERR("Failed to create LifecycleInterfaceConnector");
                }
            }
            ASSERT (nullptr != mLifecycleManagerRemoteObject);
            if (nullptr != mLifecycleManagerRemoteObject)
            {
                mAdminLock.Lock();
                string appInstanceId = GetAppInstanceId(appId);
                if (appInstanceId.empty())
                {
                    LOGERR("appInstanceId not found for appId '%s'", appId.c_str());
                    appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_KILL, AppManagerImplementation::ERROR_INVALID_PARAMS);
                }
                else
                {
                    string errorReason{};
                    bool success{};

                    appManagerImplInstance->updateCurrentAction(appId, AppManagerImplementation::APP_ACTION_KILL);
		    mAppCurrentActionList[appId] = Exchange::IAppManager::AppLifecycleState::APP_STATE_TERMINATING;
                    result = mLifecycleManagerRemoteObject->KillApp(appInstanceId, errorReason, success);

                    if (!(Core::ERROR_NONE == result && success))
                    {
                        LOGERR("killApp failed, result: %d, success: %d, errorReason: %s", result, success, errorReason.c_str());
                        appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_KILL, AppManagerImplementation::ERROR_KILL_APP);
                        if (Core::ERROR_NONE == result)
                        {
                            result = Core::ERROR_GENERAL;
                        }
                    }
                }
                mAdminLock.Unlock();
            }
            else
            {
                appManagerTelemetryReporting.reportTelemetryErrorData(appId, AppManagerImplementation::APP_ACTION_KILL, AppManagerImplementation::ERROR_INTERNAL);
            }

            return result;
        }

    #ifdef APP_MANAGER_RESOURCE_MONITOR
        Core::hresult LifecycleInterfaceConnector::setTargetAppState(const string& appId, Exchange::ILifecycleManager::LifecycleState state)
        {
            Core::hresult status = Core::ERROR_GENERAL;
            if (appId.empty())
            {
                return status;
            }
            if (nullptr == mLifecycleManagerRemoteObject)
            {
                if (Core::ERROR_NONE != createLifecycleManagerRemoteObject())
                {
                    return status;
                }
            }

            AppInfo appInfo;
            if (!AppInfoManager::getInstance().get(appId, appInfo) || appInfo.getAppInstanceId().empty())
            {
                return status;
            }

            mAdminLock.Lock();
            status = mLifecycleManagerRemoteObject->SetTargetAppState(appInfo.getAppInstanceId(), state, appInfo.getAppIntent());
            if (Core::ERROR_NONE == status)
            {
                AppInfoManager::getInstance().setTargetAppState(appId, mapAppLifecycleState(state));
            }
            mAdminLock.Unlock();
            return status;
        }
#endif

        /* Send Intent invokes it */
        Core::hresult LifecycleInterfaceConnector::sendIntent(const string& appId, const string& intent)
        {
            LOGINFO("sendIntent Entered");
            Core::hresult result = Core::ERROR_GENERAL;

            if (appId.empty())
            {
                LOGERR("appId is empty");
                return result;
            }

            if (nullptr == mLifecycleManagerRemoteObject)
            {
                LOGINFO("Create LifecycleManager Remote store object");
                if (Core::ERROR_NONE != createLifecycleManagerRemoteObject())
                {
                    LOGERR("Failed to create LifecycleInterfaceConnector");
                }
            }

            if (nullptr != mLifecycleManagerRemoteObject)
            {
                mAdminLock.Lock();
                string appInstanceId = GetAppInstanceId(appId);
                if (appInstanceId.empty())
                {
                    LOGERR("appInstanceId not found for appId '%s'", appId.c_str());
                }
                else
                {
                    string errorReason{};
                    bool success{};

                    result = mLifecycleManagerRemoteObject->SendIntentToActiveApp(appInstanceId, intent, errorReason, success);

                    if (!(Core::ERROR_NONE == result && success))
                    {
                        LOGERR("sentIntent failed, result: %d, success: %d, errorReason: %s", result, success, errorReason.c_str());
                    }
                }
                mAdminLock.Unlock();
            }

            return result;
        }

        /* GetLoadedApps invokes it */
        Core::hresult LifecycleInterfaceConnector::getLoadedApps(Exchange::IAppManager::ILoadedAppInfoIterator*& apps)
        {
            LOGINFO("getLoadedApps Entered");
            Core::hresult result = Core::ERROR_GENERAL;
            AppManagerImplementation *appManagerImplInstance = AppManagerImplementation::getInstance();
            std::list<WPEFramework::Exchange::IAppManager::LoadedAppInfo> loadedAppInfoList;

            mAdminLock.Lock();
            /* Checking if mLifecycleManagerRemoteObject is not valid then create the object */
            if (nullptr == mLifecycleManagerRemoteObject)
            {
                LOGINFO("Create LifecycleManager Remote store object");
                if (Core::ERROR_NONE != createLifecycleManagerRemoteObject())
                {
                    LOGERR("Failed to create LifecycleInterfaceConnector");
                }
            }

            ASSERT (nullptr != mLifecycleManagerRemoteObject);
            if (nullptr != mLifecycleManagerRemoteObject)
            {
                JsonArray loadedAppsArray;
                string loadedApps = "";
                LOGINFO("Get Loaded Apps");
                result = mLifecycleManagerRemoteObject->GetLoadedApps(false, loadedApps);
                // Parse the string into a JSON array
                JsonArray loadedAppsJsonArray;
                if ((Core::ERROR_NONE != result) || loadedApps.empty() || !loadedAppsJsonArray.FromString(loadedApps))
                {
                    LOGERR("GetLoadedApps call: %s", (Core::ERROR_NONE != result) ? "Failed" : (loadedApps.empty() ? "returned empty list" : "format not a JSON string"));
                    goto End;
                }
                else
                {
                    LOGINFO("GetLoadedApps succeeded: count=%zu", static_cast<size_t>(loadedAppsJsonArray.Length()));
                }

                auto getIntJsonField = [&](JsonObject& obj, const char* key) -> int {
                    return obj.HasLabel(key) ? static_cast<int>(obj[key].Number()) : 0;
                };

                typedef std::pair<uint32_t, WPEFramework::Exchange::IAppManager::LoadedAppInfo> RankedApp;
                std::vector<RankedApp> rankedApps;
                rankedApps.reserve(loadedAppsJsonArray.Length());

                // Iterate through each app JSON object in the array
                for (size_t i = 0; i < loadedAppsJsonArray.Length(); ++i)
                {
                    JsonObject loadedAppsObject = loadedAppsJsonArray[i].Object();
                    string appId = loadedAppsObject.HasLabel("appId")?loadedAppsObject["appId"].String():"";
                    LOGINFO("Loaded appId: %s", appId.c_str());

                    const string loadedInstanceId      = loadedAppsObject.HasLabel("appInstanceID") ? loadedAppsObject["appInstanceID"].String() : "";
                    const string loadedActiveSessionId = loadedAppsObject.HasLabel("activeSessionId") ? loadedAppsObject["activeSessionId"].String() : "";
                    const Exchange::IAppManager::AppLifecycleState targetState = mapAppLifecycleState(
                        static_cast<Exchange::ILifecycleManager::LifecycleState>(getIntJsonField(loadedAppsObject, "targetLifecycleState")));
                    const Exchange::IAppManager::AppLifecycleState newState = mapAppLifecycleState(
                        static_cast<Exchange::ILifecycleManager::LifecycleState>(getIntJsonField(loadedAppsObject, "lifecycleState")));

                    AppInfoManager::getInstance().upsert(appId, [&](AppInfo& a) {
                        a.setAppInstanceId(loadedInstanceId);
                        a.setActiveSessionId(loadedActiveSessionId);
                        a.setTargetAppState(targetState);
                        a.setAppNewState(newState);
                    });

                    Exchange::IAppManager::LoadedAppInfo loadedAppInfo = {};
		    loadedAppInfo.appId            = appId;
                    loadedAppInfo.type             = appManagerImplInstance->getInstallAppType(
                        AppInfoManager::getInstance().getPackageInfoType(appId));
		    loadedAppInfo.appInstanceId    = loadedInstanceId;
		    loadedAppInfo.activeSessionId  = loadedActiveSessionId;
                    loadedAppInfo.targetLifecycleState = targetState;
                    loadedAppInfo.lifecycleState       = newState;

                    rankedApps.emplace_back(AppInfoManager::getInstance().getLastActiveIndex(appId), std::move(loadedAppInfo));
                }

                mAdminLock.Unlock();

                /* Most recently active app first; apps that were never active (index 0) come last. */
                std::sort(rankedApps.begin(), rankedApps.end(),
                    [](const RankedApp& left, const RankedApp& right) -> bool {
                        if (left.first != right.first)
                        {
                            return left.first > right.first;
                        }
                        return left.second.appId < right.second.appId;
                    });

                for (std::vector<RankedApp>::iterator it = rankedApps.begin(); it != rankedApps.end(); ++it)
                {
                    loadedAppInfoList.push_back(std::move(it->second));
                }

                apps = Core::Service<RPC::IteratorType<Exchange::IAppManager::ILoadedAppInfoIterator>> \
		   ::Create<Exchange::IAppManager::ILoadedAppInfoIterator>(loadedAppInfoList);
        return Core::ERROR_NONE;
            }
            else
            {
                LOGERR("mLifecycleManagerRemoteObject is nullptr");
            }
End:
            mAdminLock.Unlock();
            return result;
        }

        Exchange::IAppManager::AppLifecycleState WPEFramework::Plugin::LifecycleInterfaceConnector::mapAppLifecycleState(Exchange::ILifecycleManager::LifecycleState state)
        {
            Exchange::IAppManager::AppLifecycleState result = Exchange::IAppManager::AppLifecycleState::APP_STATE_UNKNOWN;
            switch(state)
            {
                case Exchange::ILifecycleManager::LifecycleState::UNLOADED:
                    LOGINFO("UNLOADED state %u", state);
                    result = Exchange::IAppManager::AppLifecycleState::APP_STATE_UNLOADED;
                    break;
                case Exchange::ILifecycleManager::LifecycleState::LOADING:
                    LOGINFO("LOADING state %u", state);
                    result = Exchange::IAppManager::AppLifecycleState::APP_STATE_LOADING;
                    break;
                case Exchange::ILifecycleManager::LifecycleState::ACTIVE:
                    LOGINFO("ACTIVE state %u", state);
                    result = Exchange::IAppManager::AppLifecycleState::APP_STATE_ACTIVE;
                    break;
                case Exchange::ILifecycleManager::LifecycleState::PAUSED:
                    LOGINFO("PAUSED state %u", state);
                    result = Exchange::IAppManager::AppLifecycleState::APP_STATE_PAUSED;
                    break;
                case Exchange::ILifecycleManager::LifecycleState::INITIALIZING:
                    LOGINFO("INITIALIZING state %u", state);
                    result = Exchange::IAppManager::AppLifecycleState::APP_STATE_INITIALIZING;
                    break;
                case Exchange::ILifecycleManager::LifecycleState::SUSPENDED:
                    LOGINFO("SUSPENDED state %u", state);
                    result = Exchange::IAppManager::AppLifecycleState::APP_STATE_SUSPENDED;
                    break;
                case Exchange::ILifecycleManager::LifecycleState::TERMINATING:
                    LOGINFO("TERMINATING state %u", state);
                    result = Exchange::IAppManager::AppLifecycleState::APP_STATE_TERMINATING;
                    break;
                case Exchange::ILifecycleManager::LifecycleState::HIBERNATED:
                    LOGINFO("HIBERNATED state %u", state);
                    result = Exchange::IAppManager::AppLifecycleState::APP_STATE_HIBERNATED;
                    break;
                default:
                    LOGWARN("Unknown state %u", state);
                    result = Exchange::IAppManager::AppLifecycleState::APP_STATE_UNKNOWN;
                    break;
            }
            return result;
        }

        void LifecycleInterfaceConnector::OnAppLifecycleStateChanged(const string& appId, const string& appInstanceId, const Exchange::ILifecycleManager::LifecycleState oldState, const Exchange::ILifecycleManager::LifecycleState newState, const string& navigationIntent)
        {
            LOGINFO("OnAppLifecycleStateChanged event triggered for appId=%s appInstanceId=%s oldState=%d newState=%d", appId.c_str(), appInstanceId.c_str(), static_cast<int>(oldState), static_cast<int>(newState));
            {
                std::lock_guard<std::mutex> lock(mLifecycleQueueMutex);
                mLifecycleTasks.push({appId, appInstanceId, oldState, newState, navigationIntent});
            }
            mLifecycleQueueCV.notify_one();
        }

        void LifecycleInterfaceConnector::OnAppStateChanged(const string& appId, Exchange::ILifecycleManager::LifecycleState state, const string& errorReason)
        {
            LOGINFO("OnAppStateChanged event triggered for appId %s: state=%d, errorReason=%s", appId.c_str(), static_cast<int>(state), errorReason.c_str());
            {
                std::lock_guard<std::mutex> lock(mLifecycleQueueMutex);
                mAppStateTasks.push({appId, state, errorReason});
            }
            mLifecycleQueueCV.notify_one();
        }

        void LifecycleInterfaceConnector::lifecycleWorker()
        {
            while (true)
            {
                std::unique_lock<std::mutex> lock(mLifecycleQueueMutex);
                mLifecycleQueueCV.wait(lock, [this]() {
                    return mStopLifecycleThread || !mLifecycleTasks.empty() || !mAppStateTasks.empty();
                });

                if (mStopLifecycleThread && mLifecycleTasks.empty() && mAppStateTasks.empty())
                {
                    break;
                }

                if (!mLifecycleTasks.empty())
                {
                    AppLifecycleTask task = mLifecycleTasks.front();
                    mLifecycleTasks.pop();
                    lock.unlock();
                    processAppLifecycleStateChanged(task.appId, task.appInstanceId, task.oldState, task.newState, task.navigationIntent);
                    continue;
                }

                if (!mAppStateTasks.empty())
                {
                    AppStateTask task = mAppStateTasks.front();
                    mAppStateTasks.pop();
                    lock.unlock();
                    processAppStateChanged(task.appId, task.state, task.errorReason);
                }
            }
        }

        void LifecycleInterfaceConnector::processAppLifecycleStateChanged(const string& appId, const string& appInstanceId, const Exchange::ILifecycleManager::LifecycleState oldState, const Exchange::ILifecycleManager::LifecycleState newState, const string& navigationIntent)
        {
            AppManagerImplementation* appManagerImplInstance = AppManagerImplementation::getInstance();
            Exchange::IAppManager::AppLifecycleState oldAppState = mapAppLifecycleState(oldState);
            Exchange::IAppManager::AppLifecycleState newAppState = mapAppLifecycleState(newState);
            bool shouldNotify = false;

            if (Exchange::IAppManager::APP_STATE_UNKNOWN == newAppState ||
                Exchange::IAppManager::APP_STATE_UNKNOWN == oldAppState)
            {
                LOGINFO("Skipping notification: new or old app state is UNKNOWN");
                return;
            }

            if(nullptr != appManagerImplInstance)
            {
                Core::SafeSyncType<Core::CriticalSection> lock(mAdminLock);
                bool notifyPauseCV = false;
                AppInfoManager::getInstance().update(appId, [&](AppInfo& a) {
                    if (a.getAppInstanceId() == appInstanceId)
                    {
                        a.setAppOldState(oldAppState);
                        a.setAppNewState(newAppState);
                        a.setAppLifecycleState(newState);
                        a.setAppIntent(("unexpectedTermination" == navigationIntent) ? "" : navigationIntent);
                        if (Exchange::ILifecycleManager::LifecycleState::ACTIVE == oldState ||
                            Exchange::ILifecycleManager::LifecycleState::ACTIVE == newState)
                        {
                            struct timespec stateChangeTime;
                            if(0 != (timespec_get(&stateChangeTime, TIME_UTC)))
                            {
                                a.setLastActiveStateChangeTime(stateChangeTime);
                            }
                            else
                            {
                                LOGERR("Unable to update the active state change time for appInstanceId: %s", appInstanceId.c_str());
                            }
                        }

                        if (Exchange::ILifecycleManager::LifecycleState::ACTIVE == newState)
                        {
                            gAppsActiveCounter++;
                            a.setLastActiveIndex(gAppsActiveCounter);
                        }
                        if (Exchange::IAppManager::AppLifecycleState::APP_STATE_PAUSED == newAppState)
                        {
                            if (mAppIdAwaitingPause == appId)
                                notifyPauseCV = true;
                        }
                    }
                });
                if (notifyPauseCV)
                {
                    std::lock_guard<std::mutex> lk(mStateMutex);
                    mStateChangedCV.notify_all();
                }
                shouldNotify = ((Exchange::IAppManager::AppLifecycleState::APP_STATE_LOADING == newAppState) ||
                                       (Exchange::IAppManager::AppLifecycleState::APP_STATE_ACTIVE == newAppState) ||
                                       (Exchange::IAppManager::AppLifecycleState::APP_STATE_PAUSED == newAppState) ||
                                       (Exchange::IAppManager::AppLifecycleState::APP_STATE_SUSPENDED == newAppState) ||
                                       (Exchange::IAppManager::AppLifecycleState::APP_STATE_HIBERNATED == newAppState) ||
                                       (Exchange::IAppManager::AppLifecycleState::APP_STATE_UNLOADED == newAppState));

                LOGINFO("shouldNotify %d for Appstate %u", shouldNotify, newAppState);

                if(shouldNotify)
                {
                    if(Exchange::IAppManager::AppLifecycleState::APP_STATE_UNLOADED == newAppState)
                    {
                        const bool isUnexpectedTermination = ("unexpectedTermination" == navigationIntent);
                        if (!isUnexpectedTermination)
                        {
                            LOGINFO("Terminate event from plugin");
                            appManagerImplInstance->handleOnAppLifecycleStateChanged(appId, appInstanceId, newAppState, oldAppState, Exchange::IAppManager::AppErrorReason::APP_ERROR_NONE, true);
                        }
                        else
                        {
                            LOGINFO("Unexpected container termination detected");
                            appManagerImplInstance->handleOnAppLifecycleStateChanged(appId, appInstanceId, newAppState, oldAppState, Exchange::IAppManager::AppErrorReason::APP_ERROR_ABORT, true);
                            const std::string storedInstanceId = AppInfoManager::getInstance().getAppInstanceId(appId);
                            if (false == storedInstanceId.empty())
                            {
                                const std::string crashReason = "Terminated unexpectedly";
                                AppManagerTelemetryReporting::getInstance().reportAppCrashedTelemetry(appId, storedInstanceId, crashReason);
                            }
                        }
                        mAppCurrentActionList.erase(appId);
                    }
                    else
                    {
                        appManagerImplInstance->handleOnAppLifecycleStateChanged(appId, appInstanceId, newAppState, oldAppState, Exchange::IAppManager::AppErrorReason::APP_ERROR_NONE, true);
                    }
                }

                if(Exchange::IAppManager::AppLifecycleState::APP_STATE_UNLOADED == newAppState)
                {
                    appManagerImplInstance->handleOnAppUnloaded(appId, appInstanceId);
                }

                AppManagerTelemetryReporting::getInstance().reportTelemetryDataOnStateChange(appId, newState);
            }
        }

        void LifecycleInterfaceConnector::processAppStateChanged(const string& appId, Exchange::ILifecycleManager::LifecycleState state, const string& errorReason)
        {
            string appInstanceId = "";
            Exchange::IAppManager::AppLifecycleState currentAppState = Exchange::IAppManager::AppLifecycleState::APP_STATE_UNLOADED;
            AppManagerImplementation* appManagerImplInstance = AppManagerImplementation::getInstance();
            Exchange::IAppManager::AppErrorReason errorCode = Exchange::IAppManager::AppErrorReason::APP_ERROR_NONE;

            if(nullptr == appManagerImplInstance)
            {
                LOGERR("Invalid AppManager Implementation Instance");
            }
            else
            {
                mAdminLock.Lock();
                if (!appId.empty())
                {
                    AppInfo snap;
                    if (AppInfoManager::getInstance().get(appId, snap))
                    {
                        appInstanceId = snap.getAppInstanceId();
                        currentAppState = snap.getAppNewState();
                    }
                    else
                    {
                        LOGERR("appId not found in database");
                    }
                }
                mAdminLock.Unlock();

                if (!errorReason.empty())
                {
                    errorCode = mapErrorReason(errorReason);
                    appManagerImplInstance->handleOnAppLifecycleStateChanged(appId, appInstanceId, Exchange::IAppManager::AppLifecycleState::APP_STATE_UNLOADED,
                        currentAppState, errorCode, true);
                    LOGINFO("Notified error event for appId %s: currentAppState=%d errorCode %d", appId.c_str(), static_cast<int>(currentAppState), static_cast<int>(errorCode));
                }
            }
        }

        Exchange::IAppManager::AppErrorReason LifecycleInterfaceConnector::mapErrorReason(const string& errorReason)
        {
            Exchange::IAppManager::AppErrorReason errorCode = Exchange::IAppManager::AppErrorReason::APP_ERROR_NONE;
            if(!errorReason.empty())
            {
                if(!errorReason.compare("ERROR_CREATE_DISPLAY"))
                {
                    errorCode = Exchange::IAppManager::AppErrorReason::APP_ERROR_CREATE_DISPLAY;
                }
                else if(!errorReason.compare("ERROR_DOBBY_SPEC"))
                {
                    errorCode = Exchange::IAppManager::AppErrorReason::APP_ERROR_DOBBY_SPEC;
                }
                else if(!errorReason.compare("ERROR_INVALID_PARAM"))
                {
                    errorCode = Exchange::IAppManager::AppErrorReason::APP_ERROR_INVALID_PARAM;
                }
                else
                {
                    errorCode = Exchange::IAppManager::AppErrorReason::APP_ERROR_UNKNOWN;
                }
            }
            return errorCode;
        }

        /* Returns appInstanceId for appId. Does not synchronize access to LoadedAppInfo.
         * Caller should take care about the synchronization.
         */
        string LifecycleInterfaceConnector::GetAppInstanceId(const string& appId) const
        {
            return AppInfoManager::getInstance().getAppInstanceId(appId);
        }

        void LifecycleInterfaceConnector::removeAppInfoByAppId(const string& appId)
        {
            if (AppInfoManager::getInstance().exists(appId))
            {
                LOGINFO("appId %s is removed from database", appId.c_str());
                AppInfoManager::getInstance().remove(appId);
            }
            else
            {
                LOGERR("AppInfo for appId '%s' not found", appId.c_str());
            }
        }

     } /* namespace Plugin */
} /* namespace WPEFramework */

