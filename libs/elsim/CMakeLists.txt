# Electrical simulation core (ADR 0007, 0008): network solver, installation model, loader, session.
add_library(iotwin_elsim STATIC
    el_circuit.c el_circuit.h
    elsim.c elsim.h
    el_install.c el_install.h
    el_session.c el_session.h el_atomic.h
    el_faultgen.c el_faultgen.h
    el_rules.c el_rules.h
    el_state.c el_state.h
    el_training.c el_training.h
    el_schematic.c el_schematic.h
    el_sparse.c el_sparse.h
    el_generate.c el_generate.h
)
target_include_directories(iotwin_elsim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(iotwin_elsim PUBLIC iotwin_json PRIVATE iotwin_compile_options)
if(NOT WIN32)
    target_link_libraries(iotwin_elsim PUBLIC m)
endif()
# The core also compiles with MSVC inside the Unreal visualizer: no variable-length arrays.
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(iotwin_elsim PRIVATE -Wvla)
endif()
