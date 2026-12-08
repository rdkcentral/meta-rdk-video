SUMMARY = "ENTServices appmanagers plugin"
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=e78363a23fa72036998d7f40b889d209"

PV = "1.3.0.3"
PR = "r0"

S = "${WORKDIR}/git"
inherit cmake pkgconfig

SRCREV = "97139c1115d27cc17385d5629d43225ba7a0d5a3"
SRCREV = "74fca820371bc9faa9da22a252f793731ea84eca"

SRC_URI = "${CMF_GITHUB_ROOT}/entservices-appmanagers;${CMF_GITHUB_SRC_URI_SUFFIX}"

PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"
TOOLCHAIN = "gcc"
DISTRO_FEATURES_CHECK = "wpe_r4_4 wpe_r4"
EXTRA_OECMAKE += "${@bb.utils.contains_any('DISTRO_FEATURES', '${DISTRO_FEATURES_CHECK}', ' -DUSE_THUNDER_R4=ON', '', d)}"

EXTRA_OECMAKE += "${@bb.utils.contains('DISTRO_FEATURES', 'wpe_security_util_disable', ' -DDISABLE_SECURITY_TOKEN=ON', '', d)}"
EXTRA_OECMAKE += " -DENABLE_RDKAPPMANAGERS_RUNTIMECONFIG=ON"

EXTRA_OECMAKE += "${@bb.utils.contains_any('DISTRO_FEATURES', 'prodlog-variant prod-variant', '-DRDK_APPMANAGERS_DEBUG=OFF', '-DRDK_APPMANAGERS_DEBUG=ON', d)}"
DEPENDS += "wpeframework wpeframework-tools-native wpeframework-clientlibraries"
DEPENDS += "yaml-cpp"
RDEPENDS:${PN} += "wpeframework"
DEPENDS += "packager-headers"
DEPENDS += "iptables"

CFLAGS  += " \
    -I=${includedir}/rdk/halif/power-manager \
    -I=${includedir}/rdk/halif/deepsleep-manager \
    "
TARGET_LDFLAGS += " -Wl,--no-as-needed -ltelemetry_msgsender -Wl,--as-needed "


CXXFLAGS += " -I${STAGING_DIR_TARGET}${includedir}/wdmp-c/ "
CXXFLAGS += " -I${STAGING_DIR_TARGET}${includedir}/trower-base64/ "
CXXFLAGS += " -DRFC_ENABLED "
# enable filtering for undefined interfaces and link local ip address notifications
CXXFLAGS += " -DNET_DEFINED_INTERFACES_ONLY -DNET_NO_LINK_LOCAL_ANNOUNCE "
CXXFLAGS += " -Wall -Werror "
CXXFLAGS:remove_morty = " -Wall -Werror "
SELECTED_OPTIMIZATION:append = " -Wno-deprecated-declarations"

# ----------------------------------------------------------------------------
DEVOPTIONS = "${@d.getVar('APPMGR_DEV_PKGCONFIG',True) if d.getVar('APPMGR_DEV_PKGCONFIG',True) else ''}"
PKG_SPECIFIER_SUPPORT = "${@d.getVar('ENABLE_PKG_SPECIFIER',True) if d.getVar('ENABLE_PKG_SPECIFIER',True) else ''}"
DEVOPTIONS = "${@d.getVar('APPMGR_DEV_PKGCONFIG',True) if d.getVar('APPMGR_DEV_PKGCONFIG',True) else ''}"
PKG_SPECIFIER_SUPPORT = "${@d.getVar('ENABLE_PKG_SPECIFIER',True) if d.getVar('ENABLE_PKG_SPECIFIER',True) else ''}"

