# bh-lab iOS / iPad build (AUv3 app extension + container app).
#
# Configure with the Xcode generator and an iOS sysroot, e.g.:
#   cmake -S ios -B build-ios-device -G Xcode \
#     -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_SYSTEM_PROCESSOR=arm64 \
#     -DCMAKE_OSX_SYSROOT=iphoneos -DCMAKE_OSX_DEPLOYMENT_TARGET=16.4 \
#     -DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM=<TEAM_ID>
#
# Must run on a machine with full Xcode (the iOS SDKs are not in the
# command-line tools package).

cmake_minimum_required(VERSION 3.29)
project(bh-lab-ios VERSION 0.1.0 LANGUAGES C CXX OBJCXX Swift)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/..")

# The shared core, with no plugin format and no CLAP dependency: the AUv3
# extension talks to it directly through bhl_core.h.
add_library(bh-lab-impl STATIC
        ${ROOT_DIR}/src/chord_engine.cpp
        ${ROOT_DIR}/src/bhl_core.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compat/bhl_gui_stub.mm)
target_include_directories(bh-lab-impl PUBLIC ${ROOT_DIR}/src)

# ---------------------------------------------------------------------------
# The AUv3 extension (.appex)
# ---------------------------------------------------------------------------
#
# CMake's MACOSX_BUNDLE is macOS-only, so the extension is built as a dylib and
# its .appex is assembled by hand below (binary + Info.plist), the way Xcode would
# lay it out. Code signing is left to the Xcode build settings / a codesign pass.

add_library(bh-lab-appex MODULE
        auv3/BhLabAUv3.mm
        ui/BhLabViewController.mm
        ui/BhLabUIView.mm)
# The iOS sources use ARC (__weak in the render blocks); the rest of the project
# is compiled without it.
set_source_files_properties(auv3/BhLabAUv3.mm ui/BhLabViewController.mm ui/BhLabUIView.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
target_link_libraries(bh-lab-appex PRIVATE bh-lab-impl)
target_include_directories(bh-lab-appex PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/auv3
        ${CMAKE_CURRENT_SOURCE_DIR}/ui)
target_link_libraries(bh-lab-appex PRIVATE
        "-framework AudioToolbox"
        "-framework AVFoundation"
        "-framework CoreAudioKit"
        "-framework CoreGraphics"
        "-framework CoreMIDI"
        "-framework UIKit")
set_target_properties(bh-lab-appex PROPERTIES
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.mayreh.bhlab.host.appex"
        # The extension is code-signed with the same profile family as the app.
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
        XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION ${PROJECT_VERSION}
        XCODE_ATTRIBUTE_MARKETING_VERSION ${PROJECT_VERSION}
)

# Assemble <build>/bh-lab.appex/Contents/{MacOS/bh-lab,Info.plist}.
add_custom_command(TARGET bh-lab-appex POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
                ${CMAKE_BINARY_DIR}/bh-lab.appex/Contents/MacOS
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:bh-lab-appex>
                ${CMAKE_BINARY_DIR}/bh-lab.appex/Contents/MacOS/bh-lab
        COMMAND ${CMAKE_COMMAND} -E copy
                ${CMAKE_CURRENT_SOURCE_DIR}/Info.appex.plist
                ${CMAKE_BINARY_DIR}/bh-lab.appex/Contents/Info.plist
        COMMENT "Assembling bh-lab.appex"
)

# ---------------------------------------------------------------------------
# Container app (required carrier for the appex; also the first thing
# installed on the iPad so the AU registers)
# ---------------------------------------------------------------------------

add_executable(bh-lab-host host/HostApp.swift)
set_target_properties(bh-lab-host PROPERTIES
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.mayreh.bhlab.host"
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
        XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION ${PROJECT_VERSION}
        XCODE_ATTRIBUTE_MARKETING_VERSION ${PROJECT_VERSION}
)

# Assemble <build>/bh-lab.app/Contents/{MacOS/bh-lab-host,Info.plist,PlugIns/bh-lab.appex}.
add_custom_command(TARGET bh-lab-host POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
                ${CMAKE_BINARY_DIR}/bh-lab.app/Contents/PlugIns
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:bh-lab-host>
                ${CMAKE_BINARY_DIR}/bh-lab.app/Contents/MacOS/bh-lab-host
        COMMAND ${CMAKE_COMMAND} -E copy
                ${CMAKE_CURRENT_SOURCE_DIR}/Info.app.plist
                ${CMAKE_BINARY_DIR}/bh-lab.app/Contents/Info.plist
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${CMAKE_BINARY_DIR}/bh-lab.appex
                ${CMAKE_BINARY_DIR}/bh-lab.app/Contents/PlugIns/bh-lab.appex
        COMMENT "Assembling bh-lab.app with the embedded bh-lab.appex"
)
# The app embeds the extension, so the extension must be built first.
add_dependencies(bh-lab-host bh-lab-appex)
