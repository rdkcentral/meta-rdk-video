SUMMARY = “This recipe compiles and installs hdmicec component.”
SECTION = “console/utils”

LICENSE = “Apache-2.0”
LIC_FILES_CHKSUM = “file://LICENSE;md5=175792518e4ac015ab6696d16c4f607e”

PV = “1.0.12_Test”
PV:vdevice_x86-64-mw = “1.0.11.1_Test”
PR = “r0”
PACKAGE_ARCH = “${MIDDLEWARE_ARCH}”

SRCREV_hdmicec = “0648caab0fee5d2ad22b7d51284f2aeaa8671c64”
SRCREV_hdmicec:vdevice_x86-64-mw = “0648caab0fee5d2ad22b7d51284f2aeaa8671c64"
SRC_URI = “${CMF_GITHUB_ROOT}/hdmicec;${CMF_GITHUB_SRC_URI_SUFFIX};name=hdmicec”
SRCREV_FORMAT = “hdmicec”

DEPENDS = “glib-2.0 dbus iarmbus devicesettings devicesettings-hal-headers hdmicecheader virtual/vendor-hdmicec-hal iarmmgrs-hal-headers telemetry”
DEPENDS:remove:vdevice_x86-64-mw = “devicesettings devicesettings-hal-headers iarmmgrs-hal-headers”

RDEPENDS:${PN} = “ devicesettings telemetry”
RDEPENDS:${PN}:remove:vdevice_x86-64-mw = “devicesettings”

DEPENDS += “safec-common-wrapper”
----------------------------------------------------------------------------
AIDL support (all builds).
libRCEC always contains both the AIDL and the legacy (RdkV) HAL backends and
picks one at runtime, so the AIDL interface library and libbinder must be
loadable even on images that use the legacy path. rdk-halif-aidl-mw and
libbinderrdk install them outside the default loader search path, so an RPATH
is embedded. factoryImpl/AidlServiceUtility.cpp also needs libsystemd (sd-bus).
HALIF_AIDL_RUNTIME_LIBDIR = “${libdir}/mw/rdk-halif-aidl”
BINDER_RUNTIME_LIBDIR = “${prefix}/mw/lib/binder”
HALIF_AIDL_STAGING_LIBDIR = “${STAGING_LIBDIR}/mw/rdk-halif-aidl”
BINDER_STAGING_LIBDIR = “${STAGING_DIR_HOST}${BINDER_RUNTIME_LIBDIR}”

DEPENDS += “rdk-halif-aidl-mw libbinderrdk systemd”
RDEPENDS:${PN} += “rdk-halif-aidl-mw-hdmicec rdk-halif-aidl-mw-common libbinderrdk”

HDMICEC_AIDL_INCLUDES = “ 
-I${STAGING_INCDIR}/mw/hdmicec/0.1.0.0/include 
-I${STAGING_INCDIR}/mw/common/0.2.0.0/include 
-I${STAGING_INCDIR}/mw/include 
-I${STAGING_INCDIR}/android 
-I${STAGING_INCDIR}/rdk/halif/ds-hal 
“
factoryImpl/HDMICecAidlHAL.cpp includes dsDisplay.h; on vdevice it is provided by
vdevice-noop because devicesettings-hal-headers is removed there.
DEPENDS:append:vdevice_x86-64-mw = “ vdevice-noop”
CFLAGS:append = “ ${HDMICEC_AIDL_INCLUDES}”
CXXFLAGS:append = “ ${HDMICEC_AIDL_INCLUDES}”
--disable-new-dtags emits DT_RPATH (not DT_RUNPATH) so the search path also
applies to libhdmicec-cpp’s own dependency on libbinder/libutils.
LDFLAGS:append = “ 
-L${BINDER_STAGING_LIBDIR} -L${HALIF_AIDL_STAGING_LIBDIR} 
-Wl,-rpath-link,${BINDER_STAGING_LIBDIR} 
-Wl,--disable-new-dtags 
-Wl,-rpath,${HALIF_AIDL_RUNTIME_LIBDIR}:${BINDER_RUNTIME_LIBDIR} 
“
----------------------------------------------------------------------------
ASNEEDED = “”
ALLOW_EMPTY:${PN} = “1"

S = “${WORKDIR}/git”

