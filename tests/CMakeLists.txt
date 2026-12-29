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
endif()
