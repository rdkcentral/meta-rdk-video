cmake_minimum_required(VERSION 3.10)

project(tts_provider_xfinityos)

set(PROVIDER_NAME tts_provider_xfinityos)

#
# Dependencies
#
find_package(PkgConfig REQUIRED)

pkg_check_modules(
    WPEFRAMEWORK_PLUGINS
    REQUIRED
    WPEFrameworkPlugins
)

pkg_check_modules(
    WPEFRAMEWORK_SECURITYUTIL
    WPEFrameworkSecurityUtil
)

pkg_check_modules(
    CURL
    REQUIRED
    libcurl
)

pkg_check_modules(
    GSTREAMER
    REQUIRED
    gstreamer-1.0
)

pkg_check_modules(
    GSTREAMER_APP
    REQUIRED
    gstreamer-app-1.0
)

#
# Security Token Support
#
if(NOT WPEFRAMEWORK_SECURITYUTIL_FOUND)
    add_definitions(-DSECURITY_TOKEN_ENABLED=0)
endif()

#
# Provider Library
#
add_library(${PROVIDER_NAME} SHARED

    src/XfinityOSProvider.cpp
    src/HttpAudioSource.cpp
    src/ProviderFactory.cpp

    src/RFCURLObserver.cpp
    src/NetworkStatusObserver.cpp
    src/SatToken.cpp
    src/Logger.cpp
    src/FallbackAudioDownloader.cpp
)

set_target_properties(${PROVIDER_NAME}
    PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED YES
)

target_include_directories(${PROVIDER_NAME}
    PRIVATE

        ${CMAKE_CURRENT_SOURCE_DIR}/include

        ${WPEFRAMEWORK_PLUGINS_INCLUDE_DIRS}
        ${WPEFRAMEWORK_SECURITYUTIL_INCLUDE_DIRS}

        ${CURL_INCLUDE_DIRS}

        ${GSTREAMER_INCLUDE_DIRS}
        ${GSTREAMER_APP_INCLUDE_DIRS}
)

target_link_libraries(${PROVIDER_NAME}
    PRIVATE

        ${WPEFRAMEWORK_PLUGINS_LIBRARIES}

        ${WPEFRAMEWORK_SECURITYUTIL_LIBRARIES}

        ${CURL_LIBRARIES}

        -lpthread

        -lrfcapi
)

target_compile_options(${PROVIDER_NAME}
    PRIVATE
        -Wall
        -Wextra
)

if(FALSE)
#
# Standalone Provider Test App
#
add_executable(
    test_provider

    test/test_provider.cpp
)

set_target_properties(test_provider
    PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED YES
)

target_include_directories(test_provider
    PRIVATE

        ${CMAKE_CURRENT_SOURCE_DIR}/include

        ${WPEFRAMEWORK_PLUGINS_INCLUDE_DIRS}

        ${GSTREAMER_INCLUDE_DIRS}
        ${GSTREAMER_APP_INCLUDE_DIRS}
)

target_link_libraries(test_provider
    PRIVATE

        ${PROVIDER_NAME}

        ${GSTREAMER_LIBRARIES}
        ${GSTREAMER_APP_LIBRARIES}

        ${CURL_LIBRARIES}

        systemaudioplatform

        -ldl
        -lpthread
)

target_compile_options(test_provider
    PRIVATE
        -Wall
        -Wextra
)

endif()
#
# Install
#
install(
    TARGETS ${PROVIDER_NAME}
    LIBRARY DESTINATION lib
)

if(FALSE)
install(
    TARGETS test_provider
    RUNTIME DESTINATION bin
)
endif()

install(
    FILES
        include/ITTSProvider.h
    DESTINATION
        include
)


#
# Summary
#
message(STATUS "")
message(STATUS "============================================================")
message(STATUS "Provider Name : ${PROVIDER_NAME}")
message(STATUS "WPE Plugins   : ${WPEFRAMEWORK_PLUGINS_FOUND}")
message(STATUS "Security Util : ${WPEFRAMEWORK_SECURITYUTIL_FOUND}")
message(STATUS "Curl          : ${CURL_FOUND}")
message(STATUS "GStreamer     : ${GSTREAMER_FOUND}")
message(STATUS "============================================================")
message(STATUS "")
