# Crimson Shift ReXGlue integration: output under .local/generated,
# applying Title Update v4 patches (--xex_apply_patches=true) and building
# side-loaded XMediaFacade/SpeechFacade DLL targets when generated.

if(ANDROID)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(CRIMSON_SHIFT_ANDROID_MARCH "armv8.2-a" CACHE STRING
        "-march for every Android target, the SDK and its libraries included")
    add_compile_options(-march=${CRIMSON_SHIFT_ANDROID_MARCH})
    set(REXGLUE_ARM64_MARCH ${CRIMSON_SHIFT_ANDROID_MARCH})
    option(CRIMSON_SHIFT_PHYSICAL_HEAP_4K_PAGES
        "Assume 4 KB memory pages: no run-time host offset on 0xE0000000 guest accesses" ON)
    if(CRIMSON_SHIFT_PHYSICAL_HEAP_4K_PAGES)
        add_compile_definitions(REX_PHYSICAL_HEAP_4K_PAGES=1)
    endif()
endif()

set(REXSDK_VERSION "" CACHE STRING "Override SDK version (leave empty for default)")
set(REXSDK_DIR "" CACHE PATH "Path to rexglue-sdk source tree")
set(CRIMSON_SHIFT_SHIFTGLUE_KIT "" CACHE PATH "Unpacked prebuilt ShiftGlue kit")

if(REXSDK_DIR)
    add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
    if(ANDROID)
        foreach(_crimson_runtime IN ITEMS rexruntime rexgpu-fh1)
            if(TARGET ${_crimson_runtime})
                target_link_options(${_crimson_runtime} PRIVATE -Wl,-Bsymbolic-functions)
            endif()
        endforeach()
    endif()
    message(STATUS "Using ReXGlue SDK from source tree: ${REXSDK_DIR}")
    set(CRIMSON_SHIFT_SDK_SOURCE_DIR "${REXSDK_DIR}")
elseif(CRIMSON_SHIFT_SHIFTGLUE_KIT)
    if(NOT EXISTS "${CRIMSON_SHIFT_SHIFTGLUE_KIT}/kit.json")
        message(FATAL_ERROR "${CRIMSON_SHIFT_SHIFTGLUE_KIT} is not an unpacked ShiftGlue kit.")
    endif()
    file(READ "${CRIMSON_SHIFT_SHIFTGLUE_KIT}/kit.json" _crimson_kit)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/config/release-toolchain.json" _crimson_toolchain)
    string(JSON _crimson_kit_revision GET "${_crimson_kit}" shiftglue_revision)
    string(JSON _crimson_pinned_revision GET "${_crimson_toolchain}" rexglue revision)
    if(NOT _crimson_kit_revision STREQUAL _crimson_pinned_revision)
        message(FATAL_ERROR
            "The ShiftGlue kit was built from ${_crimson_kit_revision}, but "
            "config/release-toolchain.json pins ${_crimson_pinned_revision}.")
    endif()
    set_property(DIRECTORY "${PROJECT_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CRIMSON_SHIFT_SHIFTGLUE_KIT}/kit.json")
    set(_crimson_find_root_mode "${CMAKE_FIND_ROOT_PATH_MODE_PACKAGE}")
    set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
    find_package(rexglue CONFIG REQUIRED NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH
        PATHS "${CRIMSON_SHIFT_SHIFTGLUE_KIT}")
    set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE "${_crimson_find_root_mode}")
    set(CRIMSON_SHIFT_SDK_SOURCE_DIR "${CRIMSON_SHIFT_SHIFTGLUE_KIT}/share/rexglue/source")
    foreach(_crimson_module IN ITEMS rexglue_ffx_api_headers rexglue_dlss)
        set(_crimson_module "${CRIMSON_SHIFT_SHIFTGLUE_KIT}/share/rexglue/cmake/${_crimson_module}.cmake")
        if(WIN32 AND EXISTS "${_crimson_module}")
            include("${_crimson_module}")
        endif()
    endforeach()
    message(STATUS "Using the prebuilt ShiftGlue kit: ${CRIMSON_SHIFT_SHIFTGLUE_KIT}")
