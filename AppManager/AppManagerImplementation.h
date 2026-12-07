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

#pragma once

#include "Module.h"
#include <interfaces/Ids.h>
#include <interfaces/IAppManager.h>
#ifdef APP_MANAGER_RESOURCE_MONITOR
#include <interfaces/IResourceMonitor.h>
#endif
#include <interfaces/IStore2.h>
#include <interfaces/IConfiguration.h>
#include <interfaces/IAppPackageManager.h>
#include <interfaces/IAppStorageManager.h>
#include "tracing/Logging.h"
#include <com/com.h>
#include <core/core.h>
#include <plugins/plugins.h>
#ifdef APP_MANAGER_RESOURCE_MONITOR
#include "AppStateTransitionManager.h"
#endif
#include "LifecycleInterfaceConnector.h"
#include <interfaces/IPackageManager.h>
#include <map>
#include <deque>
#include <memory>
#include "AppManagerTypes.h"
#include "AppInfoManager.h"
#include "RuntimeConfigPayload.h"

namespace WPEFramework {
namespace Plugin {

    class AppManagerImplementation : public Exchange::IAppManager, public Exchange::IConfiguration {

    public:
        AppManagerImplementation();
        ~AppManagerImplementation() override;

        static AppManagerImplementation* getInstance();
        AppManagerImplementation(const AppManagerImplementation&) = delete;
        AppManagerImplementation& operator=(const AppManagerImplementation&) = delete;

        BEGIN_INTERFACE_MAP(AppManagerImplementation)
        INTERFACE_ENTRY(Exchange::IAppManager)
        INTERFACE_ENTRY(Exchange::IConfiguration)
        END_INTERFACE_MAP

    public:
        /* ----------------------------------------------------------------
         * Type aliases — kept for backward compatibility with existing
         * call-sites that use AppManagerImplementation::ApplicationType etc.
         * The canonical definitions live in AppManagerTypes.h.
         * ---------------------------------------------------------------- */
        using ApplicationType = AppManagerTypes::ApplicationType;
        using PackageInfo     = AppManagerTypes::PackageInfo;
        using CurrentAction   = AppManagerTypes::CurrentAction;
        using AppInfo         = Plugin::AppInfo;          ///< Resolved via AppInfo.h

        static constexpr ApplicationType APPLICATION_TYPE_UNKNOWN     = AppManagerTypes::APPLICATION_TYPE_UNKNOWN;
        static constexpr ApplicationType APPLICATION_TYPE_INTERACTIVE = AppManagerTypes::APPLICATION_TYPE_INTERACTIVE;
        static constexpr ApplicationType APPLICATION_TYPE_SYSTEM      = AppManagerTypes::APPLICATION_TYPE_SYSTEM;

        static constexpr CurrentAction APP_ACTION_NONE      = AppManagerTypes::APP_ACTION_NONE;
        static constexpr CurrentAction APP_ACTION_LAUNCH    = AppManagerTypes::APP_ACTION_LAUNCH;
        static constexpr CurrentAction APP_ACTION_PRELOAD   = AppManagerTypes::APP_ACTION_PRELOAD;
        static constexpr CurrentAction APP_ACTION_SUSPEND   = AppManagerTypes::APP_ACTION_SUSPEND;
        static constexpr CurrentAction APP_ACTION_RESUME    = AppManagerTypes::APP_ACTION_RESUME;
        static constexpr CurrentAction APP_ACTION_CLOSE     = AppManagerTypes::APP_ACTION_CLOSE;
        static constexpr CurrentAction APP_ACTION_TERMINATE = AppManagerTypes::APP_ACTION_TERMINATE;
        static constexpr CurrentAction APP_ACTION_HIBERNATE = AppManagerTypes::APP_ACTION_HIBERNATE;
        static constexpr CurrentAction APP_ACTION_KILL      = AppManagerTypes::APP_ACTION_KILL;

         enum CurrentActionError{
            ERROR_NONE,
            ERROR_INVALID_PARAMS,
            ERROR_INTERNAL,
            ERROR_PACKAGE_LOCK,
            ERROR_PACKAGE_UNLOCK,
            ERROR_PACKAGE_LIST_FETCH,
            ERROR_PACKAGE_NOT_INSTALLED,
            ERROR_PACKAGE_INVALID,
            ERROR_SPAWN_APP,
            ERROR_UNLOAD_APP,
            ERROR_KILL_APP,
            ERROR_SET_TARGET_APP_STATE
        };

        enum EventNames {
            APP_EVENT_UNKNOWN = 0,
            APP_EVENT_LIFECYCLE_STATE_CHANGED,
            APP_EVENT_INSTALLATION_STATUS,
            APP_EVENT_LAUNCH_REQUEST,
            APP_EVENT_UNLOADED
        };

        struct AppLaunchRequestParam{
            string appId;
            string launchArgs;
            string intent;
            string packageVersion;
        };

