SUMMARY = "NetworkManager Thunder Plugin"
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=86d3f3a95c324c9479bd8986968f4327"

# connectivity configuration
NETWORKMANAGER_CONN_ENDPOINT_1 ?= "http://clients3.google.com/generate_204"
NETWORKMANAGER_CONN_MONITOR_INTERVAL ?= "60"

# stun configuration
NETWORKMANAGER_STUN_ENDPOINT ?= "stun.l.google.com"
NETWORKMANAGER_STUN_PORT ?= "19302"

# Default Loglevel configuration
NETWORKMANAGER_LOGLEVEL ?= "3"

PR = "r0"
PV = "v4.9.0"
S = "${WORKDIR}/git"

SRC_URI = "git://github.com/rdkcentral/networkmanager.git;protocol=https;branch=topic/tcpdump_504_error"
SRC_URI:append = " file://NetworkDebug.service"

SRCREV = "9722561c75e2854bc7c659fe1c315985132f4365"

PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"
DEPENDS = " openssl rdk-logger zlib boost curl glib-2.0 wpeframework entservices-apis wpeframework-tools-native libsoup-2.4 gupnp gssdp telemetry iarmbus iarmmgrs ${@bb.utils.contains('DISTRO_FEATURES', 'ENABLE_NETWORKMANAGER', ' networkmanager ', '', d)} "
RDEPENDS:${PN} += " tcpdump wpeframework rdk-logger curl iarmbus iarmmgrs ${@bb.utils.contains('DISTRO_FEATURES', 'ENABLE_NETWORKMANAGER', ' networkmanager ', '', d)} "

inherit cmake pkgconfig python3native systemd

# Specify any options you want to pass to cmake using EXTRA_OECMAKE:
EXTRA_OECMAKE += " \
                -DCMAKE_SYSROOT=${STAGING_DIR_HOST} \
                -DPLUGIN_NETWORKMANAGER_CONN_ENDPOINT_1="${NETWORKMANAGER_CONN_ENDPOINT_1}" \
                -DPLUGIN_NETWORKMANAGER_STUN_ENDPOINT="${NETWORKMANAGER_STUN_ENDPOINT}" \
                -DPLUGIN_NETWORKMANAGER_STUN_PORT="${NETWORKMANAGER_STUN_PORT}" \
                -DPLUGIN_NETWORKMANAGER_LOGLEVEL="${NETWORKMANAGER_LOGLEVEL}" \
                -DPLUGIN_NETWORKMANAGER_CONN_MONITOR_INTERVAL="${NETWORKMANAGER_CONN_MONITOR_INTERVAL}" \
                ${@bb.utils.contains('DISTRO_FEATURES', 'ENABLE_NETWORKMANAGER', '-DENABLE_GNOME_NETWORKMANAGER=ON', '', d)}  \
                -DPLUGIN_BUILD_REFERENCE="${SRCREV}" \
                -DCMAKE_VERBOSE_MAKEFILE:BOOL=ON    \
                -DUSE_TELEMETRY=ON \
                -DENABLE_ROUTER_DISCOVERY_TOOL=ON \
                -DENABLE_MIGRATION_MFRMGR_SUPPORT=ON \
                -DUSE_RDK_LOGGER=ON \
                "

CXXFLAGS += "-I${STAGING_INCDIR}/rdk/iarmbus -I${STAGING_INCDIR}/rdk/iarmmgrs-hal"
CFLAGS += "-I${STAGING_INCDIR}/rdk/iarmbus -I${STAGING_INCDIR}/rdk/iarmmgrs-hal"

do_install:append(){
    install -d ${D}${sysconfdir}/NetworkManager
    install -d ${D}${sysconfdir}/NetworkManager/conf.d
    install -d ${D}${systemd_unitdir}/system
    install -m 0755 ${S}/conf/99-default-link-local ${D}${sysconfdir}/NetworkManager/conf.d/99-default-link-local.conf
    install -m 0644 ${WORKDIR}/NetworkDebug.service ${D}${systemd_unitdir}/system
    install -m 0644 ${S}/plugin/gnome/systemd/wifi-guard.path ${D}${systemd_unitdir}/system
    install -m 0644 ${S}/plugin/gnome/systemd/wifi-guard.service ${D}${systemd_unitdir}/system
    install -m 0755 ${S}/plugin/gnome/scripts/handle-wifi-interface.sh ${D}${base_libdir}/rdk
}

# Configure Logging for the Router Discovery Tool
inherit syslog-ng-config-gen logrotate_config
SYSLOG-NG_FILTER = "routerDiscovery"
SYSLOG-NG_SERVICE_routerDiscovery = "routerDiscovery@wlan0.service routerDiscovery@eth0.service"
SYSLOG-NG_DESTINATION_routerDiscovery = "routerInfo.log"
SYSLOG-NG_LOGRATE_routerDiscovery = "low"

LOGROTATE_NAME="routerDiscovery"
LOGROTATE_LOGNAME_routerDiscovery="routerInfo.log"
LOGROTATE_SIZE_routerDiscovery="512000"
LOGROTATE_ROTATION_routerDiscovery="3"
LOGROTATE_SIZE_MEM_routerDiscovery="512000"
LOGROTATE_ROTATION_MEM_routerDiscovery="3"

#Restrict debian package renaming
DEBIAN_NOAUTONAME:${PN} = "1"
DEBIAN_NOAUTONAME:${PN}-dev = "1"
DEBIAN_NOAUTONAME:${PN}-dbg = "1"

SYSTEMD_SERVICE:${PN} += "wifi-guard.path"

# Configure RootFS stuff
FILES:${PN} += "${bindir}/* "
FILES:${PN} += "${libdir}/* "
FILES:${PN} += "${sysconfdir}/* "
FILES:${PN} += "${systemd_unitdir}/system/* "
FILES:${PN} += "${base_libdir}/rdk/*"
FILES:${PN}-dev += "${includedir}/*"

SYSTEMD_SERVICE:${PN} +=  "NetworkDebug.service"
SYSTEMD_AUTO_ENABLE:${PN} = "disable"
