# Crimson Shift - Forza Motorsport 4 (Xbox 360, TU4) on ShiftGlue + Native ForzaTech

cmake_minimum_required(VERSION 3.25)
project(crimson_shift LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Always enforce -O3 -DNDEBUG on Release so generated PPC TUs never silently compile at -O0.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options($<$<CONFIG:Release>:-O3> $<$<CONFIG:Release>:-DNDEBUG>
                        $<$<CONFIG:RelWithDebInfo>:-O2>)
endif()

if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_link_options(-Wl,/MAP)
endif()

option(CRIMSON_SHIFT_PERF_COUNTERS "Compile ShiftGlue's per-frame perf counters" ON)
if(CRIMSON_SHIFT_PERF_COUNTERS)
    add_compile_definitions(REXGLUE_ENABLE_PERF_COUNTERS)
endif()

option(CRIMSON_SHIFT_HOST_TESTS_ONLY "Build only host unit tests without ShiftGlue/codegen" OFF)

set(CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR "" CACHE PATH
    "Optional path to a sibling shift-engine checkout providing libs/forzatech_render")
if(NOT CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../shift-engine/libs/forzatech_render/include/shift/forzatech_render_api.h")
    get_filename_component(CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR
        "${CMAKE_CURRENT_SOURCE_DIR}/../shift-engine" ABSOLUTE)
endif()
if(CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR AND
   EXISTS "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_render/include/shift/forzatech_render_api.h")
    set(CRIMSON_SHIFT_HAS_FORZATECH_RENDER TRUE)
    if(WIN32)
        set(CRIMSON_SHIFT_FORZATECH_RENDER_DEFAULT_DLL
            "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/build/libs/forzatech_render/shift_forzatech_render.dll")
    elseif(ANDROID)
        set(CRIMSON_SHIFT_FORZATECH_RENDER_DEFAULT_DLL "libshift_forzatech_render.so")
    else()
        set(CRIMSON_SHIFT_FORZATECH_RENDER_DEFAULT_DLL
            "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/build/libs/forzatech_render/libshift_forzatech_render.so")
    endif()
    message(STATUS "ForzaTech native renderer bridge enabled: ${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}")
else()
    set(CRIMSON_SHIFT_HAS_FORZATECH_RENDER FALSE)
endif()

if(CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR AND
   EXISTS "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_audio/include/shift/forzatech_audio_api.h")
    set(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO TRUE)
    if(WIN32)
        set(CRIMSON_SHIFT_FORZATECH_AUDIO_DEFAULT_DLL
            "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/build/libs/forzatech_audio/shift_forzatech_audio.dll")
    elseif(ANDROID)
        set(CRIMSON_SHIFT_FORZATECH_AUDIO_DEFAULT_DLL "libshift_forzatech_audio.so")
    else()
        set(CRIMSON_SHIFT_FORZATECH_AUDIO_DEFAULT_DLL
            "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/build/libs/forzatech_audio/libshift_forzatech_audio.so")
    endif()
    message(STATUS "ForzaTech native audio bridge enabled: ${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}")
else()
    set(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO FALSE)
endif()

if(NOT CRIMSON_SHIFT_HOST_TESTS_ONLY AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
    include(cmake/rexglue.cmake)

    set(CRIMSON_SHIFT_SOURCES
        src/main.cpp
    )

    if(WIN32)
        add_executable(crimson_shift WIN32 ${CRIMSON_SHIFT_SOURCES})
    elseif(ANDROID)
        add_library(crimson_shift SHARED ${CRIMSON_SHIFT_SOURCES})
        set_target_properties(crimson_shift PROPERTIES OUTPUT_NAME main)
        target_link_options(crimson_shift PRIVATE -Wl,-Bsymbolic-functions -Wl,-z,max-page-size=16384)
    else()
        add_executable(crimson_shift ${CRIMSON_SHIFT_SOURCES})
    endif()

    target_include_directories(crimson_shift PRIVATE
        "${CRIMSON_SHIFT_SDK_SOURCE_DIR}/thirdparty/imgui"
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(REXSDK_DIR)
        set_property(SOURCE "${REXGLUE_SHARE_DIR}/rex_app.cpp" APPEND PROPERTY
            INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/rexglue-sdk/include")
    endif()

    rexglue_setup_target(crimson_shift GPU_PLUGINS fh1)

    if(CRIMSON_SHIFT_HAS_FORZATECH_RENDER)
        target_include_directories(crimson_shift PRIVATE
            "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_render/include")
        target_compile_definitions(crimson_shift PRIVATE
            CRIMSON_SHIFT_HAS_FORZATECH_RENDER=1
            CRIMSON_SHIFT_FORZATECH_RENDER_DEFAULT_DLL="${CRIMSON_SHIFT_FORZATECH_RENDER_DEFAULT_DLL}")
        if(WIN32 AND EXISTS "${CRIMSON_SHIFT_FORZATECH_RENDER_DEFAULT_DLL}")
            add_custom_target(crimson_shift_stage_forzatech_render ALL
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CRIMSON_SHIFT_FORZATECH_RENDER_DEFAULT_DLL}" "$<TARGET_FILE_DIR:crimson_shift>"
                DEPENDS crimson_shift "${CRIMSON_SHIFT_FORZATECH_RENDER_DEFAULT_DLL}"
                COMMENT "Staging shift_forzatech_render.dll beside crimson_shift"
                VERBATIM)
        endif()
    endif()

    if(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO)
        target_include_directories(crimson_shift PRIVATE
            "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_audio/include")
        target_compile_definitions(crimson_shift PRIVATE
            CRIMSON_SHIFT_HAS_FORZATECH_AUDIO=1
            CRIMSON_SHIFT_FORZATECH_AUDIO_DEFAULT_DLL="${CRIMSON_SHIFT_FORZATECH_AUDIO_DEFAULT_DLL}")
        if(WIN32 AND EXISTS "${CRIMSON_SHIFT_FORZATECH_AUDIO_DEFAULT_DLL}")
            add_custom_target(crimson_shift_stage_forzatech_audio ALL
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CRIMSON_SHIFT_FORZATECH_AUDIO_DEFAULT_DLL}" "$<TARGET_FILE_DIR:crimson_shift>"
                DEPENDS crimson_shift "${CRIMSON_SHIFT_FORZATECH_AUDIO_DEFAULT_DLL}"
                COMMENT "Staging shift_forzatech_audio.dll beside crimson_shift"
                VERBATIM)
        endif()
    endif()
endif()

option(CRIMSON_SHIFT_BUILD_TESTS "Build Crimson Shift host unit tests" ON)
if(CRIMSON_SHIFT_BUILD_TESTS AND NOT ANDROID)
    enable_testing()
    add_subdirectory(tests)
endif()