        struct AppManagerRequest{
            CurrentAction mRequestAction;
            std::shared_ptr<void> mRequestParam;
        };

        private:
        class PackageManagerNotification : public Exchange::IPackageInstaller::INotification {

        public:
            PackageManagerNotification(AppManagerImplementation& parent) : mParent(parent){}
            ~PackageManagerNotification(){}

        void OnAppInstallationStatus(const string& jsonresponse)
        {
            LOGINFO("AppManagerImplementation on OnAppInstallationStatus");
            mParent.OnAppInstallationStatus(jsonresponse);
        }

        BEGIN_INTERFACE_MAP(PackageManagerNotification)
        INTERFACE_ENTRY(Exchange::IPackageInstaller::INotification)
        END_INTERFACE_MAP

        private:
            AppManagerImplementation& mParent;
        };

    #ifdef APP_MANAGER_RESOURCE_MONITOR
        class ResourceMonitorNotification : public Exchange::IResourceMonitor::INotification {
        public:
            explicit ResourceMonitorNotification(AppManagerImplementation& parent)
                : mParent(parent) {}

            void OnReconciliationComplete(const string& appId, const bool targetRamAchieved) override;

            BEGIN_INTERFACE_MAP(ResourceMonitorNotification)
            INTERFACE_ENTRY(Exchange::IResourceMonitor::INotification)
            END_INTERFACE_MAP

        private:
            AppManagerImplementation& mParent;
        };
#endif

        class EXTERNAL Job : public Core::IDispatch {
        protected:
                 explicit Job(AppManagerImplementation *appManagerImplementation)
                : mAppManagerImplementation(appManagerImplementation)
                     {
                if (mAppManagerImplementation != nullptr) {
                    mAppManagerImplementation->AddRef();
                }
            }

       public:
            Job() = delete;
            Job(const Job&) = delete;
            Job& operator=(const Job&) = delete;
            ~Job() {
                if (mAppManagerImplementation != nullptr) {
                    mAppManagerImplementation->Release();
                }
            }

       public:
            static Core::ProxyType<Core::IDispatch> Create(AppManagerImplementation *appManagerImplementation) {
#ifndef USE_THUNDER_R4
                return (Core::proxy_cast<Core::IDispatch>(Core::ProxyType<Job>::Create(appManagerImplementation)));
#else
                return (Core::ProxyType<Core::IDispatch>(Core::ProxyType<Job>::Create(appManagerImplementation)));
#endif
            }

            virtual void Dispatch() {
                mAppManagerImplementation->drainEvents();
            }
        private:
            AppManagerImplementation *mAppManagerImplementation;
        };

    public:
        Core::hresult Register(Exchange::IAppManager::INotification *notification) override ;
        Core::hresult Unregister(Exchange::IAppManager::INotification *notification) override ;
        Core::hresult LaunchApp(const string& appId , const string& intent , const string& launchArgs) override;
        Core::hresult CloseApp(const string& appId) override;
        Core::hresult TerminateApp(const string& appId) override;
        Core::hresult KillApp(const string& appId) override;
        Core::hresult GetLoadedApps(Exchange::IAppManager::ILoadedAppInfoIterator*& appData) override;
        Core::hresult SendIntent(const string& appId , const string& intent) override;
        Core::hresult PreloadApp(const string& appId , const string& intent , const string& launchArgs ,string& error) override;
        Core::hresult GetAppProperty(const string& appId , const string& key , string& value) override;
        Core::hresult SetAppProperty(const string& appId , const string& key ,const string& value) override;
        Core::hresult GetInstalledApps(string& apps) override;
        Core::hresult IsInstalled(const string& appId, bool& installed) override;
        Core::hresult StartSystemApp(const string& appId) override;
        Core::hresult StopSystemApp(const string& appId) override;
        Core::hresult ClearAppData(const string& appId) override;
        Core::hresult ClearAllAppData() override;
        Core::hresult GetAppMetadata(const string& appId, const string& metaData, string& result) override;
        Core::hresult GetMaxRunningApps(int32_t& maxRunningApps) const override;
        Core::hresult GetMaxHibernatedApps(int32_t& maxHibernatedApps) const override;
        Core::hresult GetMaxHibernatedFlashUsage(int32_t& maxHibernatedFlashUsage) const override;
        Core::hresult GetMaxInactiveRamUsage(int32_t& maxInactiveRamUsage) const override;
        bool SupportsHibernation(const string& appId);
    #ifdef APP_MANAGER_RESOURCE_MONITOR
        Core::hresult SetInactiveTargetState(const string& appId, Exchange::ILifecycleManager::LifecycleState state);
        Core::hresult Reconcile(const string& appId, uint32_t ramTargetMB, bool allowTerminate);
        uint32_t GetAppRamTargetMB(const string& appId) const;
        bool IsHibernationEnabled() const;
        bool HasHibernationFlashSpace(const string& appId) const;
    #endif
        void handleOnAppLifecycleStateChanged(const string& appId, const string& appInstanceId, const Exchange::IAppManager::AppLifecycleState newState,
                                        const Exchange::IAppManager::AppLifecycleState oldState, const Exchange::IAppManager::AppErrorReason errorReason, bool flush=false);
        void handleOnAppUnloaded(const string& appId, const string& appInstanceId);
        void handleOnAppLaunchRequest(const string& appId, const string& intent, const string& source);
        std::string getInstallAppType(ApplicationType type);

