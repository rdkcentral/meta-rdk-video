SUMMARY = "Evergreen Cobalt Core library."
HOMEPAGE = "https://cobalt.dev"

LICENSE = "BSD-3-Clause"
# See https://github.com/youtube/cobalt/blob/master/LICENSE for governing license.
# This license has been stored locally as COBALT_LICENSE
LIC_FILES_CHKSUM = "file://../COBALT_LICENSE;md5=0fca02217a5d49a14dfe2d11837bb34d"

inherit features_check
REQUIRED_DISTRO_FEATURES = "cobalt-27"

FILESEXTRAPATHS:prepend := "${THISDIR}/evergreen:"
DEPENDS += "unzip-native breakpad-native"
OVERRIDES:append = ":${TARGET_FPU}:${@bb.utils.filter('DISTRO_FEATURES', 'cobalt-qa', d)}"

PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"

CRX_FILE:arm:hard = "cobalt_evergreen_7.30.2_arm-hardfp_sbversion-18_release_compressed.crx"
DBG_FILE:arm:hard = "libcobalt_7.30.2_unstripped_arm-hardfp_sbversion-18_release_a64c8b9c1f2c534ff5d4dc9999f5f4e8a8056192.tar.gz"
CRX_FILE_SHA256SUM:arm:hard = "9228a4d4e16493e259889961239a716e46bea3616d048cf0cf30adb0a9120319"
DBG_FILE_SHA256SUM:arm:hard = "dcba65b420d5811edf4f2dc71d88e038b1808b661f21c90d51401ae1b44f7fdb"

CRX_FILE:arm:hard:cobalt-qa = "cobalt_evergreen_7.30.2_arm-hardfp_sbversion-18_qa_compressed.crx"
DBG_FILE:arm:hard:cobalt-qa = "libcobalt_7.30.2_unstripped_arm-hardfp_sbversion-18_qa_f6fcc7bed047acc38758b75fac517574cda37341.tar.gz"
CRX_FILE_SHA256SUM:arm:hard:cobalt-qa = "2b0a146e69bb71c9ccfdc09fd1dfcef7af7a65908dbd8ce4f4b809034cd4ae7c"
DBG_FILE_SHA256SUM:arm:hard:cobalt-qa = "7e2c5c0fd0eed5d27a5319ee9cabeb01ec506c3cc7c92088409b9af1f230b6e0"

CRX_FILE:aarch64 = "cobalt_evergreen_7.30.2_arm64_sbversion-18_release_compressed.crx"
DBG_FILE:aarch64 = "libcobalt_7.30.2_unstripped_arm64_sbversion-18_release_eba80cda834a12ec0d40da757b6a468094bf32f2.tar.gz"
CRX_FILE_SHA256SUM:aarch64 = "8de605e110afc7cafe54e2fa07bd95c5f02334a5e349625f7b23b23b46df81ec"
DBG_FILE_SHA256SUM:aarch64 = "77558f9984a7ac9de8c0292e17743fdd5c44f38d7fcfb977a0f6e58ed62443d0"

CRX_FILE:aarch64:cobalt-qa = "cobalt_evergreen_7.30.2_arm64_sbversion-18_qa_compressed.crx"
DBG_FILE:aarch64:cobalt-qa = "libcobalt_7.30.2_unstripped_arm64_sbversion-18_qa_2c60763cb24f90ceaa6072f42a1d1cb51b1da756.tar.gz"
CRX_FILE_SHA256SUM:aarch64:cobalt-qa = "9f84cd0e8467b918a0c28af0b2dc070bc07205b1a81399fdf5c8b8f7722478da"
DBG_FILE_SHA256SUM:aarch64:cobalt-qa = "4a1400f8d132bb019cb5d4d4aa755eade0d46f724f6cc273b9d3b53bee1e6a77"

CRX_FILE:x86-64 = "cobalt_evergreen_7.30.2_x64_sbversion-18_release_compressed.crx"
DBG_FILE:x86-64 = "libcobalt_7.30.2_unstripped_x64_sbversion-18_release_586bd676c09b9bc875c674814f95a38e19dbcc78.tar.gz"
CRX_FILE_SHA256SUM:x86-64 = "c15049fffdb143b1513c2324b503eff53ce5fb4ddbdd68fcc596163f37b85f44"
DBG_FILE_SHA256SUM:x86-64 = "932b6214c938add0d9457ee88757bf6e054f2710708d7f47cae6cde8715e5c2d"