else()
    if(REXSDK_VERSION)
        find_package(rexglue ${REXSDK_VERSION} EXACT QUIET CONFIG)
    else()
        find_package(rexglue 0.10.0 QUIET CONFIG)
    endif()
    if(NOT rexglue_FOUND)
        message(FATAL_ERROR
            "ReXGlue SDK not found. Set REXSDK_DIR=thirdparty/shiftglue-sdk or CRIMSON_SHIFT_SHIFTGLUE_KIT.")
    endif()
endif()

if(NOT DEFINED REXGLUE_HOST_TARGET)
    set(REXGLUE_HOST_TARGET ${PROJECT_NAME})
endif()

set(REXGLUE_RECOMP_DEBUG_INFO "line-tables-only" CACHE STRING
    "Debug info level for generated code: line-tables-only, full, or none")

option(CRIMSON_RECOMP_SEH "Compile generated units for asynchronous (SEH) exceptions" OFF)
set(REXGLUE_RECOMP_OPTIONS "")
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    list(APPEND REXGLUE_RECOMP_OPTIONS -fno-strict-aliasing)
endif()

option(CRIMSON_SHIFT_MS_VOLATILE
    "Compile generated units with MSVC volatile semantics (clang Windows default)" OFF)
if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT MSVC AND NOT CRIMSON_SHIFT_MS_VOLATILE)
    list(APPEND REXGLUE_RECOMP_OPTIONS -fno-ms-volatile -DREX_PPC_COMPILER_BARRIERS)
    option(CRIMSON_SHIFT_RELAXED_GUEST_ACCESS
        "Guest loads and stores as relaxed atomics instead of volatile accesses" ON)
    if(CRIMSON_SHIFT_RELAXED_GUEST_ACCESS)
        list(APPEND REXGLUE_RECOMP_OPTIONS -DREX_RELAXED_GUEST_ACCESS)
    endif()
endif()

set(CRIMSON_SHIFT_RECOMP_EXTRA_FLAGS "" CACHE STRING
    "Extra compiler flags for generated units (A/B builds)")
if(CRIMSON_SHIFT_RECOMP_EXTRA_FLAGS)
    separate_arguments(_crimson_extra NATIVE_COMMAND "${CRIMSON_SHIFT_RECOMP_EXTRA_FLAGS}")
    list(APPEND REXGLUE_RECOMP_OPTIONS ${_crimson_extra})
endif()

if(WIN32 AND CRIMSON_RECOMP_SEH)
    if(MSVC)
        list(APPEND REXGLUE_RECOMP_OPTIONS /EHa)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        list(APPEND REXGLUE_RECOMP_OPTIONS -fasync-exceptions)
    endif()
endif()

if(REXGLUE_RECOMP_DEBUG_INFO STREQUAL "none")
    list(APPEND REXGLUE_RECOMP_OPTIONS $<$<CXX_COMPILER_ID:Clang,AppleClang,GNU>:-g0>)
