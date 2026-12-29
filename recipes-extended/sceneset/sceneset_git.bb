SUMMARY = "This recipe provides the sceneset component for RDK "

LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=407da69579b1d6dd0c1e099faeb9624b"

PV = "0.10.0"
PR = "r0"
PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"

inherit cmake pkgconfig systemd

# Config exposed variable is FACTORY_APPS_PATH, map it as FACTORY_APP_PATH

EXTRA_OECMAKE += "-DSCENESET_DEFAULT_APPNAME='${SCENESET_DEFAULT_APPNAME}' \
                 -DFACTORY_APP_PATH='${FACTORY_APPS_PATH}' \
                 -DAPP_PREINSTALL_DIRECTORY='${APP_PREINSTALL_DIRECTORY}'"

DEPENDS += "wpeframework entservices-apis ralf-utils telemetry"

# Sceneset T2 telemetry support
CXXFLAGS += " -I${STAGING_DIR_TARGET}${includedir}/wdmp-c/ "
TARGET_LDFLAGS += " -Wl,--no-as-needed -ltelemetry_msgsender -Wl,--as-needed "
EXTRA_OECMAKE += " -DSCENESET_TELEMETRY_METRICS_SUPPORT=ON"
EXTRA_OECMAKE += " -DENABLE_FIRMWARE_CHANGE_DETECTION=ON"
EXTRA_OECMAKE += " -DDISABLE_REFERENCE_APP_UPDATE=ON"

RDEPENDS:${PN} += " ralf-utils"

#RDK logging support
inherit syslog-ng-config-gen

SYSLOG-NG_FILTER = "sceneset"
SYSLOG-NG_SERVICE_sceneset = "sceneset.service"
# Logs to /opt/logs/sceneset.log
SYSLOG-NG_DESTINATION_sceneset = "sceneset.log"
SYSLOG-NG_LOGRATE_sceneset = "high"

SRCREV = "8b5f416f358e01bf766b177f5412989ef241f838"
SRC_URI = "${CMF_GITHUB_ROOT}/sceneset;${CMF_GITHUB_SRC_URI_SUFFIX};name=sceneset \
           file://10-appgateway-dependency.conf"
SRCREV_FORMAT = "sceneset"

S = "${WORKDIR}/git"

do_install:append() {
    install -d ${D}${systemd_unitdir}/system
    install -m 0644 ${S}/systemd/sceneset.service ${D}${systemd_unitdir}/system/sceneset.service
    if ${@bb.utils.contains('DISTRO_FEATURES', 'appgateway_sceneset', 'true', 'false', d)}; then
        install -d ${D}${systemd_unitdir}/system/sceneset.service.d
        install -m 0644 ${WORKDIR}/10-appgateway-dependency.conf \
            ${D}${systemd_unitdir}/system/sceneset.service.d/10-appgateway-dependency.conf
    fi
}

FILES:${PN} += "${bindir}/*"
FILES:${PN} += "${systemd_unitdir}/system/*"
FILES:${PN} += "${systemd_unitdir}/system/sceneset.service.d/*"

SYSTEMD_SERVICE:${PN} = "sceneset.service"

