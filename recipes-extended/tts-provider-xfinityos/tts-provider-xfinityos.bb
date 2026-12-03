SUMMARY = "XfinityOS TTS Provider Library"
DESCRIPTION = "Provider based Text To Speech implementation and standalone validation application"
LICENSE = "CLOSED"

inherit cmake pkgconfig

SRC_URI = "file://tts_provider_xfinityos"

S = "${WORKDIR}/tts_provider_xfinityos"

PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"

DEPENDS += " \
    wpeframework \
    curl \
    gstreamer1.0 \
    gstreamer1.0-plugins-base \
    wpeframework-clientlibraries \
"

# PACKAGES += "${PN}-test"
FILES_SOLIBSDEV = ""

FILES:${PN} += " \
    ${libdir}/libtts_provider_xfinityos.so \
"

FILES:${PN}-dev += " \
    ${includedir}/ITTSProvider.h \
"

# FILES:${PN}-test += " \
#     ${bindir}/test_provider \
# "

INSANE_SKIP:${PN} += "dev-so"
INSANE_SKIP:${PN}-dev += "dev-elf"

EXTRA_OECMAKE += " \
    -DCMAKE_BUILD_TYPE=Release \
"
