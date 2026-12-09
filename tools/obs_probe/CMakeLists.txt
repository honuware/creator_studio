# obs_probe -- Phase 0.1 of the Video Streaming Platform plan: a console program
# that drives OBS Studio over obs-websocket 5 and reports how it behaves.
#
# Build inputs that are NOT handled here (see README.md):
#   - Qt 6.12 with the WebSockets module  -> C:\Qt\6.12.0\msvc2022_64
#   - GoogleTest                           -> Conan on Windows (conanfile.py),
#                                             the distro package in the Linux gate
#
# A self-contained project on purpose: the creator_studio scaffold (plan 1.1)
# does not exist yet. The protocol, client and fake server here are written to
# move into creator_app's services layer when it does.

cmake_minimum_required(VERSION 3.24)
project(obs_probe CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# A typo'd library name fails configuration instead of the link (as in
# video_library and knottyyoga).
set(CMAKE_LINK_LIBRARIES_ONLY_TARGETS ON)

if(MSVC)
    add_compile_options(/W4 /permissive- /EHsc /utf-8 /Zc:__cplusplus)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
else()
    add_compile_options(-Wall -Wextra)
endif()

# On Windows conan_provider.cmake (CMAKE_PROJECT_TOP_LEVEL_INCLUDES, set in
# CMakePresets.json) answers this from Conan; in the Linux container it is
# Debian's libgtest-dev. Both define GTest::gtest.
find_package(GTest REQUIRED)

# 6.8 is the floor because the Linux gate builds against Debian trixie's Qt
# 6.8.2. Windows builds against 6.12, the creator app's Qt (plan R-1).
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Network WebSockets)
message(STATUS "obs_probe: Qt ${Qt6_VERSION} from ${Qt6_DIR}")
qt_standard_project_setup()

# Re-asserted after Qt's helper, which fills in a default standard of its own.
set(CMAKE_CXX_STANDARD 20)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# obs_probe_core   everything but main(), so the tests reach all of it
# obs_probe        the console program: src/main.cpp only
# obs_probe_tests  GoogleTest; src/ registers the *_test.cpp beside each file,
#                  test/ holds the runner's main, FakeObsServer and test_wait
add_library(obs_probe_core STATIC)
add_executable(obs_probe)
add_executable(obs_probe_tests)

enable_testing()

add_subdirectory(src)
add_subdirectory(test)

add_test(NAME obs_probe_tests COMMAND obs_probe_tests)

if(WIN32)
    # Both programs are console programs: they need Qt's DLLs beside them and
    # no plugins, so a plain copy keeps them runnable without Qt on PATH.
    foreach(executable obs_probe obs_probe_tests)
        add_custom_command(TARGET ${executable} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_RUNTIME_DLLS:${executable}>"
                    "$<TARGET_FILE_DIR:${executable}>"
            COMMAND_EXPAND_LISTS
            COMMENT "Copying Qt DLLs next to ${executable}")
    endforeach()
endif()
