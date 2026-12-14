add_library(iotwin_sensor_sim STATIC sensor_sim.c sensor_sim.h)
target_include_directories(iotwin_sensor_sim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(iotwin_sensor_sim PUBLIC iotwin_can PRIVATE iotwin_compile_options)

add_executable(can_sensor main_can_sensor.c)
target_link_libraries(can_sensor PRIVATE
    iotwin_sensor_sim
    iotwin_bus_link
    iotwin_can
    iotwin_net
    iotwin_platform
    iotwin_logger
    Threads::Threads
    iotwin_compile_options
)

target_compile_definitions(can_sensor PRIVATE IOTWIN_VERSION="${PROJECT_VERSION}")

install(TARGETS can_sensor RUNTIME DESTINATION bin)
