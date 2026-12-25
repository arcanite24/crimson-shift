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