PACKAGECONFIG ?= " telemetrysupport \
    ocicontainer \
    ${@bb.utils.contains('DISTRO_FEATURES', 'enable_bolt_apps', '', 'rdknativescript', d)} \
    runtimemanager \
    victimselector \
    resourcemonitor \
    resourcemonitor \
    packagemanager \
    lifecyclemanager \
    appstoragemanager \
    appmanager \
    preinstallmanager \
    downloadmanager \
    ${@bb.utils.contains('DISTRO_FEATURES', 'rdkwindowmanager', ' rdkwindowmanager ', '', d)} \
    telemetrymetrics \
    ${@bb.utils.contains('DISTRO_FEATURES', 'DAC-sec',              'ocicontainersec', '', d)} \
    ${@bb.utils.contains('DISTRO_FEATURES', 'opencdm', 'opencdmi', '', d)} \
    ${@bb.utils.contains('DISTRO_FEATURES', 'enable_rialto', 'rialtosupport', '', d)} \
    ${@bb.utils.contains('DISTRO_FEATURES', 'enable_ralf', ' ralfsupport', '', d)} \
    ${DEVOPTIONS} \
    ${PKG_SPECIFIER_SUPPORT} \
    ralfsupport \
    ${DEVOPTIONS} \
    ${PKG_SPECIFIER_SUPPORT} \
"

inherit features_check
EXTRA_OECMAKE += "${@bb.utils.contains('DISTRO_FEATURES', 'disable_security_agent', ' -DENABLE_SECURITY_AGENT=OFF ', '  ', d)}"

EXTRA_OECMAKE += "${@bb.utils.contains('DISTRO_FEATURES', 'resource-monitor', ' -DAPP_MANAGER_RESOURCE_MONITOR=ON ', ' -DAPP_MANAGER_RESOURCE_MONITOR=OFF ', d)}"

# Enable the RDKShell memcr feature support flags
EXTRA_OECMAKE += "${@bb.utils.contains('DISTRO_FEATURES', 'RDKTV_APP_HIBERNATE', ' -DPLUGIN_HIBERNATESUPPORT=ON -DPLUGIN_HIBERNATE_NATIVE_APPS_ON_SUSPENDED=ON','',d)}"

# ----------------------------------------------------------------------------