CRX_FILE:x86-64:cobalt-qa = "cobalt_evergreen_7.30.2_x64_sbversion-18_qa_compressed.crx"
DBG_FILE:x86-64:cobalt-qa = "libcobalt_7.30.2_unstripped_x64_sbversion-18_qa_6d6106441f999563ea776ff6042ce4f36142037f.tar.gz"
CRX_FILE_SHA256SUM:x86-64:cobalt-qa = "5a977722a05d42dc342dc94e9caa7fc6ffcf655e5794a550833ba467b2d57b99"
DBG_FILE_SHA256SUM:x86-64:cobalt-qa = "68001c796ee6a9dbc145d7694e4945adfe74540ec7531837cff00e7a7c07e132"

PV = "7.30.2"
YT_BASE_URI = "https://github.com/youtube/cobalt/releases/download/27.lts.30"

SRC_URI  = "${YT_BASE_URI}/${CRX_FILE};name=cobalt"
SRC_URI += "${YT_BASE_URI}/${DBG_FILE};name=cobalt_debug;subdir=debug_syms"
SRC_URI += "file://COBALT_LICENSE"
SRC_URI[cobalt.sha256sum] = "${CRX_FILE_SHA256SUM}"
SRC_URI[cobalt_debug.sha256sum] = "${DBG_FILE_SHA256SUM}"

COBALT_APP_DIR = "/content/data/app/cobalt"

inherit breakpad-wrapper
breakpad_package_preprocess () {
    machine_dir="${@d.getVar('MACHINE', True)}"

    binary="$(readlink -m "${D}${datadir}${COBALT_APP_DIR}/lib/.debug/libcobalt.so")"
    bbnote "Dumping symbols from $binary -> ${TMPDIR}/deploy/breakpad_symbols/$machine_dir/libcobalt.lz4.sym"

    mkdir -p ${TMPDIR}/deploy/breakpad_symbols/$machine_dir
    dump_syms -n libcobalt.lz4 "${binary}" > "${TMPDIR}/deploy/breakpad_symbols/$machine_dir/libcobalt.lz4.sym" || echo "dump_syms finished with errorlevel $?"
}

do_patch[noexec] = "1"
do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_preunpack_cleanup() {
    bbnote "cleanup debug syms"
    rm -rf ${WORKDIR}/debug_syms
}
addtask preunpack_cleanup after do_fetch before do_unpack

do_install() {
    install -d "${D}${datadir}${COBALT_APP_DIR}"

    err_code=0

    set +e
    unzip -q -o -d "${D}${datadir}${COBALT_APP_DIR}" "${WORKDIR}/${CRX_FILE}" || err_code=$?
    set -e

    case $err_code in
     0) bbnote "All good";;
     1) bbwarn "Ignore unzip warnings";;
     *) bbfatal "Unzip failed, exit code: $err_code"
    esac

    install -d "${D}${datadir}${COBALT_APP_DIR}/lib/.debug"
    install -m 0755 ${WORKDIR}/debug_syms/libcobalt.so ${D}${datadir}${COBALT_APP_DIR}/lib/.debug
}

FILES:${PN}  = "${datadir}${COBALT_APP_DIR}/content/*"
FILES:${PN} += "${datadir}${COBALT_APP_DIR}/manifest.json"
FILES:${PN} += "${datadir}${COBALT_APP_DIR}/lib/libcobalt.lz4"
FILES:${PN}-dbg += "${datadir}${COBALT_APP_DIR}/lib/.debug/libcobalt.so"
FILES_SOLIBSDEV = ""

INSANE_SKIP:${PN} += "dev-so "
INSANE_SKIP:${PN}-dbg += "dev-so libdir "

PROVIDES = "virtual/cobalt-evergreen"
RPROVIDES:${PN} = "virtual/cobalt-evergreen"
