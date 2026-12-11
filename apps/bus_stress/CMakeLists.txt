# Load generator for iotwin-bus (throughput and latency measurement).
add_executable(bus_stress main_bus_stress.c)
target_link_libraries(bus_stress PRIVATE
    iotwin_bus_link
    iotwin_can
    iotwin_net
    iotwin_platform
    iotwin_compile_options
)

install(TARGETS bus_stress RUNTIME DESTINATION bin)