PACKAGECONFIG[ocicontainer]         = "-DPLUGIN_OCICONTAINER=ON, -DPLUGIN_OCICONTAINER=OFF, dobby entservices-apis systemd, dobby entservices-apis systemd"
PACKAGECONFIG[ocicontainersec]      = "                        ,                          ,   omi,   omi"
PACKAGECONFIG[rialtosupport]        = "-DRIALTO_SUPPORT=ON,-DRIALTO_SUPPORT=OFF,rialto,rialto-servermanager-lib"
PACKAGECONFIG[rdknativescript]      = "-DPLUGIN_NATIVEJS=ON -DPLUGIN_NATIVEJS_CLIENTIDENTIFIER='${NATIVEJS_CLIENTIDENTIFIER}',-DPLUGIN_NATIVEJS=OFF,rdknativescript,libuv"
PACKAGECONFIG[opencdmi]             = "-DPLUGIN_OPENCDMI=ON"
PACKAGECONFIG[telemetrysupport]     = "-DBUILD_ENABLE_TELEMETRY_LOGGING=ON,,telemetry,telemetry"
PACKAGECONFIG[telemetry]            = "-DPLUGIN_TELEMETRY=ON,,iarmbus iarmmgrs entservices-apis rfc rbus,iarmbus entservices-apis rfc rbus"
PACKAGECONFIG[runtimemanager]       = "-DPLUGIN_RUNTIME_MANAGER=ON ${RUNTIMEMANAGER_PLUGIN_ARGS},-DPLUGIN_RUNTIME_MANAGER=OFF,entservices-apis iptables,entservices-apis iptables"
PACKAGECONFIG[victimselector]       = "-DPLUGIN_VICTIM_SELECTOR=ON,-DPLUGIN_VICTIM_SELECTOR=OFF,entservices-apis,entservices-apis"
PACKAGECONFIG[resourcemonitor]      = "-DPLUGIN_RESOURCEMONITOR=ON,-DPLUGIN_RESOURCEMONITOR=OFF,entservices-apis,entservices-apis"
PACKAGECONFIG[resourcemonitor]      = "-DPLUGIN_RESOURCEMONITOR=ON,-DPLUGIN_RESOURCEMONITOR=OFF,entservices-apis,entservices-apis"
PACKAGECONFIG[packagemanager]       = "-DPLUGIN_PACKAGE_MANAGER=ON ${PACKAGEMANAGER_PLUGIN_ARGS} -DLIB_PACKAGE=ON -DSYSROOT_PATH=${STAGING_DIR_TARGET},-DPLUGIN_PACKAGE_MANAGER=OFF -DLIB_PACKAGE=OFF,curl virtual/libpackage,curl virtual/libpackage"
PACKAGECONFIG[lifecyclemanager]     = "-DPLUGIN_LIFECYCLE_MANAGER=ON,-DPLUGIN_LIFECYCLE_MANAGER=OFF,websocketpp entservices-apis,entservices-apis"
PACKAGECONFIG[appstoragemanager]    = "-DPLUGIN_APP_STORAGE_MANAGER=ON ${APPSTORAGEMANAGER_PLUGIN_ARGS},-DPLUGIN_APP_STORAGE_MANAGER=OFF,entservices-apis,entservices-apis"
PACKAGECONFIG[appmanager]           = "-DPLUGIN_APPMANAGER=ON,-DPLUGIN_APPMANAGER=OFF,entservices-apis,entservices-apis"
PACKAGECONFIG[preinstallmanager]    = "-DPLUGIN_PREINSTALL_MANAGER=ON ${PREINSTALLMANAGER_PLUGIN_ARGS},-DPLUGIN_PREINSTALL_MANAGER=OFF,entservices-apis,entservices-apis"
PACKAGECONFIG[downloadmanager]      = "-DPLUGIN_DOWNLOADMANAGER=ON ${DOWNLOADMANAGER_PLUGIN_ARGS} -DLIB_PACKAGE=ON -DSYSROOT_PATH=${STAGING_DIR_TARGET},-DPLUGIN_DOWNLOADMANAGER=OFF -DLIB_PACKAGE=OFF,entservices-apis curl virtual/libpackage,entservices-apis curl virtual/libpackage"
PACKAGECONFIG[rdkwindowmanager]     = "-DPLUGIN_RDK_WINDOW_MANAGER=ON,-DPLUGIN_RDK_WINDOW_MANAGER=OFF,rdkwindowmanager entservices-apis,rdkwindowmanager entservices-apis"
PACKAGECONFIG[telemetrymetrics]     = "-DPLUGIN_TELEMETRYMETRICS=ON,-DPLUGIN_TELEMETRYMETRICS=OFF,entservices-apis,entservices-apis"
PACKAGECONFIG[ralfsupport] = "-DRALF_PACKAGE_SUPPORT=ON, -DRALF_PACKAGE_SUPPORT=OFF,ralf-utils jsoncpp, ralf-utils jsoncpp"

PACKAGECONFIG[devoptions] = "-DDEV_MOUNT_SUPPORT=ON, -DDEV_MOUNT_SUPPORT=OFF"
PACKAGECONFIG[packagespecifier] ="-DPKG_SPECIFIER_SUPPORT=ON , -DPKG_SPECIFIER_SUPPORT=OFF"
PACKAGECONFIG[devoptions] = "-DDEV_MOUNT_SUPPORT=ON, -DDEV_MOUNT_SUPPORT=OFF"
PACKAGECONFIG[packagespecifier] ="-DPKG_SPECIFIER_SUPPORT=ON , -DPKG_SPECIFIER_SUPPORT=OFF"
# ----------------------------------------------------------------------------

PACKAGEMANAGER_PLUGIN_ARGS         ?= " \
                                       -DPLUGIN_PACKAGEMANAGER_DOWNLOAD_DIR=${APP_DOWNLOAD_DIRECTORY} \
"
RUNTIMEMANAGER_PLUGIN_ARGS         ?= " \
                                       -DPLUGIN_RUNTIME_APP_PORTAL=${RUNTIME_APP_PORTAL} \
                                       -DPLUGIN_RUNTIME_CONFIG_FILE=${RUNTIME_CONFIG_FILE} \
"

