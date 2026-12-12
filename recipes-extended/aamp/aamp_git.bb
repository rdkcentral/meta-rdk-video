SUMMARY = "RDK AAMP component"
SECTION = "console/utils"
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=97dd37dbf35103376811825b038fc32b"

PV = "3.12.0"
PR = "r0"

SRCREV_FORMAT = "aamp"
SRCREV_aamp ?= "50c5a45c5dfd9ce5b619874fe24733b8ef1215b8"

# Support to build from a different branch by overriding both AAMP_BRANCH and SRCREV_aamp to specific branch and revision.
AAMP_BRANCH ?= "develop"
CMF_GITHUB_BRANCH = "branch=${AAMP_BRANCH}"

DEPENDS += "curl libdash libxml2 cjson readline ${@bb.utils.contains('DISTRO_FEATURES', 'build_external_player_interface', 'player-interface', '', d)} ${@bb.utils.contains('DISTRO_FEATURES', 'webkitbrowser-plugin', '${WPEWEBKIT}', '', d)} ${@bb.utils.contains('DISTRO_FEATURES', 'subtec', 'closedcaption-hal-headers virtual/vendor-dvb virtual/vendor-closedcaption-hal', '', d)} ${@bb.utils.contains('DISTRO_FEATURES', 'enable_rialto', 'dobby rialto', '', d)}"

RDEPENDS:${PN} += "${@bb.utils.contains('DISTRO_FEATURES', 'build_external_player_interface', 'player-interface', '', d)} ${@bb.utils.contains('DISTRO_FEATURES', 'subtec', 'packagegroup-subttxrend-app', '', d)}"

inherit pkgconfig
inherit cmake

# dump_syms is used to generate Breakpad .so.sym files for the debug symbols artifact
DEPENDS += "breakpad-native"

NO_RECOMMENDATIONS = "1"

PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"

# AAMP Widget Configuration
AAMP_WIDGET_ID = "2843fd32-2107-4ecb-bc9d-c5dde74d1482"
AAMP_WIDGET_URL = "https://artifacts.appmanager.sky.com/e3176c18-7c7b-41c6-bab6-2fa071c8a04b"

# Multiple sources in SRC_URI - both AAMP source and AAMP widget
SRC_URI = "${CMF_GITHUB_ROOT}/aamp;${CMF_GITHUB_SRC_URI_SUFFIX};name=aamp \
           ${AAMP_WIDGET_URL}/${AAMP_WIDGET_ID}.wgt;name=aampwidget;downloadfilename=${AAMP_WIDGET_ID}.wgt \
          "
BB_STRICT_CHECKSUM = "0"

S = "${WORKDIR}/git"

require aamp-common.inc
require aamp-artifacts-version.inc

EXTRA_OECMAKE += " -DCMAKE_WPEWEBKIT_WATERMARK_JSBINDINGS=1 "

#Ethan log is implemented by Dobby hence enabling it.
PACKAGES = "${PN} ${PN}-dev ${PN}-dbg"

FILES:${PN} += "${libdir}/lib*.so"
FILES:${PN} += "${libdir}/aamp-cli"
FILES:${PN} += "${libdir}/aamp/lib*.so"
FILES:${PN} +="${libdir}/gstreamer-1.0/lib*.so"
FILES:${PN}-dbg +="${libdir}/gstreamer-1.0/.debug/*"

# Add AAMP widget files to package
FILES:${PN} += "/var/sky/packages/${AAMP_WIDGET_ID}.wgt"

INSANE_SKIP:${PN} = "dev-so"

#required for specific products but for now distro is available only for UK 
CXXFLAGS:append = "${@bb.utils.contains('DISTRO_FEATURES', 'RDKE_REGION_UK', ' -DENABLE_USE_SINGLE_PIPELINE=1', '', d)}"
CXXFLAGS:append = "${@bb.utils.contains('DISTRO_FEATURES', 'RDKE_REGION_IT', ' -DENABLE_USE_SINGLE_PIPELINE=1', '', d)}"
CXXFLAGS:append = "${@bb.utils.contains('DISTRO_FEATURES', 'RDKE_REGION_DE', ' -DENABLE_USE_SINGLE_PIPELINE=1', '', d)}"
CXXFLAGS:append = "${@bb.utils.contains('DISTRO_FEATURES', 'RDKE_REGION_AU', ' -DENABLE_USE_SINGLE_PIPELINE=1', '', d)}"

# Enable PTS restamp feature
CXXFLAGS:append = "${@bb.utils.contains('DISTRO_FEATURES', 'RDKE_REGION_UK', ' -DENABLE_PTS_RESTAMP=1', '', d)}"
CXXFLAGS:append = "${@bb.utils.contains('DISTRO_FEATURES', 'RDKE_REGION_IT', ' -DENABLE_PTS_RESTAMP=1', '', d)}"
CXXFLAGS:append = "${@bb.utils.contains('DISTRO_FEATURES', 'RDKE_REGION_DE', ' -DENABLE_PTS_RESTAMP=1', '', d)}"
CXXFLAGS:append = "${@bb.utils.contains('DISTRO_FEATURES', 'RDKE_REGION_AU', ' -DENABLE_PTS_RESTAMP=1', '', d)}"