DEPENDS:append = “ ${@bb.utils.contains(‘DISTRO_FEATURES’, ‘safec’, ' safec’, “ “, d)}”

inherit systemd autotools pkgconfig coverity breakpad-logmapper syslog-ng-config-gen logrotate_config
#SYSLOG-NG_FILTER = “cec”
#SYSLOG-NG_SERVICE_cec = “cecdaemon.service cecdevmgr.service”
#SYSLOG-NG_DESTINATION_cec = “cec_log.txt”
#SYSLOG-NG_LOGRATE_cec = “medium”

LOGROTATE_NAME=“cec”
LOGROTATE_LOGNAME_cec=“cec_log.txt”
#HDD_ENABLE
LOGROTATE_SIZE_cec=“5242880"
LOGROTATE_ROTATION_cec=“1”
#HDD_DISABLE
LOGROTATE_SIZE_MEM_cec=“128000"
LOGROTATE_ROTATION_MEM_cec=“1"

CFLAGS:append = “ ${@bb.utils.contains(‘DISTRO_FEATURES’, ‘safec’,  ' pkg-config --cflags libsafec’, ‘-fPIC’, d)}”

CXXFLAGS:append = “ ${@bb.utils.contains(‘DISTRO_FEATURES’, ‘safec’,  ' pkg-config --cflags libsafec’, ‘-fPIC’, d)}”

LDFLAGS:append = “ ${@bb.utils.contains(‘DISTRO_FEATURES’, ‘safec’, ' pkg-config --libs libsafec’, ‘’, d)}”
CFLAGS:append = “ ${@bb.utils.contains(‘DISTRO_FEATURES’, ‘safec’, ‘’, ' -DSAFEC_DUMMY_API’, d)}”
CXXFLAGS:append = “ ${@bb.utils.contains(‘DISTRO_FEATURES’, ‘safec’, ‘’, ' -DSAFEC_DUMMY_API’, d)}”

INCLUDE_DIRS = “ 
-I=${includedir}/rdk/halif/ds-hal 
“

do_install:append() {
install -d ${D}${includedir}/rdk/hdmicec
install -d ${D}${includedir}/ccec/drivers
install -m 0644 ${S}/ccec/drivers/include/ccec/drivers/iarmbus/CecIARMBusMgr.h ${D}${includedir}/ccec/drivers
install -d ${D}${systemd_unitdir}/system
install -m 0644 ${S}/cecdaemon.service ${D}${systemd_unitdir}/system
install -m 0644 ${S}/cecdevmgr.service ${D}${systemd_unitdir}/system
install -d ${D}${base_libdir}/rdk
}

do_configure:append() {
for header in 
hdmicec/0.1.0.0/include/com/rdk/hal/hdmicec/IHdmiCec.h 
common/0.2.0.0/include; do
if [ ! -e “${STAGING_INCDIR}/mw/${header}” ]; then
bbfatal “Unable to locate staged AIDL header ${STAGING_INCDIR}/mw/${header}”
fi
done
if [ ! -e “${STAGING_INCDIR}/rdk/halif/ds-hal/dsDisplay.h” ]; then
bbfatal “Unable to locate dsDisplay.h under ${STAGING_INCDIR}/rdk/halif/ds-hal”
fi
if [ ! -e “${HALIF_AIDL_STAGING_LIBDIR}/libhdmicec-cpp.so” ]; then
bbfatal “Unable to locate staged libhdmicec-cpp.so under ${HALIF_AIDL_STAGING_LIBDIR}”
fi
for library in libbinder.so libutils.so; do
if [ ! -e “${BINDER_STAGING_LIBDIR}/${library}” ]; then
bbfatal “Unable to locate staged ${library} under ${BINDER_STAGING_LIBDIR}”
fi
done

# ccec/src/Makefile.am links neither the AIDL/binder libraries nor libsystemd,
# so patch the generated Makefile to:
#  1. link the AIDL hdmicec interface library into libRCEC.so
#  2. add -lbinder etc. so android::BBinder/android::BpBinder typeinfo is resolved
#     at runtime from libbinder.so
#  3. add -lsystemd for the sd-bus calls in factoryImpl/AidlServiceUtility.cpp
sed -i \
  "s|^libRCEC_la_LIBADD = .*|libRCEC_la_LIBADD = -lhdmicec-cpp \${top_builddir}/osal/src/libRCECOSHal.la|" \
  ${B}/ccec/src/Makefile

sed -i \
  's|^libRCEC_la_LDFLAGS = -lpthread|libRCEC_la_LDFLAGS = -lpthread -lbinder -lutils -llog -lbase -lsystemd|' \
  ${B}/ccec/src/Makefile

if ! grep -q "^libRCEC_la_LDFLAGS = .*-lsystemd" ${B}/ccec/src/Makefile; then
    bbfatal "Failed to patch libRCEC_la_LDFLAGS in ${B}/ccec/src/Makefile"
fi

}

do_install:append() {
rcec=$(ls ${D}${libdir}/libRCEC.so.* 2>/dev/null | head -n 1)
if [ -n “${rcec}” ] && ! ${OBJDUMP} -p “${rcec}” | grep -q “RPATH.*${HALIF_AIDL_RUNTIME_LIBDIR}“; then
bbfatal “RPATH ${HALIF_AIDL_RUNTIME_LIBDIR} missing from ${rcec}; libRCEC will fail to load on target”
fi
}
entservices-hdmicecsource still looks for the legacy HAL soname.
On x86 we only build libRCEC/libRCECOSHal, so provide a compatibility symlink.
do_install:append:vdevice_x86-64-mw() {
if [ -e “${D}${libdir}/libRCEC.so” ] && [ ! -e “${D}${libdir}/libRCECHal.so” ]; then
ln -sf libRCEC.so ${D}${libdir}/libRCECHal.so
fi
}

FILES:${PN}:append:vdevice_x86-64-mw = “ ${libdir}/libRCECHal.so”

#SYSTEMD_SERVICE:${PN} = “cecdaemon.service”
#SYSTEMD_SERVICE:${PN} = “cecdevmgr.service”
#FILES:${PN} += “${systemd_unitdir}/system/cecdaemon.service”
#FILES:${PN} += “${systemd_unitdir}/system/cecdevmgr.service”
Breakpad processname and logfile mapping
#BREAKPAD_LOGMAPPER_PROCLIST = “CecDaemonMain”
#BREAKPAD_LOGMAPPER_LOGLIST = “cec_log.txt”
