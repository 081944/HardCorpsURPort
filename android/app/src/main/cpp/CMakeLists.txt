cmake_minimum_required(VERSION 3.25)
project(hcu_android LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
set(REXGLUE_ANDROID_DIR "${REPO_ROOT}/third_party/rexglue-android-arm64" CACHE PATH "Android SDK")
set(GENERATED_DIR "${REPO_ROOT}/generated/android")
set(CMAKE_MAP_IMPORTED_CONFIG_DEBUG RelWithDebInfo Release "")
set(CMAKE_MAP_IMPORTED_CONFIG_RELEASE RelWithDebInfo Release "")
list(PREPEND CMAKE_PREFIX_PATH "${REXGLUE_ANDROID_DIR}")
list(APPEND CMAKE_FIND_ROOT_PATH "${REXGLUE_ANDROID_DIR}")
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
find_package(rexglue 0.10.0 REQUIRED CONFIG)
add_subdirectory("${REPO_ROOT}/third_party/libadrenotools" "${CMAKE_CURRENT_BINARY_DIR}/adrenotools")
include("${GENERATED_DIR}/sources.cmake")
set(HCU_ANDROID_MARCH "armv8.2-a+lse+rcpc+dotprod+fp16+i8mm+bf16" CACHE STRING "ARM64 ISA")
set(HCU_RECOMP_OBJECT_DIR "" CACHE PATH "Reuse current game objects")
if(HCU_RECOMP_OBJECT_DIR)
    foreach(source IN LISTS GENERATED_SOURCES)
        get_filename_component(source_name "${source}" NAME)
        set(object "${HCU_RECOMP_OBJECT_DIR}/${source_name}.o")
        if(NOT EXISTS "${object}" OR "${source}" IS_NEWER_THAN "${object}")
            message(FATAL_ERROR "Missing or stale object: ${object}")
        endif()
        list(APPEND recompiled_objects "${object}")
    endforeach()
    add_library(hcu_recomp OBJECT IMPORTED)
    set_target_properties(hcu_recomp PROPERTIES IMPORTED_OBJECTS "${recompiled_objects}")
else()
    add_library(hcu_recomp OBJECT ${GENERATED_SOURCES})
    target_link_libraries(hcu_recomp PRIVATE rex::runtime)
    target_include_directories(hcu_recomp PRIVATE "${REPO_ROOT}" "${GENERATED_DIR}")
    target_precompile_headers(hcu_recomp PRIVATE "${GENERATED_DIR}/hcu_pch.h")
    target_compile_options(hcu_recomp PRIVATE -march=${HCU_ANDROID_MARCH} -mtune=cortex-x3 -O3 -g0
        -Wno-unused-variable -Wno-unused-but-set-variable -Wno-deprecated-declarations)
endif()
add_library(hcu SHARED hcu_main_android.cpp hcu_driver.cpp hcu_affinity.cpp rex_app.cpp hcu_achievement_toast.cpp
    hcu_vulkan_presenter.cpp
    "${REPO_ROOT}/src/hcu/achievement_alias.cpp"
    "${REPO_ROOT}/src/hcu/live_fix.cpp"
    "${REPO_ROOT}/src/hcu/live_stats.cpp"
    "${REPO_ROOT}/src/hcu/local_stats.cpp"
    "${REPO_ROOT}/src/hcu/title_start.cpp"
    "${REPO_ROOT}/src/hcu/skip_intro.cpp"
    "${REPO_ROOT}/src/hcu/playtest.cpp"
    "${REPO_ROOT}/src/hcu/character_switch.cpp"
    "${REPO_ROOT}/src/hcu/lan.cpp"
    "${REPO_ROOT}/src/hcu/crt_native.cpp"
    "${REPO_ROOT}/src/hcu/gpu_fence_wait.cpp"
    "${REPO_ROOT}/src/hcu/performance.cpp"
    "${REPO_ROOT}/src/hcu/d3d_capture.cpp"
    "${REPO_ROOT}/src/hcu/native_backend.cpp"
    "${REPO_ROOT}/tools/native_renderer/thirdparty/volk/volk.c"
    $<TARGET_OBJECTS:hcu_recomp>)
target_include_directories(hcu PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${REPO_ROOT}" "${GENERATED_DIR}" "${REPO_ROOT}/src/hcu")
target_compile_definitions(hcu PRIVATE REXGLUE_BUILD_CONFIG="$<CONFIG>")
target_compile_definitions(hcu PRIVATE VK_USE_PLATFORM_ANDROID_KHR)

# Build only the local sprite filters into libhcu. Keep guest shader files intact.
find_program(HCU_GLSLC glslc HINTS "${CMAKE_ANDROID_NDK}/shader-tools/${ANDROID_HOST_TAG}"
    "${CMAKE_ANDROID_NDK}/shader-tools/windows-x86_64" NO_CMAKE_FIND_ROOT_PATH REQUIRED)
set(sprite_source "${REPO_ROOT}/tools/native_renderer/sprite_smooth.frag")
foreach(variant CHARACTER PALETTE_UI RGBA_UI)
    set(header "${CMAKE_CURRENT_BINARY_DIR}/sprite_${variant}.inc")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${HCU_GLSLC}" --target-env=vulkan1.1 -O -mfmt=c "-D${variant}" "${sprite_source}" -o "${header}"
        DEPENDS "${sprite_source}" VERBATIM)
    target_sources(hcu PRIVATE "${header}")
endforeach()
target_include_directories(hcu PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(hcu PRIVATE HCU_SPRITE_FILTERS)

target_include_directories(hcu PRIVATE "${REPO_ROOT}/tools/native_renderer/thirdparty/volk")
target_compile_options(hcu PRIVATE -march=${HCU_ANDROID_MARCH} -mtune=cortex-x3 -O2 -g0)
target_link_libraries(hcu PRIVATE rex::runtime adrenotools android log dl)
target_link_options(hcu PRIVATE -Wl,-z,max-page-size=16384 -Wl,-Bsymbolic-functions -Wl,--no-undefined)
