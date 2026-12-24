# Core layer: no Qt dependency, so it can be tested headless.
add_library(coldhex_core STATIC
    core/BulkTransport.cpp
    core/BulkTransport.h
    core/CmsisDapProbe.cpp
    core/CmsisDapProbe.h
    core/CortexMRegisters.h
    core/DapLink.cpp
    core/DapLink.h
    core/ElfImage.cpp
    core/ElfImage.h
    core/ElfSymbolParser.cpp
    core/ElfSymbolParser.h
    core/ElfSymbols.cpp
    core/ElfSymbols.h
    core/Expression.cpp
    core/Expression.h
    core/HidTransport.cpp
    core/HidTransport.h
    core/IDapTransport.h
    core/IProbe.h
    core/Memory.cpp
    core/Memory.h
    core/MockProbe.cpp
    core/MockProbe.h
    core/PlatformFile.cpp
    core/PlatformFile.h
    core/ProbeList.cpp
    core/ProbeList.h
    core/Types.h
    core/ValueFormat.cpp
    core/ValueFormat.h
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

# Threads and widgets. A library, so that the tests can use it.
add_library(coldhex_ui STATIC
    ui/ConsoleDock.cpp
    ui/ConsoleDock.h
    ui/ExpressionEdit.cpp
    ui/ExpressionEdit.h
    ui/MainWindow.cpp
    ui/MainWindow.h
    ui/PlotData.cpp
    ui/PlotData.h
    ui/PlotPanel.cpp
    ui/PlotPanel.h
    ui/PlotView.cpp
    ui/PlotView.h
    ui/SymbolListModel.cpp
    ui/SymbolListModel.h
    ui/Theme.cpp
    ui/Theme.h
    ui/WatchTreeModel.cpp
    ui/WatchTreeModel.h
    ui/WatchView.cpp
    ui/WatchView.h
    worker/ElfLoader.cpp
    worker/ElfLoader.h
    worker/PollingWorker.cpp
    worker/PollingWorker.h
)
set_target_properties(coldhex_ui PROPERTIES AUTOMOC ON)
target_link_libraries(coldhex_ui
    PUBLIC
        coldhex_core
        Qt6::Concurrent
        Qt6::Widgets
)

# Resources belong to the executables: a linker drops them from a static library.
qt_add_executable(coldhex_viewer
    main.cpp
    ../resources/resources.qrc
)
set_target_properties(coldhex_viewer PROPERTIES
    AUTORCC ON
    WIN32_EXECUTABLE ON
)
target_compile_definitions(coldhex_viewer PRIVATE COLDHEX_VERSION="${PROJECT_VERSION}")
target_link_libraries(coldhex_viewer PRIVATE coldhex_ui)

install(TARGETS coldhex_viewer
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
