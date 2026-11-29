# KeeKee Resolver Film Look (based on Speak) — CMake build for Windows (MSVC).
# macOS/Linux use plugin/Makefile.
#
#   cmake -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
#   cmake --build build --config Release
#
# Produces build/Release/KeeKeeResolverFilmLook.ofx (OpenCL render path) and a
# ready bundle, build/KeeKeeResolverFilmLook.ofx.bundle, with the binary in
# Contents/Win64 and the baked stock tables in Contents/Resources/{stocks,prints}
# (the plugin reads them from there at render time).

cmake_minimum_required(VERSION 3.20)
project(KeeKeeResolverFilmLook LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenCL REQUIRED)

set(SUPPORT ofx/Support/Library)
add_library(KeeKeeResolverFilmLook MODULE
    plugin/SpeakOfxMain.cpp
    plugin/SpeakPlugin.cpp
    plugin/SpeakOpenCLKernel.cpp
    ${SUPPORT}/ofxsCore.cpp
    ${SUPPORT}/ofxsImageEffect.cpp
    ${SUPPORT}/ofxsInteract.cpp
    ${SUPPORT}/ofxsLog.cpp
    ${SUPPORT}/ofxsMultiThread.cpp
    ${SUPPORT}/ofxsParams.cpp
    ${SUPPORT}/ofxsProperty.cpp
    ${SUPPORT}/ofxsPropertyValidation.cpp
)

target_include_directories(KeeKeeResolverFilmLook PRIVATE plugin ofx/include ofx/Support/include)
target_link_libraries(KeeKeeResolverFilmLook PRIVATE OpenCL::OpenCL)
set_target_properties(KeeKeeResolverFilmLook PROPERTIES PREFIX "" SUFFIX ".ofx")

if (MSVC)
    target_compile_definitions(KeeKeeResolverFilmLook PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_compile_options(KeeKeeResolverFilmLook PRIVATE /O2 /EHsc)
endif()

set(KEEKEE_BUNDLE_CONTENTS ${CMAKE_BINARY_DIR}/KeeKeeResolverFilmLook.ofx.bundle/Contents)
add_custom_command(TARGET KeeKeeResolverFilmLook POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${KEEKEE_BUNDLE_CONTENTS}/Win64
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:KeeKeeResolverFilmLook> ${KEEKEE_BUNDLE_CONTENTS}/Win64/
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/plugin/Info.plist ${KEEKEE_BUNDLE_CONTENTS}/
    COMMAND ${CMAKE_COMMAND} -E remove_directory ${KEEKEE_BUNDLE_CONTENTS}/Resources
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/stocks ${KEEKEE_BUNDLE_CONTENTS}/Resources/stocks
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/prints ${KEEKEE_BUNDLE_CONTENTS}/Resources/prints
    COMMENT "Assembling KeeKeeResolverFilmLook.ofx.bundle with the stock tables")
