# Third-party libraries, built from source as static libraries.
# Every platform uses the same pinned version; commits are used instead of tags
# because a tag can be moved.

include(FetchContent)

# Dependency sources are pinned, so there is nothing to update on reconfigure.
set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

# libdwarf: ELF and DWARF reader.
# Decompression would pull in zlib and zstd, so compressed debug sections
# (gcc -gz) are not supported.
set(ENABLE_DECOMPRESSION OFF CACHE BOOL "" FORCE)
set(BUILD_DWARFDUMP OFF CACHE BOOL "" FORCE)
FetchContent_Declare(libdwarf
    GIT_REPOSITORY https://github.com/davea42/libdwarf-code.git
    GIT_TAG 9fe92456533379acb87f11ce6fe00ff9f7bfbe18 # v2.3.4
)

# hidapi: CMSIS-DAP v1 (HID). Uses hidraw on Linux.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(HIDAPI_WITH_LIBUSB OFF CACHE BOOL "" FORCE)
set(HIDAPI_WITH_TESTS OFF CACHE BOOL "" FORCE)
set(HIDAPI_BUILD_HIDTEST OFF CACHE BOOL "" FORCE)
set(HIDAPI_BUILD_PP_DATA_DUMP OFF CACHE BOOL "" FORCE)
FetchContent_Declare(hidapi
    GIT_REPOSITORY https://github.com/libusb/hidapi.git
    GIT_TAG d6b2a974608dec3b76fb1e36c189f22b9cf3650c # 0.15.0
)

# libusb: CMSIS-DAP v2 (bulk endpoints).
set(LIBUSB_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(LIBUSB_INSTALL_TARGETS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(libusb
    GIT_REPOSITORY https://github.com/libusb/libusb-cmake.git
    GIT_TAG c8477c10ac2ac6b1718d4d498e102b9f18b776f5 # 1.0.30
)

# Capstone: turns machine code into assembly. Only ARM is needed.
set(CAPSTONE_ARCHITECTURE_DEFAULT OFF CACHE BOOL "" FORCE)
set(CAPSTONE_ARM_SUPPORT ON CACHE BOOL "" FORCE)
set(CAPSTONE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CAPSTONE_BUILD_CSTOOL OFF CACHE BOOL "" FORCE)
set(CAPSTONE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(capstone
    GIT_REPOSITORY https://github.com/capstone-engine/capstone.git
    GIT_TAG 022575848782a4801fd150fdbc927effcbca0864 # 5.0.9
)

FetchContent_MakeAvailable(libdwarf hidapi libusb capstone)

target_compile_options(capstone PRIVATE -w) # hundreds of warnings

# Build only what the application links; skip unused targets and install rules.
foreach(dependency IN ITEMS libdwarf hidapi libusb capstone)
    set_property(DIRECTORY "${${dependency}_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL ON)
endforeach()