INCLUDE_DIRS = " \
    -I=${includedir}/rdk/halif/ds-hal \
    "

do_install:append() {
    echo "Installing aamp-cli..."
    install -m755 ${B}/aamp-cli ${D}${libdir}

    # remove the static library if it is installed, 
    # CMakelist in aamp code installing static lib below line should avoid build error 
    rm -f ${D}${libdir}/libtsb.a

 # Install AAMP Widget (additional functionality - enhances AAMP)
    echo "DEBUG: Installing AAMP widget ${AAMP_WIDGET_ID}"
    echo "DEBUG: Looking for widget file in WORKDIR: ${WORKDIR}"
    
    # Create widget installation directory
    install -d ${D}/var/sky/packages
    
    # Install the downloaded widget file
    if [ -f ${WORKDIR}/${AAMP_WIDGET_ID}.wgt ]; then
        echo "DEBUG: Found widget file, installing to /var/sky/packages"
        install -m 0644 ${WORKDIR}/${AAMP_WIDGET_ID}.wgt ${D}/var/sky/packages/
        echo "AAMP widget ${AAMP_WIDGET_ID} installed successfully"
    else
        echo "DEBUG: Widget file not found at ${WORKDIR}/${AAMP_WIDGET_ID}.wgt"
        echo "DEBUG: Available files in WORKDIR:"
        ls -la ${WORKDIR}/ || echo "DEBUG: Cannot list WORKDIR"
        echo "WARNING: AAMP widget not found - continuing with AAMP installation"
    fi

}

# Directory for deploying artifacts
DEPLOY_DIR_WGT = "${DEPLOY_DIR}/widgets"
ARTIFACT_FILES_DIR = "${WORKDIR}/artifact-files"
ARTIFACT_DIR = "${WORKDIR}/artifacts"
ARTIFACT_NAME = "AAMP_${AAMP_ARTIFACTS_VERSION}.tgz"

# Directory to store debug symbols for artifacts
DEBUG_ARTIFACT_FILES_DIR = "${WORKDIR}/debug-artifact-files"
DEBUG_ARTIFACT_DIR = "${WORKDIR}/debug-artifacts"
DEBUG_ARTIFACT_NAME = "AAMP_${AAMP_ARTIFACTS_VERSION}_debug-symbols.tgz"

# Generate Breakpad symbol files (<lib>.so.sym) for every .so found under $1 into $2
generate_breakpad_symbols() {
    for lib in $(find "$1" -type f -name "*.so"); do
        bbnote "Dumping symbols from $lib"
        dump_syms "$lib" > "$2/$(basename $lib).sym" \
            || bbfatal "dump_syms failed for $lib"
    done
}

do_create_artifacts[cleandirs] = "${ARTIFACT_FILES_DIR} ${ARTIFACT_DIR} ${DEBUG_ARTIFACT_FILES_DIR} ${DEBUG_ARTIFACT_DIR}"
do_create_artifacts[vardepsexclude] += "DATETIME"

