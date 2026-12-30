#!/usr/bin/env bash
set -euo pipefail

engine="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
: "${ANDROID_NDK_HOME:?Set the Android NDK directory}"
: "${NOPEN_SCRIPT:?Set the pinned NopenScript checkout directory}"
: "${FREETYPE_SOURCE:?Set the pinned FreeType checkout directory}"
build="${BUILD_DIR:-$engine/build/android}"
mkdir -p "$build/source"
build="$(cd "$build" && pwd)"
cat > "$build/source/CMakeLists.txt" <<'CMAKE'
cmake_minimum_required(VERSION 3.22)
project(VerifyNopenUIAndroid LANGUAGES C)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(NOPEN_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
add_subdirectory("${NOPEN_SCRIPT}/Runtime" runtime)
add_subdirectory("${FREETYPE_SOURCE}" freetype)
add_subdirectory("${ENGINE_SOURCE}/android" nopenui)
add_library(nopenui_probe SHARED probe.c)
target_link_libraries(nopenui_probe PRIVATE nopenui_android)
target_link_options(nopenui_probe PRIVATE "-Wl,-z,max-page-size=16384")
CMAKE
cat > "$build/source/probe.c" <<'C'
#include "nopenui/android.h"

VkResult nopenui_android_probe(nui_document *document, ANativeWindow *window,
                               uint32_t width, uint32_t height)
{
    nui_android *renderer = NULL;
    VkResult result = nui_android_create(document, "/system/fonts/Roboto-Regular.ttf", &renderer);
    if (result == VK_SUCCESS) {
        result = nui_android_surface(renderer, window, width, height, 1);
        nui_android_destroy(renderer);
    }
    return result;
}
C
for abi in arm64-v8a x86_64; do
    cmake -S "$build/source" -B "$build/$abi" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$abi" -DANDROID_PLATFORM=26 -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON \
        -DENGINE_SOURCE="$engine" -DNOPEN_SCRIPT="$NOPEN_SCRIPT" -DFREETYPE_SOURCE="$FREETYPE_SOURCE"
    cmake --build "$build/$abi" --target nopenui_probe
    printf 'PASS Android Vulkan NopenUI linkage (%s)\n' "$abi"
done
