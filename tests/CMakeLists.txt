find_package(Qt6 6.4 REQUIRED COMPONENTS Test)

function(coldhex_add_test name)
    add_executable(${name} ${name}.cpp)
    set_target_properties(${name} PROPERTIES AUTOMOC ON)
    target_link_libraries(${name} PRIVATE coldhex_core Qt6::Test ${ARGN})
    target_compile_definitions(${name} PRIVATE
        COLDHEX_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    )
    add_test(NAME ${name} COMMAND ${name})
endfunction()

coldhex_add_test(test_mock_probe)
coldhex_add_test(test_dependencies libdwarf::dwarf-static hidapi::hidapi usb-1.0)
