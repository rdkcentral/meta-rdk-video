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

CRX_FILE:arm:hard = "cobalt_evergreen_7.20.2_arm-hardfp_sbversion-18_release_compressed.crx"
DBG_FILE:arm:hard = "libcobalt_7.20.2_unstripped_arm-hardfp_sbversion-18_release_72d28b9adf0e45a01009ca2b1dacf07edecccf9d.tar.gz"
CRX_FILE_SHA256SUM:arm:hard = "62256a99c5314c108e837346eb4e7f9c6e1c48c45d372f4c7d823bdc032c0f11"
DBG_FILE_SHA256SUM:arm:hard = "e1ec3d49d738ee58b1c9421fdf3b603a915166437e2f397605a83c467f35eadf"

CRX_FILE:arm:hard:cobalt-qa = "cobalt_evergreen_7.20.2_arm-hardfp_sbversion-18_qa_compressed.crx"
DBG_FILE:arm:hard:cobalt-qa = "libcobalt_7.20.2_unstripped_arm-hardfp_sbversion-18_qa_1eccde152dd2b463088849f8b42e02024a194c81.tar.gz"
CRX_FILE_SHA256SUM:arm:hard:cobalt-qa = "400d4e7af7998cb8277198a119f6e8326d9a493c97e216cbe7f6a6e918023101"
DBG_FILE_SHA256SUM:arm:hard:cobalt-qa = "22626d9d90063477690a5f1256296a844fa34a8e3348aa493f19e13d4f7d0dcf"

CRX_FILE:aarch64 = "cobalt_evergreen_7.20.2_arm64_sbversion-18_release_compressed.crx"
DBG_FILE:aarch64 = "libcobalt_7.20.2_unstripped_arm64_sbversion-18_release_1372b3cfa0b7cfcfddacd3c95b20f8ffd828923e.tar.gz"
CRX_FILE_SHA256SUM:aarch64 = "e171bcf991f98461d6efdbd8f592f4ba2b21344685ee4ee3501647ccb1162f7b"
DBG_FILE_SHA256SUM:aarch64 = "96d39a375afa8a4b0a0fa3e65373a6fb5aca40e940cdd070e0d687581706f097"

CRX_FILE:aarch64:cobalt-qa = "cobalt_evergreen_7.20.2_arm64_sbversion-18_qa_compressed.crx"
DBG_FILE:aarch64:cobalt-qa = "libcobalt_7.20.2_unstripped_arm64_sbversion-18_qa_607db16333b7c5726fd1b0fb6245ba9e9ea3b40b.tar.gz"
CRX_FILE_SHA256SUM:aarch64:cobalt-qa = "c7593334b6ba02d7291038da8460d3e5f539157d46a05143e427f10815041c21"
DBG_FILE_SHA256SUM:aarch64:cobalt-qa = "464cd46c09d6d1c5f2a6961740169cdcaee31e5ce204f25607c622f920e280be"

CRX_FILE:x86-64 = "cobalt_evergreen_7.20.2_x64_sbversion-18_release_compressed.crx"
DBG_FILE:x86-64 = "libcobalt_7.20.2_unstripped_x64_sbversion-18_release_959f569211a1da5b249fd27ad26308d5946e9ced.tar.gz"
CRX_FILE_SHA256SUM:x86-64 = "6991d47a441c788a56c53458ac9dd4b07f0eac1d58cfa3f6bae78bd72a3f105d"
DBG_FILE_SHA256SUM:x86-64 = "9374cc6435409aa9da66daa788050fe0726bf6171de2871116e78a17d5bf9812"

CRX_FILE:x86-64:cobalt-qa = "cobalt_evergreen_7.20.2_x64_sbversion-18_qa_compressed.crx"
DBG_FILE:x86-64:cobalt-qa = "libcobalt_7.20.2_unstripped_x64_sbversion-18_qa_8d9ce0f9fd11052005c2e8f1163fcc62be957257.tar.gz"
CRX_FILE_SHA256SUM:x86-64:cobalt-qa = "01c20d41fcc4842390c41847128cf72f834ecc74d8a58964f778ef44c70215a1"
DBG_FILE_SHA256SUM:x86-64:cobalt-qa = "06ce9436762dcba946cf29637bb0d31d2a40a8bcaab1f04702f90707a29a6f82"

PV = "7.20.2"
YT_BASE_URI = "https://github.com/youtube/cobalt/releases/download/27.lts.20"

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
