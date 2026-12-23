SUMMARY = "Device Automation Bus Adapter plugin"
LICENSE  = "Apache-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=175792518e4ac015ab6696d16c4f607e"

inherit pkgconfig cmake features_check

REQUIRED_DISTRO_FEATURES = "enable-dabadapter"
PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"

DEPENDS  = "paho-mqtt-c curl boost fmt libevdev"
DEPENDS += "wpeframework wpeframework-tools-native entservices-apis networkmanager-plugin"
RDEPENDS:${PN} = "mosquitto"

PR = "r0"
PV = "0.1.0"

SRCREV = "f186aea7d87c5b021452ca6d4975d3ed3e00ce59"
SRC_URI = "${CMF_GITHUB_ROOT}/entservices-dabadapter;${CMF_GITHUB_SRC_URI_SUFFIX}"

PACKAGECONFIG ?= ""
PACKAGECONFIG[tests] = "-DBUILD_TESTS=ON,-DBUILD_TESTS=OFF,googletest"

S = "${WORKDIR}/git"

FILES_SOLIBSDEV = ""
FILES:${PN} += "${libdir}/wpeframework/plugins/*.so ${libdir}/*.so ${datadir}/WPEFramework/*"

INSANE_SKIP:${PN} += "libdir staticdev dev-so"
INSANE_SKIP:${PN}-dbg += "libdir"
