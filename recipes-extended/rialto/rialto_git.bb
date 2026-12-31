######################################################################
# RIALTO
######################################################################
#
# Rialto provides a solution to implement the AV (audio and video) pipelines of containerised native applications
# and browsers without exposing hardware-specific handles and critical system resources inside the application containers
#
# Please contact DL-Rialto@sky.uk if you want to change this file or in case of problems

SUMMARY = "Rialto"
LICENSE  = "Apache-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=b679e934da2525398d071accae36703c"

require rialto_revision.inc

PV = "${RIALTO_VERSION}"
PR = "${RIALTO_PR}"

SRCREV = "${RIALTO_SRCREV}"
SRC_URI = "${CMF_GITHUB_ROOT}/rialto;protocol=${CMF_GIT_PROTOCOL};branch=${RIALTO_BRANCH}"
SRC_URI += "file://0001-link-rdkgstreamerutilsplatform.patch"
SRC_URI += "${@bb.utils.contains('DISTRO_FEATURES', 'thunder_r5',' file://0002-Thunder-5.3.0-compilation-Error.patch','',d)}"

DEPENDS = "openssl jsoncpp protobuf protobuf-native"
DEPENDS:append = " virtual/vendor-rdk-gstreamer-utils-platform yaml-cpp"
# entservices-opencdmi provides opencdm/open_cdm.h and ocdm.pc; wpeframework-clientlibraries is still used for other Thunder components (see PACKAGECONFIG[server]).
DEPENDS:append = " entservices-opencdmi"
S = "${WORKDIR}/git"
inherit pkgconfig cmake coverity features_check

EXTRA_OECMAKE += " ${@bb.utils.contains("IMAGE_FEATURES", "prod", "-DRIALTO_BUILD_TYPE=Release", "-DRIALTO_BUILD_TYPE=Debug", d)} "

PACKAGES =+ "${PN}-client ${PN}-server ${PN}-servermanager-lib ${PN}-servermanager ${PN}-client-dev ${PN}-server-dev ${PN}-servermanager-lib-dev ${PN}-servermanager-dev "

PACKAGES =+ "${PN}-client-dbg ${PN}-server-dbg ${PN}-servermanager-lib-dbg ${PN}-servermanager-dbg "

PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"
PACKAGECONFIG[server] = "-DENABLE_SERVER=ON,-DENABLE_SERVER=OFF,wpeframework-clientlibraries gstreamer1.0 gstreamer1.0-plugins-base glib-2.0 virtual/vendor-rdk-gstreamer-utils-platform rdk-gstreamer-utils"
PACKAGECONFIG[servermanager] = "-DENABLE_SERVER_MANAGER=ON,-DENABLE_SERVER_MANAGER=OFF,mongoose,"

# The 'servermanager' package config has a runtime
# dependency on the 'RialtoServer' executable and as such
# requires the 'server' package config to be enabled as well.
PACKAGECONFIG ??= "server servermanager"

RDEPENDS:${PN} += "protobuf mongoose"
RDEPENDS:${PN}-server += " virtual/vendor-rdk-gstreamer-utils-platform rdk-gstreamer-utils yaml-cpp"
RDEPENDS:${PN}-servermanager += "${PN}-server"
RDEPENDS:${PN}-servermanager-lib += " virtual/vendor-rdk-gstreamer-utils-platform rdk-gstreamer-utils"

FILES:${PN}-client += "${libdir}/libRialtoClient.so.*"
FILES:${PN}-server += "${bindir}/RialtoServer"
FILES:${PN}-servermanager += "${bindir}/RialtoServerManagerSim"
FILES:${PN}-servermanager-lib += "${libdir}/libRialtoServerManager.so.*"
FILES:${PN}-client-dev += " ${libdir}/libRialtoClient.so"
FILES:${PN}-servermanager-lib-dev += " ${includedir}/rialto ${libdir}/libRialtoServerManager.so"

FILES:${PN}-client-dbg += "${libdir}/.debug/libRialtoClient.so*"
FILES:${PN}-server-dbg += "${bindir}/.debug/RialtoServer"
FILES:${PN}-servermanager-dbg += "${bindir}/.debug/RialtoServerManagerSim"
FILES:${PN}-servermanager-lib-dbg += "${libdir}/.debug/libRialtoServerManager.so*"

REQUIRED_DISTRO_FEATURES = "enable_rialto"

#Needed for Kirkstone packagegroup error
DEBIAN_NOAUTONAME_${PN} = "1"
DEBIAN_NOAUTONAME_${PN}-dev = "1"
DEBIAN_NOAUTONAME_${PN}-client-dev = "1"
DEBIAN_NOAUTONAME_${PN}-server-dev = "1"
DEBIAN_NOAUTONAME_${PN}-servermanager-dev = "1"
DEBIAN_NOAUTONAME_${PN}-servermanager-lib-dev = "1"
DEBIAN_NOAUTONAME_${PN}-dbg = "1"
DEBIAN_NOAUTONAME_${PN}-client = "1" 
DEBIAN_NOAUTONAME_${PN}-server = "1"
DEBIAN_NOAUTONAME_${PN}-servermanager-lib = "1"
DEBIAN_NOAUTONAME_${PN}-servermanager = "1"


DEPENDS:append = " jsoncpp"

RIALTO_EXTRA_ENV_VARIABLES ?= ""

RIALTO_ENV_VARIABLES:append = '\
\"XDG_RUNTIME_DIR=/tmp\", \
\"GST_REGISTRY=/tmp/rialto-server-gstreamer-cache.bin\", \
\"WESTEROS_SINK_USE_ESSRMGR=1\"\
${@get_extra_env_variables(d)}'

EXTRA_OECMAKE:append = ' \
-DRIALTO_ENABLE_CONFIG_FILE=1 \
-DRIALTO_CONFIG_FILE_DIR=/etc \
-DRIALTO_CONFIG_OVERRIDES_FILE_DIR=/opt/persistent \
-DSTARTUP_TIMEOUT_MS=4000 \
-DNUM_OF_PRELOADED_SERVERS=1 \
-DENVIRONMENT_VARIABLES="${RIALTO_ENV_VARIABLES}"'

FILES:${PN}-servermanager-lib += "/etc/rialto-config.json"

def get_extra_env_variables(d):
    rialto_extra_env_variables = (d.getVar('RIALTO_EXTRA_ENV_VARIABLES') or '').strip()

    if rialto_extra_env_variables:
        rialto_extra_env_variables = ', ' + rialto_extra_env_variables

    return rialto_extra_env_variables
