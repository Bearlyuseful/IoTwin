# ---- Catch2 setup ----
include(FetchContent)
FetchContent_Declare(
    catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.5.2
)
FetchContent_MakeAvailable(catch2)

# Firmware application logic is hardware independent and tested on the host.
add_library(iotwin_gateway_logic STATIC ${PROJECT_SOURCE_DIR}/firmware/app/gateway.c)
target_include_directories(iotwin_gateway_logic PUBLIC ${PROJECT_SOURCE_DIR}/firmware/app)
target_link_libraries(iotwin_gateway_logic PUBLIC iotwin_can PRIVATE iotwin_compile_options)

# ---- Test Executable ----
add_executable(iotwin_tests
    test_can_bus.cpp
    test_can_error.cpp
    test_can_frame.cpp
    test_can_bit_timing.cpp
    test_can_signal.cpp
    test_dbc.cpp
    test_isotp.cpp
    test_uds.cpp
    test_scenario.cpp
    test_slcan.cpp
    test_line_reader.cpp
    test_light_ecu.cpp
    test_light_ecu_diag.cpp
    test_sensor_sim.cpp
    test_power_path.cpp
    test_component_params.cpp
    test_json.cpp
    test_elsim.cpp
    test_elsim_session.cpp
    test_faultgen.cpp
    test_rules.cpp
    test_state.cpp
    test_training.cpp
    test_schematic.cpp
    test_elsim_sparse.cpp
    test_cycle_timer.cpp
    test_bus_server.cpp
    test_outbuf.cpp
    test_gateway.cpp
    test_bridge_core.cpp
    test_serial_port.cpp
    test_serial_bridge_e2e.cpp
    test_socketcan.cpp
    test_mqtt.cpp
)

target_link_libraries(iotwin_tests PRIVATE
    iotwin_bus_server
    iotwin_light_ecu
    iotwin_component_params
    iotwin_sensor_sim
    iotwin_scenario
    iotwin_json
    iotwin_elsim
    iotwin_gateway_logic
    iotwin_mqtt
    iotwin_bridge_core
    iotwin_serial
    iotwin_can
    iotwin_net
    iotwin_platform
    iotwin_logger
    Threads::Threads
    Catch2::Catch2WithMain
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(iotwin_tests PRIVATE util iotwin_socketcan) # openpty, SocketCAN
    add_dependencies(iotwin_tests socketcan_bridge)
    target_compile_definitions(iotwin_tests PRIVATE SOCKETCAN_BRIDGE_PATH="$<TARGET_FILE:socketcan_bridge>")
endif()
# The end-to-end test starts the real serial_bridge executable.
add_dependencies(iotwin_tests serial_bridge iotwin-bus can_sim can_sensor can_scenario iotwin-sim elsim_bench)

# Zenoh adapter smoke test (only with IOTWIN_ZENOH=ON).
if(IOTWIN_ZENOH)
    target_sources(iotwin_tests PRIVATE test_zenoh.cpp)
    target_link_libraries(iotwin_tests PRIVATE iotwin_zenoh)
    add_test(NAME zenoh_smoke COMMAND iotwin_tests "[zenoh]")
    set_tests_properties(zenoh_smoke PROPERTIES TIMEOUT 60)
endif()

# Electrical simulation: the demo installation driven by a command script.
add_test(NAME electrical_demo
         COMMAND iotwin-sim --data ${PROJECT_SOURCE_DIR}/data --script ${CMAKE_CURRENT_SOURCE_DIR}/elsim/demo-flat.sim)
# CLI end-to-end: train flow, save/load round trip, schematic file, rules.
add_test(NAME cli_e2e
         COMMAND iotwin-sim --data ${PROJECT_SOURCE_DIR}/data --script ${CMAKE_CURRENT_SOURCE_DIR}/elsim/cli_e2e.sim)
# MQTT CLI: mqttpub encodes a CONNECT/PUBLISH/DISCONNECT stream (exit 0 = known cmd).
add_test(NAME mqtt_cli
         COMMAND iotwin-sim --data ${PROJECT_SOURCE_DIR}/data --script ${CMAKE_CURRENT_SOURCE_DIR}/elsim/mqtt_cli.sim)
add_test(NAME mqtt_event
         COMMAND iotwin-sim --data ${PROJECT_SOURCE_DIR}/data --script ${CMAKE_CURRENT_SOURCE_DIR}/elsim/mqtt_event.sim)
# 96-circuit house (generated): main stays on, lights and a socket are powered.
add_test(NAME big_house_smoke
         COMMAND iotwin-sim --data ${PROJECT_SOURCE_DIR}/data --script ${CMAKE_CURRENT_SOURCE_DIR}/elsim/big_house.sim
                 ${PROJECT_SOURCE_DIR}/data/installations/big-house-96.json)
# Sparse and dense solver agree on a generated house (exit code 1 otherwise); timings are informative only.
add_test(NAME electrical_bench_smoke COMMAND elsim_bench --circuits 8 --boxes 3 --steps 20 --dense)
target_compile_definitions(iotwin_tests PRIVATE
    SERIAL_BRIDGE_PATH="$<TARGET_FILE:serial_bridge>"
    IOTWIN_DBC_PATH="${PROJECT_SOURCE_DIR}/data/dbc/iotwin.dbc"
    IOTWIN_DATA_DIR="${PROJECT_SOURCE_DIR}/data"
)

# Engineering data (data/components, data/systems) must stay consistent.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME data_validation
             COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/validate_data.py ${PROJECT_SOURCE_DIR}/data)
    # perf_suite parser guard: elsim_bench output must expose solves_skipped.
    add_test(NAME perf_parse
             COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/test_perf_parse.py $<TARGET_FILE:elsim_bench>)
    # Scenario scripts against a real iotwin-bus and can_sim (fresh processes per scenario).
    add_test(NAME scenarios
             COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/run_scenarios.py
                     --bin $<TARGET_FILE_DIR:iotwin-bus> ${PROJECT_SOURCE_DIR}/data/scenarios/light-demo)
    set_tests_properties(scenarios PROPERTIES TIMEOUT 180)
    # Bus load generator smoke test (throughput + latency path).
    add_test(NAME bus_stress_smoke
             COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/bus_stress_smoke.py
                     --bin $<TARGET_FILE_DIR:iotwin-bus>)
    set_tests_properties(bus_stress_smoke PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
    # TCP broker smoke test (route + retain + wildcard over real sockets).
    add_test(NAME mqtt_broker_smoke
             COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/mqtt_broker_smoke.py
                     --bin $<TARGET_FILE_DIR:mqtt_broker> --sim $<TARGET_FILE:iotwin-sim>
                     --data ${PROJECT_SOURCE_DIR}/data)
    set_tests_properties(mqtt_broker_smoke PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
else()
    message(STATUS "Python 3 not found - data validation test disabled")
endif()

# register with CTest
include(Catch)
catch_discover_tests(iotwin_tests PROPERTIES SKIP_RETURN_CODE 4) # 4 = Catch2 SKIP
