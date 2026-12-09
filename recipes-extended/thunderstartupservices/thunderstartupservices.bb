SUMMARY = "Thunder from systemd Initialiser Service"
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${WORKDIR}/git/LICENSE;md5=86d3f3a95c324c9479bd8986968f4327"

FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

PV = "2.0.3"
PR = "r1"
PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"

DEPENDS = "systemd"

SRCREV = "4db10b7b1138a98b1eaa550d5c614ff9d5839f27"
SRC_URI = "${CMF_GITHUB_ROOT}/thunder-startup-services;${CMF_GITHUB_SRC_URI_SUFFIX};name=thunderstartupservices \
    file://0001-Add-EyilGateway-startup-unit.patch \
    ${@bb.utils.contains('DISTRO_FEATURES', 'RDKE_PLATFORM_TV', 'file://0002-displaysettings-tv-deps.patch', '', d)} \
"
S = "${WORKDIR}/git/systemd/system"

THUNDER_STARTUP_SERVICES:append = "\
    wpeframework-account.service \
    wpeframework-avinput.service \
    wpeframework-backupmanager.service \
    wpeframework-bluetooth.service \
    wpeframework-cryptography.service \
    wpeframework-deviceinfo.service \
    wpeframework-displayinfo.service \
    wpeframework-displaysettings.service \
    wpeframework-frontpanel.service \
    wpeframework-hdcpprofile.service \
    wpeframework-maintenancemanager.service \
    wpeframework-monitor.service \
    wpeframework-migration.service \
    ${@bb.utils.contains('DISTRO_FEATURES', 'RDKE_PLATFORM_TV', 'wpeframework-motiondetection.service', '', d)} \
    wpeframework-network.service \
    wpeframework-ocdm.service \
    wpeframework-persistentstore.service \
    wpeframework-playerinfo.service \
    wpeframework-sharedstorage.service \
    wpeframework-system.service \
    wpeframework-systemaudioplayer.service \
    wpeframework-audiooutput.service \
    wpeframework-systemmode.service \
    ${@bb.utils.contains('DISTRO_FEATURES', 'rdkshell',' wpeframework-rdkshell.service', '', d)} \
    wpeframework-remotecontrol.service \
    wpeframework-telemetry.service \
    wpeframework-texttospeech.service \
    wpeframework-voicecontrol.service \
    wpeframework-wifi.service \
    wpeframework-xcast.service \
    wpeframework-usersettings.service \
    wpeframework-usbdevice.service \
    wpeframework-usbmassstorage.service \
    wpeframework-firmwareupdate.service \
    wpeframework-powermanager.service \
    wpeframework-networkmanager.service \
    wpeframework-ocicontainer.service \
    ${@bb.utils.contains('DISTRO_FEATURES', 'rdkwindowmanager',' wpeframework-rdkwindowmanager.service', '', d)} \
    wpeframework-lifecyclemanager.service \
    wpeframework-runtimemanager.service \
    wpeframework-appstoragemanager.service \
    wpeframework-packagemanager.service \
    wpeframework-appmanager.service \
    wpeframework-appgateway.service \
    wpeframework-appnotifications.service \
    wpeframework-appgatewaycommon.service \
    wpeframework-appactions.service \
    wpeframework-downloadmanager.service \
    wpeframework-preinstallmanager.service \
    wpeframework-telemetrymetrics.service \
    wpeframework-victimselector.service \
    wpeframework-devicediagnostics.service \
    wpeframework-tools.service \
    wpeframework-devicesettings.service \
    ${@bb.utils.contains('DISTRO_FEATURES', 'enable_resourcemonitor', ' wpeframework-resourcemonitor.service', '', d)} \
    "

# Install these services, but allow activation failure without failing the target.
# Eyil starts with Thunder independently of the selected application manager.
THUNDER_OPTIONAL_STARTUP_SERVICES ?= "wpeframework-eyilgateway.service"

CONTROL_FILES = "\
    wpeframework-services.path \
    wpeframework-services.target \
    "

do_install() {
    install -d ${D}${systemd_system_unitdir}

    for y in ${CONTROL_FILES}; do
        install -m 0644 ${S}/${y} ${D}${systemd_system_unitdir}
        install -d ${D}${sysconfdir}/systemd/system/multi-user.target.wants
        ln -sf ${systemd_system_unitdir}/${y} ${D}${sysconfdir}/systemd/system/multi-user.target.wants/${y}
    done

    for x in ${THUNDER_STARTUP_SERVICES} ${THUNDER_OPTIONAL_STARTUP_SERVICES}; do
        install -m 0644 ${S}/${x} ${D}${systemd_system_unitdir}
        install -d ${D}${sysconfdir}/systemd/system/${x}.requires
        ln -sf ${systemd_system_unitdir}/wpeframework.service ${D}${sysconfdir}/systemd/system/${x}.requires/wpeframework.service
    done

    for x in ${THUNDER_STARTUP_SERVICES}; do
        echo "Requires=${x}" >> "${D}${systemd_system_unitdir}/wpeframework-services.target"
    done

    for x in ${THUNDER_OPTIONAL_STARTUP_SERVICES}; do
        echo "Wants=${x}" >> "${D}${systemd_system_unitdir}/wpeframework-services.target"
    done
}

do_install:append() {
    SERVICE_DIR="${D}${systemd_system_unitdir}"

    SERVICE="${SERVICE_DIR}/wpeframework-displaysettings.service"

    if [ -f "$SERVICE" ]; then
        # Insert the line before [Service], only if not already present
        if ! grep -q "^ConditionPathExists=/tmp/wpeframeworkstarted" "$SERVICE"; then
            sed -i '/^\[Service\]/i ConditionPathExists=/tmp/wpeframeworkstarted' "$SERVICE"
        fi
    fi

    # IPControl service to add securemount dependencies
    IP_SERVICE="${SERVICE_DIR}/wpeframework-ipcontrol.service"
    if [ -f "$IP_SERVICE" ]; then
        # Append securemount.service to the existing After= line
        sed -i '/^After=/ s/$/ securemount.service/' "$IP_SERVICE"

        # Add RequiresMountsFor=/opt/secure immediately after the After= line
        sed -i '/^After=/a RequiresMountsFor=/opt/secure' "$IP_SERVICE"
    fi


    # Ensure all services are in proper Unix LF format
    find "$SERVICE_DIR" -type f -name "*.service" -exec sed -i 's/\r$//' {} +

    for x in ${THUNDER_STARTUP_SERVICES} ${THUNDER_OPTIONAL_STARTUP_SERVICES}; do
        SERVICE_FILE="${SERVICE_DIR}/${x}"

        # --- Normalize Description ---
        # Converts: "Description=WPEFramework SystemMode Initialiser"
        # To:      "Description=WPE SystemMode"
        sed -i 's/^Description=WPEFramework \(.*\) Initialiser$/Description=WPE \1/' "$SERVICE_FILE"
    done
}

FILES:${PN} += "${systemd_system_unitdir} ${sysconfdir}/systemd/system"
