cmake_minimum_required(VERSION 3.22)
project(NopenUIAndroid LANGUAGES C)

if(NOT ANDROID OR NOT TARGET nopen_runtime)
    message(FATAL_ERROR "Add NopenUI Android after the Android nopen_runtime target")
endif()
if(NOT TARGET freetype)
    message(FATAL_ERROR "Add the FreeType target before NopenUI Android")
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(GLSLANG_VALIDATOR glslangValidator REQUIRED)
find_library(ANDROID_NATIVE_LIBRARY android REQUIRED)
find_library(ANDROID_VULKAN_LIBRARY vulkan REQUIRED)
get_target_property(runtime_source nopen_runtime SOURCE_DIR)
set(engine "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(ui "${engine}/ui")
set(generated "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${generated}")
file(GLOB icon_sources CONFIGURE_DEPENDS "${ui}/assets/icons/*.svg")

add_custom_command(OUTPUT "${generated}/icon_geometry.h"
    COMMAND Python3::Interpreter "${ui}/assets/compile_icons.py"
            "${ui}/assets/icons" "${ui}/include/nopenui/icon.h" "${generated}/icon_geometry.h"
    DEPENDS "${ui}/assets/compile_icons.py" "${ui}/include/nopenui/icon.h" ${icon_sources}
    VERBATIM)
add_custom_command(OUTPUT "${generated}/document_manifest.h"
    COMMAND Python3::Interpreter "${ui}/src/manifest.py" "${generated}"
    DEPENDS "${ui}/src/manifest.py" "${ui}/src/nopen.ui-v2.sha256"
    VERBATIM)

function(compile_shader output source)
    add_custom_command(OUTPUT "${generated}/${output}.spv"
        COMMAND "${GLSLANG_VALIDATOR}" -V --target-env vulkan1.0 ${ARGN}
                "${ui}/shaders/${source}" -o "${generated}/${output}.spv"
        DEPENDS "${ui}/shaders/${source}"
        VERBATIM)
endfunction()
compile_shader(vert ui.vert)
compile_shader(frag ui.frag)
compile_shader(shape-vert shape.vert)
compile_shader(shape-frag shape.frag)
compile_shader(glass-frag shape.frag -DNUI_GLASS=1)
set(shaders)
foreach(shader vert frag shape-vert shape-frag glass-frag)
    list(APPEND shaders "${generated}/${shader}.spv")
endforeach()
add_custom_command(OUTPUT "${generated}/ui_shaders.h"
    COMMAND Python3::Interpreter "${ui}/shaders/embed.py" "${generated}/ui_shaders.h" ${shaders}
    DEPENDS "${ui}/shaders/embed.py" ${shaders}
    VERBATIM)

add_library(nopenui_android STATIC
    surface.c "${engine}/examples/preview/canvas.c"
    "${ui}/src/ui.c" "${ui}/src/layout.c" "${ui}/src/input.c" "${ui}/src/modern.c"
    "${ui}/src/crimson.c" "${ui}/src/icon.c" "${ui}/src/document.c" "${ui}/src/vulkan.c"
    "${generated}/icon_geometry.h" "${generated}/document_manifest.h" "${generated}/ui_shaders.h")
set_target_properties(nopenui_android PROPERTIES POSITION_INDEPENDENT_CODE ON C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_compile_definitions(nopenui_android PUBLIC VK_USE_PLATFORM_ANDROID_KHR PRIVATE _POSIX_C_SOURCE=200809L)
target_compile_options(nopenui_android PRIVATE -Wall -Wextra -Werror)
target_include_directories(nopenui_android PUBLIC "${ui}/include"
    PRIVATE "${ui}/src" "${engine}/examples/preview" "${generated}" "${runtime_source}/src")
target_link_libraries(nopenui_android PUBLIC nopen_runtime freetype
    "${ANDROID_NATIVE_LIBRARY}" "${ANDROID_VULKAN_LIBRARY}" m)
