SUMMARY = "Subtec subtitle components"
LICENSE = "Apache-2.0 & MIT & BSD-3-Clause"
LIC_FILES_CHKSUM = "file://LICENSE;md5=626bbc2ac7625da5b97fcb8a24bd88b3"

PV = "1.13.0+git${SRCPV}"
PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"

SRC_URI = " \
    ${CMF_GITHUB_ROOT}/subtec-app;protocol=${CMF_GITHUB_PROTOCOL};branch=subtec-app-superbuild \
"
SRCREV = "9ed5404b7ff2f1f85e32c8724bab1edba145d7e4"
S = "${WORKDIR}/git"

# External dependencies used by the selected components.
DEPENDS = " \
    rdk-logger websocketpp boost \
    glib-2.0-native glib-2.0 jansson \
    wayland wayland-protocols wayland-native \
    freetype fontconfig libxkbcommon harfbuzz libpng virtual/egl \
    libxml2 zlib westeros-simpleshell \
"

# Build all components by default. Products can select a subset.
SUBTEC_COMPONENTS ?= "all"
SUBTEC_BUILD_RDK_REFERENCE ?= "ON"
SUBTEC_WITH_OPENGL ?= "ON"
SUBTEC_WITH_WESTEROS ?= "OFF"
SUBTEC_INSTALL_APP_CONFIG ?= "OFF"

CXXFLAGS:append:kirkstone = " -fpermissive"
CXXFLAGS:append = "${@bb.utils.contains('DISTRO_FEATURES', 'upstream_wayland_egl', ' -DUSE_UPSTREAM_WAYLAND', '', d)}"

SUBTEC_APP_ENABLED := "${@'1' if d.getVar('SUBTEC_COMPONENTS').strip() == 'all' or 'subttxrend-app' in d.getVar('SUBTEC_COMPONENTS').replace(',', ' ').replace(';', ' ').split() else '0'}"

EXTRA_OECMAKE += " \
    -DSUBTEC_COMPONENTS='${SUBTEC_COMPONENTS}' \
    -DSUBTEC_BUILD_RDK_REFERENCE=${SUBTEC_BUILD_RDK_REFERENCE} \
    -DSUBTEC_WITH_OPENGL=${SUBTEC_WITH_OPENGL} \
    -DSUBTEC_WITH_WESTEROS=${SUBTEC_WITH_WESTEROS} \
    -DSUBTEC_INSTALL_APP_CONFIG=${SUBTEC_INSTALL_APP_CONFIG} \
"

inherit pkgconfig cmake coverity systemd syslog-ng-config-gen

# Provide component names for build dependencies. Runtime aliases are below.
PROVIDES += " \
    dvbsubdecoder ttxdecoder subttxrend-app subttxrend-cc \
    subttxrend-common subttxrend-ctrl subttxrend-dbus \
    subttxrend-dvbsub subttxrend-gfx subttxrend-protocol \
    subttxrend-scte subttxrend-socksrc subttxrend-ttml \
    subttxrend-ttxt subttxrend-webvtt \
"

# Add the app package only when subttxrend-app is selected.
PACKAGES =+ "${@'subttxrend-app' if d.getVar('SUBTEC_APP_ENABLED') == '1' else ''}"
OVERRIDES .= "${@':subtecapp_app' if d.getVar('SUBTEC_APP_ENABLED') == '1' else ''}"

FILES:subttxrend-app = " \
    ${bindir}/subttxrend-app \
    ${sysconfdir}/subttxrend/config.ini \
    ${systemd_system_unitdir}/subttxrend-app.service \
    ${bindir}/wait-for-subttxrend-socket.sh \
    ${sysconfdir}/syslog-ng/* \
"

FILESEXTRAPATHS:prepend := "${THISDIR}/files:"
SRC_URI:append:subtecapp_app = " file://config.ini"

# Install the app service whenever subttxrend-app is selected.
SRC_URI:append:subtecapp_app = " \
    file://subttxrend-app.service \
    file://wait-for-subttxrend-socket.sh \
"

do_install:append:subtecapp_app() {
    install -d ${D}${sysconfdir}/tmpfiles.d ${D}${sysconfdir}/subttxrend
    install -m 0644 ${WORKDIR}/config.ini ${D}${sysconfdir}/subttxrend/config.ini
    install -D -m 0644 ${WORKDIR}/subttxrend-app.service ${D}${systemd_system_unitdir}/subttxrend-app.service
    install -D -m 0755 ${WORKDIR}/wait-for-subttxrend-socket.sh ${D}${bindir}/wait-for-subttxrend-socket.sh
}

SYSTEMD_SERVICE:subttxrend-app = "subttxrend-app.service"
SYSTEMD_PACKAGES = "${@'subttxrend-app' if d.getVar('SUBTEC_APP_ENABLED') == '1' else ''}"
SYSTEMD_AUTO_ENABLE = "disable"
SYSTEMD_AUTO_ENABLE:subttxrend-app = "enable"

SYSLOG-NG_FILTER:subtecapp_app = "subttxrend-app"
SYSLOG-NG_SERVICE:subttxrend-app = "subttxrend-app.service"
SYSLOG-NG_DESTINATION:subttxrend-app = "subttxrend-app.log"
SYSLOG-NG_LOGRATE:subttxrend-app = "very-high"

RDEPENDS:libsubttxrend-gfx0 += "wayland cpc-fonts"
INSANE_SKIP:libsubttxrend-gfx0 += "file-rdeps"

RPROVIDES:libsubttxrend-common0 += "subttxrend-common"
RPROVIDES:libsubttxrend-ctrl0 += "subttxrend-ctrl"
RPROVIDES:libsubttxrend-dbus0 += "subttxrend-dbus"
RPROVIDES:libsubttxrend-dvbsub0 += "subttxrend-dvbsub"
RPROVIDES:libsubttxrend-gfx0 += "subttxrend-gfx"
RPROVIDES:libsubttxrend-protocol0 += "subttxrend-protocol"
RPROVIDES:libsubttxrend-scte0 += "subttxrend-scte"
RPROVIDES:libsubttxrend-socksrc0 += "subttxrend-socksrc"
RPROVIDES:libsubttxrend-ttml0 += "subttxrend-ttml"
RPROVIDES:libsubttxrend-ttxt0 += "subttxrend-ttxt"
RPROVIDES:libsubttxrend-webvtt0 += "subttxrend-webvtt"
RPROVIDES:libdvbsubdecoder0 += "dvbsubdecoder"
RPROVIDES:libttxdecoder0 += "ttxdecoder"
