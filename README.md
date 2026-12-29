# ColdHex Viewer

[![Release](https://img.shields.io/github/v/release/hakanyz/coldhex_viewer)](https://github.com/hakanyz/coldhex_viewer/releases/latest)
[![CI](https://github.com/hakanyz/coldhex_viewer/actions/workflows/ci.yml/badge.svg)](https://github.com/hakanyz/coldhex_viewer/actions/workflows/ci.yml)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux-blue)
[![License](https://img.shields.io/github/license/hakanyz/coldhex_viewer)](LICENSE)

**See inside a running ARM Cortex-M, without stopping it.** ColdHex Viewer reads
the variables and registers of your firmware over SWD while the core runs, and
shows them in a table and in live graphs. Open the `.elf` file and connect: no
project, no changes to the firmware and no serial port are needed. When you want, it
also stops the program at a breakpoint and goes through the code step by step.

![Watch list and live graphs of a running STM32F407](images/live-watch.png)

All pictures show real values from an STM32F407, read with a CMSIS-DAP probe.

[Download](https://github.com/hakanyz/coldhex_viewer/releases/latest) ·
[Install](#install) · [Use](#use) · [Registers](#registers) ·
[Build from source](#build-from-source)

## Features

**Watch**

- Loads the variables from firmware with debug information (`.elf`, `.axf`,
  `.out`): structures, arrays, enumerations and bit fields
- Shows `char` arrays as text
- Changes values while the program runs, and confirms each change
- Calculated rows, such as `error = g_motor.target - g_motor.speed`
- Shows and plots the registers of the chip by name, down to single bits, with
  the SVD file of its vendor

**Plot**

- Live graphs with shared or separate scales, line styles and markers
- Samples plotted values up to 1000 times per second and faster, depending on
  the probe
- Measures times and values with lines, as an oscilloscope does, and shows
  frequency, pulse width, duty and RMS
- Moves the graphs to a window of their own, for a second screen
- Exports the samples to CSV

**Control**

- Starts, pauses and stops the program in the target, only when you ask for it
- Shows the source code and the line where the program is paused, with several files
  side by side or in a window of their own
- Stops at breakpoints in any file of the program, and goes on line by line
- Shows the assembly of the program with its C lines, and the registers of the
  processor
- Removes its breakpoints and lets the program run again before it disconnects

**Work without worries**

- Loads the file again after every build and keeps the watch list
- Remembers the watch list and graphs of each program
- Warns when the program in the target is not the loaded file
- Connects again by itself after a lost connection
- Works offline
- A mock probe to try the program without hardware

### Fast enough for short events

One second of a running program: a 50 Hz sine, a pulse of only 2 ms, and the angle
of a simulated encoder. The lines A and B measure times, Y1 and Y2 measure values,
and the table shows the results.

![A 50 Hz sine and a 2 ms pulse, measured with lines in the graph](images/fast-plot.png)

### Source code beside the values

A click beside a line number sets a breakpoint. Here the program has just stopped at
one: its line is marked, the values stay as they were, and the graphs become flat. See
[Source code and breakpoints](#source-code-and-breakpoints).

![A program stopped at a breakpoint, with its source code, values and graphs](images/source.png)

### Down to single instructions

**Assembly** shows what the compiler made of each C line. Here the program went on by
single instructions inside line 313: the CPU tab marks the registers that the last one
changed, and tells what the values mean.

![Assembly with C lines, and the registers of the processor](images/assembly.png)

### Graphs in their own window

**Own window** separates the graphs from the watch list, so both have enough space.
Close the window to put them back.

![The graphs in their own window, in front of the watch list](images/own-window.png)

### Registers by name

The counter of a timer and the signal it makes, with the bits of its control
register. See [Registers](#registers) for the setup.

![Registers of a timer with their bits and a graph](images/registers.png)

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

### Start, pause and stop

Connecting does not disturb the program in the target, unless you choose something
else in **On connect**:

| On connect | Effect |
|---|---|
| Keep running | The program is not touched |
| Pause | It is held where it is |
| Stop at the beginning | The chip is reset and waits before its first instruction |

These buttons control the program, and the status bar shows its state as read from
the chip:

| Button | Key | Effect |
|---|---|---|
| Connect | F1 | Connect to the target |
| Disconnect | F2 | Disconnect; a program that is held runs again |
| Start / Resume | F5 | Run from the beginning, or go on after a pause |
| Pause | F6 | Hold the program where it is |
| Stop | F7 | Reset the chip and hold it at the beginning of its program |
| Step over | F10 | Go to the next line, without entering the functions it calls |
| Step into | F11 | Go to the next line, also in a function that is called |
| Step out | Ctrl+F11 | Go on until this function returns |

**Be careful with motors and power stages.** While the program is paused, its
control loops and protections stand still, but the hardware of the chip goes on:
outputs keep their level and a running PWM continues. Stop resets the chip, so its
pins are as after switching on. A warning asks before the first Pause or Stop of
each connection, and before the first breakpoint. It can be turned off there, and on
again in the **Target** menu.

- If the probe is unplugged while the program is held, it stays held until the
  connection is back or the board is reset.
- A watchdog can reset the chip during a pause. The console tells about it.
- After Stop, variables show their last values until Start, because a reset does
  not clear the RAM.

**Target > Pause reading** stops only the update of the values; the program in the
target keeps running. Ctrl+R loads the `.elf` file again, which also happens by
itself after every build.

### Source code and breakpoints

The **Files** tab lists the files that are in the program, by folder and with their
functions. Type a part of a name to find a file or function, and click it to open
the code. It is only shown, not edited.

The **Source** button shows and hides the code beside the watch list, and **Own
window** moves it to a window of its own, for example on a second screen. When the
program is paused, its line is marked. The place in the status bar, such as
`Paused at main.c:257`, is a link to that line.

| Action | Effect |
|---|---|
| Click beside a line number | Set or remove a breakpoint |
| Right click on a file tab | **Split right**, **Split down** or **Close split** |
| Ctrl+F | Find text in the file |
| F3, Shift+F3 | Next and previous match |

Up to six files are visible at once, in two rows with up to three parts each. The
same file can be in several parts, to see two of its places. A new file opens in the
part you clicked last, which has the blue line on its tab.

A small dot marks the lines where a breakpoint can be; the others have no code. The
program stops before it executes the line, and Resume goes on. The button above the
code lists the breakpoints of all files.

- A chip has only a few breakpoints, usually 6 on a Cortex-M4. Step over and Step out
  need a free one for a moment.
- The program really runs during a step, together with its interrupts. If a called
  function takes long, Pause stops it there.
- A step ends after half a second in a line that waits in a loop, such as
  `while (!ready);`.
- After connecting, your breakpoints are off and shown as empty circles, so that an
  old one cannot stop a motor by surprise. Click one to turn it on, or use the list.
- If the probe is unplugged, breakpoints can stay in the chip until the connection is
  back or the board is switched off.
- **Assembly** opens the machine code of the program in a tab beside the file, with the
  C lines above their instructions. While it is in front, a step is one instruction. The
  **CPU** tab on the left shows the registers and what their values mean, and marks
  those that the last step changed. They are not written.
- With optimization (`-O1` and higher), the compiler moves and removes lines. Then
  the marked line can jump, and some lines cannot have a breakpoint.
- If a file is not found, for example because the program was built on another
  computer, **Find it...** asks where it is. The other files of the project are then
  found, too.

### Graphs

| Action | Effect |
|---|---|
| Wheel, drag | Zoom and move the time |
| Double click | Back to the latest samples |
| Ctrl + wheel, Ctrl + drag | Zoom and move the values |
| Drag the value axis | Stretch the values; double click for automatic |
| Right click | Fixed range, show variables together, show one graph alone |
| Point at a name | Highlight its line |

Click the line in the Plot column to change its color, style and marker.

**Measure** shows two lines, A and B, and a table with the values at and between
them. Drag a line or its letter. While the graph is live, the lines stay in
their place on the screen; when it is stopped, they stay at their time. The arrow
beside **Measure** chooses the columns, and a click on `B − A` another
calculation. **Value lines** adds two horizontal lines to each graph, Y1 and Y2, and
shows their values and the difference ΔY.

Frequency, period, pulse width and duty are averages of the complete periods
between A and B. They need at least four samples per period; `–` means that there
is no reliable result.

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
- ColdHex Viewer cannot write to the Flash of the target.
- Local variables of functions and the call stack are not shown.
- Breakpoints are only possible in Flash on a Cortex-M0, M3 and M4.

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
