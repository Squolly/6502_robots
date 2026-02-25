#!/usr/bin/env bash
# Compile program.c -> program.bin for a user's robot.
# Usage: ./scripts/compile_user_program.sh [userId]
# Default userId: 5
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
STARTUP_ASM="$BACKEND_DIR/cc65_startup.s"

if [[ ! -f "$C_PATH" ]]; then
  echo "Error: $C_PATH not found"
  exit 1
fi

mkdir -p "$PROG_DIR"

# Same linker config as backend storage.ts
cat > "$CFG_PATH" << 'CFGEOF'
FEATURES {
    STARTADDRESS: default = $8000;
}
SYMBOLS {
    __STACKSIZE__: value = $0100, type = weak;
}
MEMORY {
    ZP:   file = "", start = $0002, size = $001A, type = rw, define = yes;
    RAM:  file = %O,  start = %S,    size = $8000, type = rw, define = yes;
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

cl65 -t none -O -C "$CFG_PATH" -o "$BIN_PATH" "$STARTUP_ASM" "$C_PATH"
echo "Compiled: $BIN_PATH"
