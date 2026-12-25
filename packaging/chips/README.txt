ColdHex Viewer looks here for the registers of chips when it starts.

Put the SVD file of your chip into this folder, for example MyChip.svd, and
start the program again. Then type the name of the file, without .svd, into the
Chip line. The vendor of the chip ships the SVD file in its CMSIS pack.

A file chips.db holds the descriptions of many chips at once. See the README of
the project for how to make it.
