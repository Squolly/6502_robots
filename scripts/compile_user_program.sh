#!/usr/bin/env bash
# Compile program.c -> program.bin for a user's robot.
# Usage: ./scripts/compile_user_program.sh [userId|all]
#   userId: 1, 3, 4, 5, 6, etc. Default: 5
#   all: compile all users that have program.c
# Requires: cl65 (cc65) in PATH (e.g. from MSYS2 UCRT64)

set -e

USER_ID="${1:-5}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
BACKEND_DIR="$PROJECT_ROOT/backend"
PROG_DIR="$BACKEND_DIR/backend_data/users/$USER_ID/program"
C_PATH="$PROG_DIR/program.c"
CFG_PATH="$PROG_DIR/program.cfg"
BIN_PATH="$PROG_DIR/program.bin"
LST_PATH="$PROG_DIR/program.lst"
MAP_PATH="$PROG_DIR/program.map"
STARTUP_ASM="$BACKEND_DIR/cc65_startup.s"

if [[ "$USER_ID" == "all" ]]; then
  for uid in 1 3 4 5 6; do
    if [[ -f "$BACKEND_DIR/backend_data/users/$uid/program/program.c" ]]; then
      "$0" "$uid" || exit 1
    fi
  done
  echo "All user programs compiled."
  exit 0
fi

if [[ ! -f "$C_PATH" ]]; then
  echo "Error: $C_PATH not found"
  exit 1
fi

mkdir -p "$PROG_DIR"

# Same linker config as backend storage.ts (RAM $7E00: excludes 0xFE00 scanner, 0xFF00 MMIO)
cat > "$CFG_PATH" << 'CFGEOF'
FEATURES {
    STARTADDRESS: default = $8000;
}
SYMBOLS {
    __STACKSIZE__: value = $0100, type = weak;
}
MEMORY {
    ZP:   file = "", start = $0002, size = $001A, type = rw, define = yes;
    RAM:  file = %O,  start = %S,    size = $7E00, type = rw, define = yes;
}
SEGMENTS {
    ZEROPAGE: load = ZP,  type = zp;
    STARTUP:  load = RAM, type = ro,  optional = yes;
    LOWCODE:  load = RAM, type = ro,  optional = yes;
    CODE:     load = RAM, type = ro,  define = yes;
    RODATA:   load = RAM, type = ro,  define = yes;
    DATA:     load = RAM, type = rw,  define = yes;
    BSS:      load = RAM, type = bss, define = yes;
}
CFGEOF

MY_ROBOT_DIR="$PROJECT_ROOT/my_robot"
cl65 -t none -O -I "$MY_ROBOT_DIR" -C "$CFG_PATH" -l "$LST_PATH" -Wl "-m,$MAP_PATH" -o "$BIN_PATH" "$STARTUP_ASM" "$C_PATH"
node "$SCRIPT_DIR/merge_listing_map.mjs" "$PROG_DIR"
echo "Compiled: $BIN_PATH"
echo "Listing:  $LST_PATH (absolute addresses)"
echo "Map:      $MAP_PATH"
