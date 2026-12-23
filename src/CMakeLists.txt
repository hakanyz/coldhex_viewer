# Core layer: no Qt dependency, so it can be tested headless.
add_library(coldhex_core STATIC
    core/CortexMRegisters.h
    core/ElfImage.cpp
    core/ElfImage.h
    core/ElfSymbolParser.cpp
    core/ElfSymbolParser.h
    core/ElfSymbols.cpp
    core/ElfSymbols.h
    core/IProbe.h
    core/MockProbe.cpp
    core/MockProbe.h
    core/PlatformFile.cpp
    core/PlatformFile.h
    core/Types.h
)
target_include_directories(coldhex_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(coldhex_core
    PUBLIC
        coldhex_options
    PRIVATE
        libdwarf::dwarf-static
        hidapi::hidapi
        usb-1.0
)

qt_add_executable(coldhex_viewer
    main.cpp
    ui/MainWindow.cpp
    ui/MainWindow.h
    ui/MainWindow.ui
)
set_target_properties(coldhex_viewer PROPERTIES
    AUTOMOC ON
    AUTOUIC ON
    WIN32_EXECUTABLE ON
)
target_link_libraries(coldhex_viewer PRIVATE coldhex_core Qt6::Widgets)

install(TARGETS coldhex_viewer
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