PREINSTALLMANAGER_PLUGIN_ARGS         ?= " \
                                       -DPLUGIN_PREINSTALL_MANAGER_APP_PREINSTALL_DIRECTORY=${APP_PREINSTALL_DIRECTORY} \
"

DOWNLOADMANAGER_PLUGIN_ARGS         ?= " \
                                       -DPLUGIN_DOWNLOADMANAGER_DOWNLOAD_DIR=${APP_DOWNLOAD_DIRECTORY} \
"

APPSTORAGEMANAGER_PLUGIN_ARGS       ?= " \
                                       -DPLUGIN_APP_STORAGE_MANAGER_PATH=${DEFAULT_APP_STORAGE_PATH} \
"

RUNTIME_APP_PORTAL ?= "com.sky.as.apps"
APP_PREINSTALL_DIRECTORY ?= "/opt/preinstall"
RUNTIME_CONFIG_FILE ?= ""
APP_DOWNLOAD_DIRECTORY ?= "/opt/CDL/"
DEFAULT_APP_STORAGE_PATH ?= "/opt/persistent/storageManager"
NATIVEJS_CLIENTIDENTIFIER ?= "wst-nativejs"

EXTRA_OECMAKE += " \
    -DBUILD_REFERENCE=${SRCREV} \
    -DBUILD_SHARED_LIBS=ON \
    -DSECAPI_LIB=sec_api \
    -DAIMANAGERS_TELEMETRY_METRICS_SUPPORT=ON \
"
EXTRA_OECMAKE += "${@bb.utils.contains('DISTRO_FEATURES', 'USE_LIBPACKAGE_RALF', '-DUSE_LIBPACKAGE_RALF=ON', '', d)}"

# TBD - set SECAPI_LIB to hw secapi once RDK-12682 changes are available
EXTRA_OECMAKE += " \
    -DBUILD_AMLOGIC=ON \
    -DBUILD_LLAMA=ON \
"

# Check if DRI_DEVICE_NAME is defined. If yes- use that as DEFAULT_DEVICE. If not, use DEFAULT_DEVICE configured from rdkservices.
python () {
    dri_device_name = d.getVar('DRI_DEVICE_NAME')
    if dri_device_name:
        d.appendVar('OECMAKE_CXX_FLAGS', ' -DDEFAULT_DEVICE=\'\\"{}\\"\' '.format(dri_device_name))
}

do_install:append() {
    if ${@bb.utils.contains('DISTRO_FEATURES', 'thunder_startup_services', 'true', 'false', d)} == 'true'; then
        if [ -d "${D}/etc/WPEFramework/plugins" ]; then
            find ${D}/etc/WPEFramework/plugins/ -type f | xargs sed -i -r 's/"autostart"[[:space:]]*:[[:space:]]*true/"autostart":false/g'
        fi
    fi

    # Keep AppManagersHelpers canonical in ${libdir} so dynamic linker resolves
    # NEEDED entries without relying on plugin directory lookups.
    if [ -f "${D}${libdir}/wpeframework/plugins/libAppManagersHelpers.so" ]; then
        install -d "${D}${libdir}"
        mv "${D}${libdir}/wpeframework/plugins/libAppManagersHelpers.so" "${D}${libdir}/libAppManagersHelpers.so"
    fi

    # Write component version info for appinfraversion.txt merge
    install -d ${D}${sysconfdir}
    echo "APP_MANAGERS_PV = \"${PV}\""     >  ${D}${sysconfdir}/appmanagersversion.txt
    echo "APP_MANAGERS_SHA = \"${SRCREV}\"" >> ${D}${sysconfdir}/appmanagersversion.txt
}

# ----------------------------------------------------------------------------

FILES_SOLIBSDEV = ""
FILES:${PN} += "${libdir}/wpeframework/plugins/*.so ${libdir}/*.so ${datadir}/WPEFramework/*"
FILES:${PN} += "${@bb.utils.contains('PACKAGECONFIG', 'ralfsupport', '${datadir}/*', '', d)}"

INSANE_SKIP:${PN} += "libdir staticdev dev-so"
INSANE_SKIP:${PN}-dbg += "libdir"
