# The test runner's entry point and test-only support. Each source file's own
# tests are registered by src/CMakeLists.txt, beside the code they test.
target_sources(obs_probe_tests PRIVATE
    main.cpp
    fake_obs_server.h
    fake_obs_server.cpp
    fake_obs_server_test.cpp
    test_wait.h
    test_wait.cpp
)
target_include_directories(obs_probe_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(obs_probe_tests PRIVATE obs_probe_core GTest::gtest)
