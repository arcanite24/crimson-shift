add_executable(bridge_view_policy_tests
    bridge_view_policy_tests.cpp
)
target_include_directories(bridge_view_policy_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME bridge_view_policy_tests COMMAND bridge_view_policy_tests)

add_executable(coherent_pose_tests
    coherent_pose_tests.cpp
)
target_include_directories(coherent_pose_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME coherent_pose_tests COMMAND coherent_pose_tests)

add_executable(fm4_symbols_tests
    fm4_symbols_tests.cpp
)
target_compile_definitions(fm4_symbols_tests PRIVATE
    CRIMSON_SYMBOLS_PATH="${CMAKE_SOURCE_DIR}/config/mod/fm4-symbols.toml"
)
add_test(NAME fm4_symbols_tests COMMAND fm4_symbols_tests)

add_executable(fm4_audio_m7_tests
    fm4_audio_m7_tests.cpp
)
target_include_directories(fm4_audio_m7_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME fm4_audio_m7_tests COMMAND fm4_audio_m7_tests)

add_executable(fm4_m8_promotion_tests
    fm4_m8_promotion_tests.cpp
)
target_include_directories(fm4_m8_promotion_tests PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
    "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_render/include"
)
target_compile_definitions(fm4_m8_promotion_tests PRIVATE
    CRIMSON_DISC_ROOT="${CMAKE_SOURCE_DIR}/.local/game/disc"
)
add_test(NAME fm4_m8_promotion_tests COMMAND fm4_m8_promotion_tests)

if(CRIMSON_SHIFT_HAS_FORZATECH_RENDER)
    add_executable(fm4_auth_lighting_tests
        fm4_auth_lighting_tests.cpp
    )
    target_include_directories(fm4_auth_lighting_tests PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
        "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_render/include"
    )
    add_test(NAME fm4_auth_lighting_tests COMMAND fm4_auth_lighting_tests)

    add_executable(fm4_world_oids_tests
        fm4_world_oids_tests.cpp
    )
    target_include_directories(fm4_world_oids_tests PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
        "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_render/include"
    )
    add_test(NAME fm4_world_oids_tests COMMAND fm4_world_oids_tests)

    add_executable(fm4_car_m4_tests
        fm4_car_m4_tests.cpp
    )
    target_include_directories(fm4_car_m4_tests PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
        "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_render/include"
    )
    add_test(NAME fm4_car_m4_tests COMMAND fm4_car_m4_tests)

    add_executable(fm4_vfx_m5_tests
        fm4_vfx_m5_tests.cpp
    )
    target_include_directories(fm4_vfx_m5_tests PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
        "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_render/include"
    )
    add_test(NAME fm4_vfx_m5_tests COMMAND fm4_vfx_m5_tests)

    add_executable(fm4_hud_m6_tests
        fm4_hud_m6_tests.cpp
    )
    target_include_directories(fm4_hud_m6_tests PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
        "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_render/include"
    )
    add_test(NAME fm4_hud_m6_tests COMMAND fm4_hud_m6_tests)

    add_executable(fm4_ui4_stream_tests
        fm4_ui4_stream_tests.cpp
        "${CMAKE_SOURCE_DIR}/src/native_renderer/ui4_bridge/ui4_command_recorder.cpp"
        "${CMAKE_SOURCE_DIR}/src/native_renderer/ui4_bridge/ui4_texture_registry.cpp"
        "${CMAKE_SOURCE_DIR}/src/native_renderer/ui4_bridge/ui4_passive_hooks.cpp"
    )
    target_compile_definitions(fm4_ui4_stream_tests PRIVATE
        CRIMSON_SHIFT_HAS_FORZATECH_RENDER=1
        CRIMSON_HOST_TEST_STANDALONE=1
    )
    target_include_directories(fm4_ui4_stream_tests PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
        "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_render/include"
    )
    add_test(NAME fm4_ui4_stream_tests COMMAND fm4_ui4_stream_tests)

    add_executable(fm4_zero_xenos_tests
        fm4_zero_xenos_tests.cpp
        "${CMAKE_SOURCE_DIR}/src/platform/graphics_probe.cpp"
    )
    target_include_directories(fm4_zero_xenos_tests PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
        "${CRIMSON_SHIFT_FORZATECH_RENDER_SOURCE_DIR}/libs/forzatech_render/include"
    )
    add_test(NAME fm4_zero_xenos_tests COMMAND fm4_zero_xenos_tests)
