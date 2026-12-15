add_executable(iotwin-sim main_iotwin_sim.c)
target_link_libraries(iotwin-sim PRIVATE iotwin_elsim iotwin_json iotwin_mqtt iotwin_net iotwin_compile_options)
if(IOTWIN_ZENOH)
    target_compile_definitions(iotwin-sim PRIVATE IOTWIN_ZENOH)
    target_link_libraries(iotwin-sim PRIVATE iotwin_zenoh)
endif()

install(TARGETS iotwin-sim RUNTIME DESTINATION bin)
