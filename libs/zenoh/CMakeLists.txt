# Zenoh adapter (ADR 0008): bridges ElSession snapshots/events to a Zenoh
# network. Built only with -DIOTWIN_ZENOH=ON; needs zenoh-c (pkg-config
# zenoh-c). Not part of the default build because zenoh-c is not installed
# on the dev/CI machines yet (see PROGRESS.md).
find_package(PkgConfig REQUIRED)
pkg_check_modules(ZENOH REQUIRED zenoh-c)

add_library(iotwin_zenoh STATIC zenoh_adapter.c zenoh_adapter.h)
target_include_directories(iotwin_zenoh PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${ZENOH_INCLUDE_DIRS})
target_link_directories(iotwin_zenoh PUBLIC ${ZENOH_LIBRARY_DIRS})
target_link_libraries(iotwin_zenoh PUBLIC iotwin_elsim ${ZENOH_LIBRARIES} iphlpapi ws2_32 mswsock userenv bcrypt)
