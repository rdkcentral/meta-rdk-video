SUMMARY = "Rialto reference player: C++ player library, CLI debugging front-end and JavaScriptCore binding"
DESCRIPTION = "Playback library over the public Rialto client API (IControl, IMediaPipeline) with an \
AAMP-compatible JavaScript binding for the WPE WebProcess. The CLI runs the same library outside a browser \
for debugging and for the negative API suite. The binding is built only with PACKAGECONFIG js-binding."
LICENSE = "CLOSED"

PACKAGECONFIG ??= "js-binding web-extension"
# Build the JavaScriptCore binding for the WebProcess. Adds WPE WebKit to the build dependencies.
# The WPE sysroot has no javascriptcoregtk pkg-config file; JavaScriptCore comes from wpe-webkit-1.1.pc.
# PACKAGECONFIG[js-binding] = "-DREFERENCE_PLAYER_BUILD_JS_BINDING=ON -DREFERENCE_PLAYER_JSC_PKG=wpe-webkit-1.1,-DREFERENCE_PLAYER_BUILD_JS_BINDING=OFF,wpe-webkit,pkgconfig-native,"
PACKAGECONFIG[js-binding] = "-DREFERENCE_PLAYER_BUILD_JS_BINDING=ON -DREFERENCE_PLAYER_JSC_PKG=wpe-webkit-1.1,-DREFERENCE_PLAYER_BUILD_JS_BINDING=OFF,wpe-webkit pkgconfig-native"
# WPE web extension that loads the js-binding into the WebProcess. Needs js-binding. Installed in ${libdir},
# which WPE does not scan: an app loads it only by naming it in rdk.config browserExtensions.
PACKAGECONFIG[web-extension] = "-DREFERENCE_PLAYER_BUILD_WEB_EXTENSION=ON,-DREFERENCE_PLAYER_BUILD_WEB_EXTENSION=OFF,wpe-webkit pkgconfig-native"

SRC_URI = "git://github.com/rdkcentral/rialto.git;protocol=https;branch=feature/RDKEMW-26073-refplayer-webextn;subpath=tests/refplayer;destsuffix=refplayer"
SRCREV = "${AUTOREV}"
S = "${WORKDIR}/refplayer"

# Pulls in the Rialto client headers (${includedir}/rialto) and libRialtoClient.
DEPENDS = "rialto"

inherit cmake features_check
PACKAGE_ARCH = "${MIDDLEWARE_ARCH}"

# Rialto is only built when this distro feature is enabled.
REQUIRED_DISTRO_FEATURES = "enable_rialto"

# Point the project at the Rialto client staged in the sysroot and force the real
# (non-mock) contract path so the tools actually link against libRialtoClient.
EXTRA_OECMAKE = " \
    -DREFERENCE_PLAYER_USE_MOCKS=OFF \
    -DREFERENCE_PLAYER_BUILD_TESTS=OFF \
    -DRIALTO_INCLUDE_DIR=${STAGING_INCDIR}/rialto \
    -DRIALTO_CLIENT_LIB=${STAGING_LIBDIR}/libRialtoClient.so \
"

# These unversioned .so files are runtime libraries, not development symlinks.
SOLIBS = ".so"
FILES_SOLIBSDEV = ""

FILES:${PN} = "${bindir}/rialto_reference_player ${libdir}/libRialtoRefPlayer.so"

# The JavaScript binding is a separate package so the CLI image does not carry it.
# The package is empty unless PACKAGECONFIG js-binding is set.
PACKAGES =+ "${PN}-jsbindings"
ALLOW_EMPTY:${PN}-jsbindings = "1"
FILES:${PN}-jsbindings = "${libdir}/libRialtoPlayerJSBindings.so"
RDEPENDS:${PN}-jsbindings = "${PN}"

# The web extension is installed in ${libdir}, which WPE does not scan, so it loads only for apps that name it
# in rdk.config browserExtensions. The package is empty unless PACKAGECONFIG web-extension is set.
PACKAGES =+ "${PN}-webextension"
ALLOW_EMPTY:${PN}-webextension = "1"
FILES:${PN}-webextension = "${libdir}/libRialtoPlayerWebExtension.so"
RDEPENDS:${PN}-webextension = "${PN}-jsbindings"
