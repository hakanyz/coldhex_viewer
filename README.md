# ColdHex Viewer

Live watch for ARM Cortex-M targets. ColdHex Viewer reads the variables of a
running program over SWD, without stopping the core, and shows them in a table
and in graphs.

## Features

- Loads the variables from firmware with debug information (`.elf`, `.axf`,
  `.out`): structures, arrays, enumerations and bit fields
- Shows `char` arrays as text
- Changes values while the program runs, and confirms each change
- Calculated rows, such as `error = g_motor.target - g_motor.speed`
- Live graphs with shared or separate scales, line styles and markers, and
  export to CSV
- Samples plotted values up to 1000 times per second and faster, depending on
  the probe
- Shows and plots the registers of the chip by name, down to single bits, with
  the SVD file of its vendor
- Remembers the watch list and graphs of each program
- Warns when the program in the target is not the loaded file
- Connects again by itself after a lost connection
- A mock probe to try the program without hardware

## Supported hardware

- **Probes:** CMSIS-DAP v2 (USB bulk) and v1 (HID). Tested with ColdHex Link, a
  v2 probe; v1 is not tested on real hardware yet. J-Link and ST-LINK are not
  supported.
- **Targets:** Cortex-M chips with their memory at access port 0. Tested with
  STM32F407.

## Install

Download the package from the
[releases page](https://github.com/hakanyz/coldhex_viewer/releases).

### Windows 10 and 11, 64-bit

- `coldhex-viewer-<version>-windows-x64-setup.exe` installs the program to
  `Program Files`, with a Start menu entry. It asks for administrator rights.
- `coldhex-viewer-<version>-windows-x64.zip` works without installing. Extract
  the whole folder and start `coldhex_viewer.exe` in it.

The program is not digitally signed, so Windows may warn about an unknown
publisher.

### Debian 12 and newer, 64-bit

```sh
sudo apt install ./coldhex-viewer_<version>_amd64.deb
```

The package also installs the udev rule that gives the logged-in user access to
CMSIS-DAP probes. If a probe is not found, plug it in again.

## Use

1. Build the firmware with debug information (`-g`).
2. Open its `.elf` or `.axf` file.
3. Add variables to the watch list.
4. Choose the probe and the SWD clock, then connect.

Only one program can use a probe at a time: close the debug session of the IDE
first.

In a graph:

| Action | Effect |
|---|---|
| Wheel, drag | Zoom and move the time |
| Double click | Back to the latest samples |
| Ctrl + wheel, Ctrl + drag | Zoom and move the values |
| Drag the value axis | Stretch the values; double click for automatic |
| Right click | Fixed range, show variables together |
| Point at a name | Highlight its line |

Click the line in the Plot column to change its color, style and marker.

## Registers

To see the registers of your chip by name, type the name of the chip into the
**Chip** line and pick registers in the **Registers** tab. This is optional.

The program knows the chips that are in its `chips` folder, which is beside the
program on Windows and `/usr/share/coldhex-viewer/chips` on Linux:

- `NAME.svd` is the description of one chip. Vendors ship it in the CMSIS pack of
  the chip. Copy it into the folder and start the program again.
- `chips.db` holds the chips of all vendors. The descriptions have the licenses of
  their vendors, so this file is not part of the published packages. Make it once
  for yourself, it needs the internet and about an hour:

  ```sh
  python tools/build_chip_database.py docs/chips/chips.db
  ```

  Programs and packages built after that contain it.

Registers are only read, never written, and only those in the watch list. Even
reading can change something: it takes a received byte out of a serial port, for
example. Many SVD files do not tell this, so add such registers with care.

## Known limits

- Values larger than 32 bits and structures are read in several steps, so the
  program may change them in between.
- Compressed debug sections (`gcc -gz`) are not supported.
- The program cannot halt, step or flash the target.

## Build from source

Needed: CMake 3.20, a C++20 compiler (GCC 12 or newer) and Qt 6.4 or newer. The
other libraries are downloaded and built by CMake.

On Debian 12:

```sh
sudo apt install git g++ cmake ninja-build pkg-config qt6-base-dev libgl1-mesa-dev libudev-dev
```

Then:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
```

`cpack` in the `build` folder makes the packages. The Windows installer needs
CMake 3.27 and Inno Setup 6 with its folder in `PATH`; `cpack -G ZIP` makes only
the zip. The Debian package needs `dpkg-dev` and `file`.

## License

GNU General Public License, version 3; see [LICENSE](LICENSE). The licenses of
the libraries are listed in [THIRD-PARTY.txt](packaging/THIRD-PARTY.txt).
