#!/bin/sh
# Rebuilds the .elf files used by the tests. Not part of the normal build.
#
#   GCC      a current arm-none-eabi-gcc, writes DWARF 5 (used: 14.3)
#   GCC_OLD  arm-none-eabi-gcc 10 or older, writes DWARF 4 bit fields (used: 5.4)
#
# On Windows run it from Git Bash.
set -e
cd "$(dirname "$0")"

: "${GCC:?set GCC to a current arm-none-eabi-gcc}"
: "${GCC_OLD:?set GCC_OLD to arm-none-eabi-gcc 10 or older}"

# The prefix map keeps local paths out of the files; GCC_OLD would still store it
# with the other options, so that is turned off. The compiler wants the folder
# as the system writes it, which "pwd -W" gives in Git Bash.
here=$(pwd -W 2>/dev/null || pwd)

target="-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard"
common="$target -Og -ffreestanding -nostdlib -fno-common -gno-record-gcc-switches -fdebug-prefix-map=$here=."
link="-Wl,-z,max-page-size=0x1000 -Wl,--build-id=none -Wl,-Ttext=0x08000000 -Wl,-Tdata=0x20000000 -Wl,-e,Reset_Handler"

"$GCC" $common -std=c11 -gdwarf-5 $link sample.c -o sample.elf
"$GCC_OLD" $common -std=c11 -gdwarf-4 $link sample.c -o sample_dwarf4.elf
"$GCC_OLD" $common -std=c11 -gdwarf-4 $link sample_text.c -o sample_text.elf
"$GCC" $common -std=c++14 -gdwarf-5 -fno-exceptions -fno-rtti \
    -ffunction-sections -fdata-sections -Wl,--gc-sections $link \
    sample_cpp.cpp -o sample_cpp.elf
