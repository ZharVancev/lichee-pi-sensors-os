#!/bin/sh
BOARD_DIR="$(dirname $0)"
MKIMAGE=${HOST_DIR}/bin/mkimage

$MKIMAGE -C none -A arm -T script -d board/sipeed/licheepi_zero/boot.cmd ${BINARIES_DIR}/boot.scr
