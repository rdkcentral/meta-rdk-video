SUMMARY = "RDK-AT Bridge"

DESCRIPTION = "This component installs a hook into atk through which it\
detects the DOM events and provides the ARIA information to TTS"

LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=175792518e4ac015ab6696d16c4f607e"

PV = "1.2.1"
PR = "r0"
#Don't change SRCREV to PV since it will affect webkit bolt package build
SRCREV = "5f0e4d9a5f5cf2b70ec552d5f22e1547d3142b4c"
SRC_URI = "${CMF_GITHUB_ROOT}/rdkat;${CMF_GITHUB_SRC_URI_SUFFIX}"

PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"

DEPENDS += "atk tts"
RDEPENDS:${PN} += "tts"

S = "${WORKDIR}/git"

EXTRA_OEMAKE += "SYSROOT_INCLUDES_DIR=${STAGING_INCDIR}"
EXTRA_OEMAKE += "SYSROOT_LIBS_DIR=${STAGING_LIBDIR}"

do_compile () {
    oe_runmake -C ${S} -f Makefile.atk
}

do_install () {
    export INSTALL_PATH=${D}
    oe_runmake -C ${S} -f Makefile.atk install
}

INSANE_SKIP:${PN} = "dev-so"
FILES_SOLIBSDEV = ""
FILES:${PN} += "${libdir}/*.so"

INSANE_SKIP:${PN} += "ldflags"