        // IConfiguration methods
        uint32_t Configure(PluginHost::IShell* service) override;

    private: /* private methods */
        Core::hresult createPersistentStoreRemoteStoreObject();
        void releasePersistentStoreRemoteStoreObject();
        Core::hresult createPackageManagerObject();
        void releasePackageManagerObject();
        void getCustomValues(Utils::RuntimeConfigPayload& runtimeConfigPayload);
        Core::hresult createStorageManagerRemoteObject();
        void releaseStorageManagerRemoteObject();
    #ifdef APP_MANAGER_RESOURCE_MONITOR
        Core::hresult createResourceMonitorRemoteObject();
        Core::hresult createResourceMonitorRemoteObjectLocked();
        void releaseResourceMonitorRemoteObject();
        void OnReconciliationComplete(const string& appId, bool targetRamAchieved);
        bool CompletePendingPreload(const string& appId, bool targetRamAchieved);
    #endif
    private:
        mutable Core::CriticalSection mAdminLock;
        std::mutex mEventQueueLock;
        std::deque<std::pair<EventNames, JsonObject>> mEventQueue;
        bool mEventDispatchScheduled { false };
        std::list<Exchange::IAppManager::INotification*> mAppManagerNotification;
        LifecycleInterfaceConnector* mLifecycleInterfaceConnector;
        Exchange::IStore2* mPersistentStoreRemoteStoreObject;
        Exchange::IPackageHandler* mPackageManagerHandlerObject;
        Exchange::IPackageInstaller* mPackageManagerInstallerObject;
        Exchange::IAppStorageManager* mStorageManagerRemoteObject;
    #ifdef APP_MANAGER_RESOURCE_MONITOR
        std::mutex mResourceMonitorLock;
        Exchange::IResourceMonitor* mResourceMonitorRemoteObject;
    #endif
        PluginHost::IShell* mCurrentservice;
        Core::Sink<PackageManagerNotification> mPackageManagerNotification;
    #ifdef APP_MANAGER_RESOURCE_MONITOR
        Core::Sink<ResourceMonitorNotification> mResourceMonitorNotification;
    #endif
        bool mEnhancedLoggingEnabled;
        std::thread mAppManagerWorkerThread;
        std::mutex mAppManagerLock;
        std::condition_variable mAppRequestListCV;
        std::list<std::shared_ptr<AppManagerRequest>> mAppRequestList;
    #ifdef APP_MANAGER_RESOURCE_MONITOR
        std::mutex mPendingPreloadLock;
        std::map<std::string, std::shared_ptr<AppLaunchRequestParam>> mPendingPreloads;
        std::string mHibernationStoragePath;
        bool mHibernationEnabled{false};
        std::unique_ptr<AppStateTransitionManager> mStateTransitionManager;
    #endif
        Core::hresult fetchAppPackageList(std::vector<WPEFramework::Exchange::IPackageInstaller::Package>& packageList);
        void checkInstallDetails(const std::string& appId, bool& installed, std::string& version,
                     const std::vector<WPEFramework::Exchange::IPackageInstaller::Package>& packageList);
        Core::hresult packageLock(const string& appId, PackageInfo &packageData, Exchange::IPackageHandler::LockReason lockReason, bool* lockAcquired = nullptr);
        Core::hresult packageUnLock(const string& appId);
        bool createOrUpdatePackageInfoByAppId(const string& appId, PackageInfo &packageData);
        bool removeAppInfoByAppId(const string &appId);
        void OnAppInstallationStatus(const string& jsonresponse);
        void  AppManagerWorkerThread(void);
        void dispatchEvent(EventNames, const JsonObject &params);
        void drainEvents();
        void Dispatch(EventNames event, const JsonObject params);
        friend class Job;

    public/*members*/:
        static AppManagerImplementation* _instance;

    public: /* public methods */
        void updateCurrentAction(const std::string& appId, CurrentAction action);
        void updateCurrentActionTime(const std::string& appId, time_t currentActionTime, CurrentAction currentAction);
        Core::hresult releaseDeferredReplacementLock(const std::string& appId, const std::string& requestedVersion);
    bool checkInstallUninstallBlock(const std::string& appId);
    };
} /* namespace Plugin */
} /* namespace WPEFramework */



