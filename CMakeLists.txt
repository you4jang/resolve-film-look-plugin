# KeeKee Resolver Film Look (based on Speak) — CMake build for Windows (MSVC).
# macOS/Linux use plugin/Makefile.
#
#   cmake -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
#   cmake --build build --config Release
#
# Produces build/Release/KeeKeeResolverFilmLook.ofx (OpenCL render path).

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