elseif(REXGLUE_RECOMP_DEBUG_INFO STREQUAL "line-tables-only")
    list(APPEND REXGLUE_RECOMP_OPTIONS $<$<CXX_COMPILER_ID:Clang,AppleClang>:-gline-tables-only>)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.local/generated/default/sources.cmake")
    include(.local/generated/default/sources.cmake)
    # Exclude the monolithic generated register table (4.5+ MB dead code that adds ~25 min at -O3).
    list(FILTER GENERATED_SOURCES EXCLUDE REGEX "/crimson_shift_register\\.cpp$")
    set(REXGLUE_ENTRYPOINT_GENERATED_SOURCES ${GENERATED_SOURCES})
    set(REXGLUE_ENTRYPOINT_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.local/generated/default")
    set_source_files_properties(${REXGLUE_ENTRYPOINT_GENERATED_SOURCES}
        PROPERTIES COMPILE_OPTIONS "${REXGLUE_RECOMP_OPTIONS}")
endif()

function(rexglue_apply_recomp_settings target_name pch_header)
    target_precompile_headers(${target_name} PRIVATE "${pch_header}")
    target_compile_options(${target_name} PRIVATE ${REXGLUE_RECOMP_OPTIONS})
endfunction()

macro(rexglue_setup_target target_name)
    if(REXGLUE_ENTRYPOINT_GENERATED_SOURCES)
        add_library(${target_name}_recomp OBJECT ${REXGLUE_ENTRYPOINT_GENERATED_SOURCES})
        target_include_directories(${target_name}_recomp PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/src
            ${REXGLUE_ENTRYPOINT_INCLUDE_DIR}
        )
        target_link_libraries(${target_name}_recomp PRIVATE rex::runtime)
        rexglue_apply_target_settings(${target_name}_recomp)
        rexglue_apply_recomp_settings(${target_name}_recomp
            "${REXGLUE_ENTRYPOINT_INCLUDE_DIR}/crimson_shift_pch.h")
        add_dependencies(${target_name}_recomp crimson_shift_codegen)
        target_link_libraries(${target_name} PRIVATE ${target_name}_recomp)
    endif()
    add_dependencies(${target_name} crimson_shift_codegen)
    target_include_directories(${target_name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${REXGLUE_ENTRYPOINT_INCLUDE_DIR}
    )
    target_link_libraries(${target_name} PRIVATE rex::runtime)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/metadata/icons")
        rexglue_embed_metadata(${target_name}
            DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/metadata/icons"
            PREFIX "icons")
    endif()
    rexglue_configure_target(${target_name} ${ARGN})
endmacro()

set(CRIMSON_SHIFT_CODEGEN "$<TARGET_FILE:rex::rexglue>")
if(CMAKE_CROSSCOMPILING)
    if(CMAKE_HOST_WIN32)
        set(_crimson_host_os win)
    elseif(CMAKE_HOST_APPLE)
        set(_crimson_host_os mac)
    else()
        set(_crimson_host_os linux)
    endif()
    if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
        set(_crimson_host_arch amd64)
    else()
        set(_crimson_host_arch arm64)
    endif()
    set(CRIMSON_SHIFT_HOST_CODEGEN
        "${REXSDK_DIR}/out/${_crimson_host_os}-${_crimson_host_arch}/Release/rexglue${CMAKE_HOST_EXECUTABLE_SUFFIX}"
        CACHE FILEPATH "The ReXGlue generator built for the build host")
    if(NOT EXISTS "${CRIMSON_SHIFT_HOST_CODEGEN}")
        message(FATAL_ERROR "The host generator is missing: ${CRIMSON_SHIFT_HOST_CODEGEN}. "
            "Build the game on this PC first (tools/build.ps1).")
    endif()
    set(CRIMSON_SHIFT_CODEGEN "${CRIMSON_SHIFT_HOST_CODEGEN}")
endif()

add_custom_command(
    OUTPUT "${CMAKE_CURRENT_SOURCE_DIR}/.local/generated/default/codegen.build.stamp"
           ${REXGLUE_ENTRYPOINT_GENERATED_SOURCES}
    COMMAND ${CRIMSON_SHIFT_CODEGEN} codegen ${CMAKE_CURRENT_SOURCE_DIR}/crimson_shift_manifest.toml --xex_apply_patches=true
    DEPFILE "${CMAKE_CURRENT_SOURCE_DIR}/.local/generated/default/codegen.d"
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Generating recompiled code for crimson_shift (FM4 TU4)"
    VERBATIM
)
add_custom_target(crimson_shift_codegen
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/.local/generated/default/codegen.build.stamp")

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.local/generated/default/dll_targets.cmake")
    include(.local/generated/default/dll_targets.cmake)
endif()
