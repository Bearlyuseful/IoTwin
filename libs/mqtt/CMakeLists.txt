add_library(iotwin_mqtt STATIC mqtt.c mqtt.h mqtt_broker.c mqtt_broker.h)
target_include_directories(iotwin_mqtt PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(iotwin_mqtt PUBLIC iotwin_compile_options)