do_create_artifacts() {
    echo "Creating artifacts for ${PLATFORM_PATH} [MACHINE=${MACHINE}]"

    # Create all required directories
    mkdir -p ${ARTIFACT_FILES_DIR}/${libdir}
    mkdir -p ${ARTIFACT_FILES_DIR}/${libdir}/gstreamer-1.0

    # List what's in the install directory to help with debugging
    echo "Listing files installed by this recipe:"
    ls -la ${D}${libdir}/

    # Check if gstreamer-1.0 directory exists and list its contents
    if [ -d "${D}${libdir}/gstreamer-1.0" ]; then
        echo "Listing gstreamer-1.0 files:"
        ls -la ${D}${libdir}/gstreamer-1.0/
    fi

    # Create artifacts.info file with build information
    ARTIFACT_INFO_FILE="${ARTIFACT_FILES_DIR}/artifacts.info"
    echo "Generating ${ARTIFACT_INFO_FILE}"
    touch "${ARTIFACT_INFO_FILE}"
    echo "DATE=${DATETIME}" > ${ARTIFACT_INFO_FILE}
    echo "OS_TYPE=${OS_TYPE}" >> ${ARTIFACT_INFO_FILE}
    echo "PLATFORM=${PLATFORM_PATH}" >> ${ARTIFACT_INFO_FILE}
    echo "RDK_BRANCH=${PROJECT_BRANCH}" >> ${ARTIFACT_INFO_FILE}
    echo "WIDGET_VERSION_PREFIX=${WIDGET_VERSION_PREFIX}" >> ${ARTIFACT_INFO_FILE}
    echo "YOCTO_VERSION=${@get_yocto_code(d)}" >> ${ARTIFACT_INFO_FILE}
    echo "AAMP_BRANCH=${PV}" >> ${ARTIFACT_INFO_FILE}

    # Get the actual Git commit hash instead of AUTOREV
    if [ -d "${S}/.git" ]; then
        ACTUAL_REVISION=$(cd ${S} && git rev-parse HEAD)
        echo "AAMP_SRC_REV=$ACTUAL_REVISION" >> ${ARTIFACT_INFO_FILE}
    else
        echo "AAMP_SRC_REV=${SRCREV_aamp} (from recipe)" >> ${ARTIFACT_INFO_FILE}
    fi

    # Copy binaries from the recipe's install directory with verbose output and error handling
    echo "Copying .so files from ${D}${libdir}/ to ${ARTIFACT_FILES_DIR}/${libdir}/"
    cp -Lv ${D}${libdir}/*.so ${ARTIFACT_FILES_DIR}/${libdir}/ 2>/dev/null || echo "No .so files in ${D}${libdir}/"

    if [ -d "${D}${libdir}/gstreamer-1.0" ]; then
        echo "Copying .so files from ${D}${libdir}/gstreamer-1.0/ to ${ARTIFACT_FILES_DIR}/${libdir}/gstreamer-1.0/"
        cp -Lv ${D}${libdir}/gstreamer-1.0/*.so ${ARTIFACT_FILES_DIR}/${libdir}/gstreamer-1.0/ 2>/dev/null || echo "No .so files in ${D}${libdir}/gstreamer-1.0/"
    fi

    # Must run before stripping, dump_syms needs the unstripped binaries
    generate_breakpad_symbols ${ARTIFACT_FILES_DIR} ${DEBUG_ARTIFACT_FILES_DIR}

    if find "${DEBUG_ARTIFACT_FILES_DIR}" -type f -name "*.sym" -print -quit | grep -q .; then
        tar -czf "${DEBUG_ARTIFACT_DIR}/${DEBUG_ARTIFACT_NAME}" \
            -C "${DEBUG_ARTIFACT_FILES_DIR}" .
    else
        echo "No AAMP .so files found; skipping debug symbols archive"
    fi

    # Strip all binaries in the artifact-files directory
    echo "Stripping binaries in artifact-files directory..."
    find ${ARTIFACT_FILES_DIR} -type f -name "*.so" | xargs ${STRIP} --strip-all 2>/dev/null || true

    echo "Artifact files structure:"
    find ${ARTIFACT_FILES_DIR} -type f | sort

    # Package into ARTIFACT_NAME
    echo "Packaging artifacts into ${ARTIFACT_DIR}/${ARTIFACT_NAME}"
    tar -cvzf ${ARTIFACT_DIR}/${ARTIFACT_NAME} -C ${ARTIFACT_FILES_DIR} .
}

do_deploy_artifacts() {
    if [ -f ${ARTIFACT_DIR}/${ARTIFACT_NAME} ]; then
        mkdir -p ${DEPLOY_DIR_IMAGE}/AAMP_artifacts
        cp -v ${ARTIFACT_DIR}/${ARTIFACT_NAME} ${DEPLOY_DIR_IMAGE}/AAMP_artifacts/

        mkdir -p ${DEPLOY_DIR_WGT}/AAMP_artifacts
        cp -v ${ARTIFACT_DIR}/${ARTIFACT_NAME} ${DEPLOY_DIR_WGT}/AAMP_artifacts/
        echo "Copied ${ARTIFACT_DIR}/${ARTIFACT_NAME} to ${DEPLOY_DIR_WGT}/AAMP_artifacts"
    else
        echo "Artifact not present! Skipping this operation [MACHINE=${MACHINE}]."
    fi
}

do_deploy_debug_artifacts() {
    if [ -f "${DEBUG_ARTIFACT_DIR}/${DEBUG_ARTIFACT_NAME}" ]; then
        mkdir -p "${DEPLOY_DIR_IMAGE}/AAMP_debug_symbols"
        cp -v "${DEBUG_ARTIFACT_DIR}/${DEBUG_ARTIFACT_NAME}" \
            "${DEPLOY_DIR_IMAGE}/AAMP_debug_symbols/"

        mkdir -p "${DEPLOY_DIR_WGT}/AAMP_debug_symbols"
        cp -v "${DEBUG_ARTIFACT_DIR}/${DEBUG_ARTIFACT_NAME}" \
            "${DEPLOY_DIR_WGT}/AAMP_debug_symbols/"
    else
        echo "Debug-symbol artifact not present! Skipping this operation"
    fi
}

addtask do_create_artifacts after do_install before do_package
addtask do_deploy_debug_artifacts after do_create_artifacts before do_package
addtask do_deploy_artifacts after do_create_artifacts before do_package
