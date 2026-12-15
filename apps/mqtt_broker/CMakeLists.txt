add_executable(mqtt_broker main_mqtt_broker.c)
target_link_libraries(mqtt_broker PRIVATE iotwin_mqtt iotwin_net iotwin_platform iotwin_compile_options)

install(TARGETS mqtt_broker RUNTIME DESTINATION bin)
