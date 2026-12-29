find_package(Qt6 6.4 REQUIRED COMPONENTS Test)

function(coldhex_add_test_program name)
    add_executable(${name} ${name}.cpp)
    set_target_properties(${name} PROPERTIES AUTOMOC ON)
    target_link_libraries(${name} PRIVATE coldhex_core Qt6::Test ${ARGN})
    target_compile_definitions(${name} PRIVATE
        COLDHEX_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    )
endfunction()

function(coldhex_add_test name)
    coldhex_add_test_program(${name} ${ARGN})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

coldhex_add_test(test_assembly coldhex_ui)
coldhex_add_test(test_cmsis_dap coldhex_ui)
target_sources(test_cmsis_dap PRIVATE FakeDap.cpp FakeDap.h)
coldhex_add_test(test_cpu_control)
coldhex_add_test(test_cpu_stepper)
target_sources(test_cpu_stepper PRIVATE FakeCpu.cpp FakeCpu.h)
coldhex_add_test(test_elf_parser)
coldhex_add_test(test_expression coldhex_ui)
coldhex_add_test(test_main_window coldhex_ui)
coldhex_add_test(test_mock_probe)
coldhex_add_test(test_plot coldhex_ui)
coldhex_add_test(test_registers coldhex_ui)
coldhex_add_test(test_source coldhex_ui)
coldhex_add_test(test_values)
coldhex_add_test(test_watch_model coldhex_ui)
coldhex_add_test(test_worker coldhex_ui)
target_sources(test_worker PRIVATE FakeCpu.cpp FakeCpu.h)
coldhex_add_test(test_workspace coldhex_ui)
coldhex_add_test(test_dependencies libdwarf::dwarf-static hidapi::hidapi usb-1.0)

# CI machines have no screen.
set_tests_properties(test_assembly test_expression test_main_window test_plot test_registers
    test_source test_watch_model test_workspace
    PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen
)

# Slow on Windows, so every data row is a separate test.
coldhex_add_test_program(test_elf_damage)
foreach(fixture IN ITEMS sample sample_dwarf4 sample_cpp)
    add_test(NAME test_elf_damage_${fixture}
        COMMAND test_elf_damage survivesDamagedFiles:${fixture}
    )
endforeach()
