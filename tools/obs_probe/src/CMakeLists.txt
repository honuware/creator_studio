target_sources(obs_probe_core PRIVATE
    connection_settings.h
    connection_settings.cpp
    duration_statistics.h
    duration_statistics.cpp
    obs_probe_runner.h
    obs_probe_runner.cpp
    obs_websocket_client.h
    obs_websocket_client.cpp
    obs_websocket_config.h
    obs_websocket_config.cpp
    obs_websocket_protocol.h
    obs_websocket_protocol.cpp
    probe_command_line.h
    probe_command_line.cpp
    record_clock.h
    record_clock.cpp
    scene_layout.h
    scene_layout.cpp
)
target_include_directories(obs_probe_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(obs_probe_core PUBLIC Qt6::Core Qt6::Network Qt6::WebSockets)

target_sources(obs_probe PRIVATE
    main.cpp
)
target_link_libraries(obs_probe PRIVATE obs_probe_core)

target_sources(obs_probe_tests PRIVATE
    connection_settings_test.cpp
    duration_statistics_test.cpp
    obs_probe_runner_test.cpp
    obs_websocket_client_test.cpp
    obs_websocket_config_test.cpp
    obs_websocket_protocol_test.cpp
    probe_command_line_test.cpp
    record_clock_test.cpp
    scene_layout_test.cpp
)