endif()

add_executable(frame_profiler_tests
    frame_profiler_tests.cpp
    "${CMAKE_SOURCE_DIR}/src/diagnostics/frame_profiler.cpp"
)
target_compile_definitions(frame_profiler_tests PRIVATE CRIMSON_HOST_TEST_STANDALONE=1)
target_include_directories(frame_profiler_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME frame_profiler_tests COMMAND frame_profiler_tests)

add_executable(cpu_profiler_tests
    cpu_profiler_tests.cpp
    "${CMAKE_SOURCE_DIR}/src/diagnostics/cpu_profiler.cpp"
)
target_compile_definitions(cpu_profiler_tests PRIVATE CRIMSON_HOST_TEST_STANDALONE=1)
target_include_directories(cpu_profiler_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME cpu_profiler_tests COMMAND cpu_profiler_tests)

add_executable(bug_report_capture_tests
    bug_report_capture_tests.cpp
    "${CMAKE_SOURCE_DIR}/src/diagnostics/session_recorder.cpp"
    "${CMAKE_SOURCE_DIR}/src/ui/png_writer.cpp"
)
target_compile_definitions(bug_report_capture_tests PRIVATE CRIMSON_HOST_TEST_STANDALONE=1)
target_include_directories(bug_report_capture_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME bug_report_capture_tests COMMAND bug_report_capture_tests)

add_executable(forza_dash_tests
    forza_dash_tests.cpp
    "${CMAKE_SOURCE_DIR}/src/telemetry/forza_dash.cpp"
)
target_include_directories(forza_dash_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME forza_dash_tests COMMAND forza_dash_tests)

add_executable(loading_screen_aspect_test
    loading_screen_aspect_test.cpp
    "${CMAKE_SOURCE_DIR}/src/guest_native/loading_screen.cpp"
)
target_compile_definitions(loading_screen_aspect_test PRIVATE CRIMSON_HOST_TEST_STANDALONE=1)
target_include_directories(loading_screen_aspect_test PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME loading_screen_aspect_test COMMAND loading_screen_aspect_test)

add_executable(lzx_decoder_tests
    lzx_decoder_tests.cpp
    "${CMAKE_SOURCE_DIR}/src/guest_native/lzx_decoder.cpp"
)
target_compile_definitions(lzx_decoder_tests PRIVATE CRIMSON_HOST_TEST_STANDALONE=1)
target_include_directories(lzx_decoder_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME lzx_decoder_tests COMMAND lzx_decoder_tests)

add_executable(upscaler_motion_vectors_tests
    upscaler_motion_vectors_tests.cpp
)
target_include_directories(upscaler_motion_vectors_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME upscaler_motion_vectors_tests COMMAND upscaler_motion_vectors_tests)

add_executable(head_tracking_tests
    head_tracking_tests.cpp
    "${CMAKE_SOURCE_DIR}/src/head_tracking/head_tracking.cpp"
)
target_compile_definitions(head_tracking_tests PRIVATE CRIMSON_HOST_TEST_STANDALONE=1)
target_include_directories(head_tracking_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME head_tracking_tests COMMAND head_tracking_tests)

add_executable(wheel_ffb_tests
    wheel_ffb_tests.cpp
    "${CMAKE_SOURCE_DIR}/src/guest_native/wheel_ffb.cpp"
)
target_compile_definitions(wheel_ffb_tests PRIVATE CRIMSON_HOST_TEST_STANDALONE=1)
target_include_directories(wheel_ffb_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME wheel_ffb_tests COMMAND wheel_ffb_tests)

add_executable(settings_menu_tests
    settings_menu_tests.cpp
)
target_include_directories(settings_menu_tests PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
    "${CRIMSON_SHIFT_SDK_SOURCE_DIR}/include"
)
add_test(NAME settings_menu_tests COMMAND settings_menu_tests)
