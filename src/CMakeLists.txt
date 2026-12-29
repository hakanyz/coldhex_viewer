# Core layer: no Qt dependency, so it can be tested headless.
add_library(coldhex_core STATIC
    core/AssemblyListing.cpp
    core/AssemblyListing.h
    core/BulkTransport.cpp
    core/BulkTransport.h
    core/CmsisDapProbe.cpp
    core/CmsisDapProbe.h
    core/CortexMRegisters.h
    core/CpuControl.cpp
    core/CpuControl.h
    core/CpuStepper.cpp
    core/CpuStepper.h
    core/DapLink.cpp
    core/DapLink.h
    core/Disassembler.cpp
    core/Disassembler.h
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
    core/PlatformTime.cpp
    core/PlatformTime.h
    core/ProbeList.cpp
    core/ProbeList.h
    core/Registers.h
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
        capstone_static
)

# Threads and widgets. A library, so that the tests can use it.
add_library(coldhex_ui STATIC
    ui/AssemblyModel.cpp
    ui/AssemblyModel.h
    ui/AssemblyView.cpp
    ui/AssemblyView.h
    ui/BreakpointList.cpp
    ui/BreakpointList.h
    ui/BreakpointModel.cpp
    ui/BreakpointModel.h
    ui/ChipListModel.h
    ui/CodeView.cpp
    ui/CodeView.h
    ui/ConsoleDock.cpp
    ui/ConsoleDock.h
    ui/CpuRegisterModel.cpp
    ui/CpuRegisterModel.h
    ui/ExpressionEdit.cpp
    ui/ExpressionEdit.h
    ui/MainWindow.cpp
    ui/MainWindow.h
    ui/MeasureModel.cpp
    ui/MeasureModel.h
    ui/PlotData.cpp
    ui/PlotData.h
    ui/PlotPanel.cpp
    ui/PlotPanel.h
    ui/PlotStyle.cpp
    ui/PlotStyle.h
    ui/PlotView.cpp
    ui/PlotView.h
    ui/RegisterModel.cpp
    ui/RegisterModel.h
    ui/SettingsStore.cpp
    ui/SettingsStore.h
    ui/SourceFileModel.cpp
    ui/SourceFileModel.h
    ui/SourceFinder.cpp
    ui/SourceFinder.h
    ui/SourcePanel.cpp
    ui/SourcePanel.h
    ui/SourcePart.cpp
    ui/SourcePart.h
    ui/SymbolListModel.cpp
    ui/SymbolListModel.h
    ui/Theme.cpp
    ui/Theme.h
    ui/WatchTreeModel.cpp
    ui/WatchTreeModel.h
    ui/WatchView.cpp
    ui/WatchView.h
    worker/ChipDatabase.cpp
    worker/ChipDatabase.h
    worker/ElfLoader.cpp
    worker/ElfLoader.h
    worker/PollingWorker.cpp
    worker/PollingWorker.h
    worker/SvdReader.cpp
    worker/SvdReader.h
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

# Icon and version of the .exe file
if(WIN32)
    enable_language(RC)
    string(REPLACE "." "," version_numbers "${PROJECT_VERSION}")
    configure_file("${PROJECT_SOURCE_DIR}/packaging/windows/coldhex-viewer.rc.in"
        coldhex-viewer.rc @ONLY)
    target_sources(coldhex_viewer PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/coldhex-viewer.rc")
endif()
