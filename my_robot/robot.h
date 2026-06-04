/**
 * Robot MMIO Memory Map
 * All addresses for the 6502 robot control interface.
 * Base range: 0xFF00 - 0xFFFF (per-robot, each robot has its own 64KB memory)
 */

#ifndef ROBOT_H
#define ROBOT_H

#include <stdint.h>

/* --- Direction values (MOVE_DIRECTION) --- */
#define DIR_NONE  0u
#define DIR_UP    1u
#define DIR_RIGHT 2u
#define DIR_DOWN  3u
#define DIR_LEFT  4u

/* --- Command bits (COMMAND 0xFF01) --- */
#define CMD_MOVE      (1u << 0)
#define CMD_GRAB      (1u << 1)
#define CMD_DROP      (1u << 2)
#define CMD_WRITE     (1u << 3)
#define CMD_FUNCTION  (1u << 4)
#define CMD_READ      (1u << 5)

/* --- Status bits (STATUS 0xFF02) --- */
#define STATUS_MOVE_FAILED (1u << 0)
#define STATUS_GRAB_FAILED (1u << 1)
#define STATUS_DROP_FAILED (1u << 2)

/* --- Scan control/status bits --- */
#define SCAN_START  (1u << 0)
#define SCAN_BUSY   (1u << 0)
#define SCAN_READY  (1u << 1)

/* --- Entity IDs (scanner / DumbBot scan) --- */
#define ENTITY_ROBOT 1u
#define ENTITY_ITEM  2u
#define ENTITY_WALL  3u
#define ITEM_TYPE_ROBOT ENTITY_ROBOT
#define ITEM_TYPE_ITEM  ENTITY_ITEM
#define ITEM_TYPE_WALL  ENTITY_WALL

/* --- DumbBot scan mask bits --- */
#define MASK_ROBOT (1u << 0)
#define MASK_ITEM  (1u << 1)
#define MASK_WALL  (1u << 2)
#define MASK_ALL   0x07u

/* --- DumbBot commands (FUNCTION 7, FF61) --- */
#define DUMBBOT_CMD_UP    1u
#define DUMBBOT_CMD_RIGHT 2u
#define DUMBBOT_CMD_DOWN  3u
#define DUMBBOT_CMD_LEFT  4u
#define DUMBBOT_CMD_GRAB  5u
#define DUMBBOT_CMD_DROP  6u
#define DUMBBOT_CMD_WRITE 7u
#define DUMBBOT_CMD_SCAN  8u
#define DUMBBOT_CMD_READ  9u

/* --- Tiny bot types (FUNCTION 8 buy, FF61) --- */
#define TINY_TYPE_DUMBBOT  1u
#define TINY_TYPE_SIMPLEBOT 2u
#define TINY_TYPE_FORKBOT  3u

/* --- Function selector values (FUNCTION_ARG 0xFF5F) --- */
#define FUNC_DEPLOY_SOLAR  0u
#define FUNC_STOW_SOLAR    1u
#define FUNC_SLEEP         2u
#define FUNC_WAKE          3u
#define FUNC_LEGACY_NOOP   4u
#define FUNC_WRITE_MEM     5u
#define FUNC_DEPLOY        6u
#define FUNC_SEND_CMD      7u
#define FUNC_BUY           8u
#define FUNC_SELL          9u
#define FUNC_QUERY         10u

/* --- Return codes (FF70) --- */
#define RET_OK              0u
#define RET_INSUFFICIENT    1u
#define RET_INVALID_TYPE    2u
#define RET_INVALID_BOT_ID  3u
#define RET_NOTHING_TO_SELL 4u
#define RET_SLOT_OCCUPIED   5u

/* --- 6502 interrupt prologue/epilogue (must use macros, no JSR, so stack stays correct) --- */
#define IRQ_SAVE_REGS() do { \
    __asm__("sei"); \
    __asm__("pha"); __asm__("txa"); __asm__("pha"); __asm__("tya"); __asm__("pha"); \
} while (0)
#define IRQ_RESTORE_REGS() do { \
    __asm__("pla"); __asm__("tay"); __asm__("pla"); __asm__("tax"); __asm__("pla"); \
} while (0)

/* ========== MMIO Register Addresses ========== */

#define ADDR_MOVE_DIRECTION  0xFF00u
#define ADDR_COMMAND         0xFF01u
#define ADDR_STATUS          0xFF02u

#define ADDR_POS_X_LO        0xFF10u
#define ADDR_POS_X_HI        0xFF11u
#define ADDR_POS_Y_LO        0xFF12u
#define ADDR_POS_Y_HI        0xFF13u
#define ADDR_CARRYING        0xFF14u
#define ADDR_ITEM_HERE       0xFF15u
#define ADDR_BATTERY_LO      0xFF16u
#define ADDR_BATTERY_HI      0xFF17u
#define ADDR_DAYLIGHT        0xFF18u

#define ADDR_WAKE_HANDLER_LO 0xFF1Au
#define ADDR_WAKE_HANDLER_HI 0xFF1Bu

#define ADDR_TIMER_MS_0      0xFF20u
#define ADDR_TIMER_MS_1      0xFF21u
#define ADDR_TIMER_MS_2      0xFF22u
#define ADDR_TIMER_MS_3      0xFF23u
#define ADDR_RAND_0          0xFF24u
#define ADDR_RAND_1          0xFF25u
#define ADDR_SCORE_LO        0xFF26u
#define ADDR_SCORE_HI        0xFF27u

#define ADDR_SCAN_CONTROL    0xFF30u
#define ADDR_SCAN_STATUS     0xFF31u
#define ADDR_SCAN_RANGE      0xFF32u
#define ADDR_SCAN_LATENCY    0xFF33u
#define ADDR_SCAN_REMAIN_LO  0xFF34u
#define ADDR_SCAN_REMAIN_HI  0xFF35u

/* Debug/viewer region (0xFF40-0xFF4F) - optional, for debug display */
#define ADDR_DEBUG_BASE      0xFF40u

#define ADDR_FUNCTION_ARG    0xFF5Fu
#define ADDR_SYS_ARG0        0xFF60u
#define ADDR_SYS_ARG1        0xFF61u
#define ADDR_SYS_ARG2        0xFF62u
#define ADDR_SYS_ARG3        0xFF63u
#define ADDR_SYS_ARG4        0xFF64u
#define ADDR_SYS_ARG5        0xFF65u
#define ADDR_SYS_ARG6        0xFF66u
#define ADDR_SYS_ARG7        0xFF67u
#define ADDR_SYS_ARG8        0xFF68u
#define ADDR_SYS_ARG9        0xFF69u
#define ADDR_SYS_ARGA        0xFF6Au
#define ADDR_SYS_ARGB        0xFF6Bu
#define ADDR_SYS_ARGC        0xFF6Cu
#define ADDR_SYS_ARGD        0xFF6Du
#define ADDR_SYS_ARGE        0xFF6Eu
#define ADDR_SYS_ARGF        0xFF6Fu

#define ADDR_SYS_RETURN0     0xFF70u
#define ADDR_SYS_RETURN1     0xFF71u
#define ADDR_SYS_RETURN2     0xFF72u
#define ADDR_SYS_RETURN3     0xFF73u
#define ADDR_SYS_RETURN4     0xFF74u
#define ADDR_SYS_RETURN5     0xFF75u
#define ADDR_SYS_RETURN6     0xFF76u
#define ADDR_SYS_RETURN7     0xFF77u
#define ADDR_SYS_RETURN8     0xFF78u
#define ADDR_SYS_RETURN9     0xFF79u
#define ADDR_SYS_RETURNA     0xFF7Au
#define ADDR_SYS_RETURNB     0xFF7Bu
#define ADDR_SYS_RETURNC     0xFF7Cu
#define ADDR_SYS_RETURND     0xFF7Du
#define ADDR_SYS_RETURNE     0xFF7Eu
#define ADDR_SYS_RETURNF     0xFF7Fu

#define ADDR_ROBOT_MODE      0xFF66u  /* 0=parent, 1=child (ForkBot) */

#define ADDR_LV_HANDLER_LO   0xFFF0u
#define ADDR_LV_HANDLER_HI   0xFFF1u
#define ADDR_LV_THRESHOLD_LO 0xFFF2u
#define ADDR_LV_THRESHOLD_HI 0xFFF3u

/* --- Scanner result page (0xFE00 - 0xFEFF) --- */
#define ADDR_SCAN_COUNT      0xFE00u
#define ADDR_SCAN_PAGE       0xFE01u  /* entries: [id][rel_x][rel_y][param] */

/* ========== Volatile register pointers (for C code) ========== */

typedef unsigned char u8;
typedef signed char s8;

static volatile u8* const REG_MOVE_DIRECTION = (u8*)ADDR_MOVE_DIRECTION;
static volatile u8* const REG_COMMAND       = (u8*)ADDR_COMMAND;
static volatile u8* const REG_STATUS        = (u8*)ADDR_STATUS;

static volatile u8* const REG_POS_X_LO         = (u8*)ADDR_POS_X_LO;
static volatile u8* const REG_POS_X_HI         = (u8*)ADDR_POS_X_HI;
static volatile u8* const REG_POS_Y_LO         = (u8*)ADDR_POS_Y_LO;
static volatile u8* const REG_POS_Y_HI         = (u8*)ADDR_POS_Y_HI;
static volatile u8* const REG_CARRYING         = (u8*)ADDR_CARRYING;
static volatile u8* const REG_ITEM_HERE        = (u8*)ADDR_ITEM_HERE;
static volatile u8* const REG_BATTERY_LO       = (u8*)ADDR_BATTERY_LO;
static volatile u8* const REG_BATTERY_HI       = (u8*)ADDR_BATTERY_HI;
static volatile u8* const REG_DAYLIGHT        = (u8*)ADDR_DAYLIGHT;

static volatile u8* const REG_WAKE_HANDLER_LO = (u8*)ADDR_WAKE_HANDLER_LO;
static volatile u8* const REG_WAKE_HANDLER_HI = (u8*)ADDR_WAKE_HANDLER_HI;

static volatile u8* const REG_TIMER_MS_0 = (u8*)ADDR_TIMER_MS_0;
static volatile u8* const REG_TIMER_MS_1 = (u8*)ADDR_TIMER_MS_1;
static volatile u8* const REG_TIMER_MS_2 = (u8*)ADDR_TIMER_MS_2;
static volatile u8* const REG_TIMER_MS_3 = (u8*)ADDR_TIMER_MS_3;
static volatile u8* const REG_RAND_0    = (u8*)ADDR_RAND_0;
static volatile u8* const REG_RAND_1    = (u8*)ADDR_RAND_1;
static volatile u8* const REG_SCORE_LO  = (u8*)ADDR_SCORE_LO;
static volatile u8* const REG_SCORE_HI  = (u8*)ADDR_SCORE_HI;

static volatile u8* const REG_SCAN_CONTROL   = (u8*)ADDR_SCAN_CONTROL;
static volatile u8* const REG_SCAN_STATUS    = (u8*)ADDR_SCAN_STATUS;
static volatile u8* const REG_SCAN_RANGE     = (u8*)ADDR_SCAN_RANGE;
static volatile u8* const REG_SCAN_LATENCY   = (u8*)ADDR_SCAN_LATENCY;
static volatile u8* const REG_SCAN_REMAIN_LO = (u8*)ADDR_SCAN_REMAIN_LO;
static volatile u8* const REG_SCAN_REMAIN_HI = (u8*)ADDR_SCAN_REMAIN_HI;

static volatile u8* const REG_DEBUG = (u8*)ADDR_DEBUG_BASE;

static volatile u8* const REG_FUNCTION_ARG = (u8*)ADDR_FUNCTION_ARG;
static volatile u8* const REG_SYS_ARG0     = (u8*)ADDR_SYS_ARG0;
static volatile u8* const REG_SYS_ARG1     = (u8*)ADDR_SYS_ARG1;
static volatile u8* const REG_SYS_ARG2     = (u8*)ADDR_SYS_ARG2;
static volatile u8* const REG_SYS_ARG3     = (u8*)ADDR_SYS_ARG3;
static volatile u8* const REG_SYS_ARG4     = (u8*)ADDR_SYS_ARG4;
static volatile u8* const REG_SYS_ARG5     = (u8*)ADDR_SYS_ARG5;

static volatile u8* const REG_SYS_RETURN0 = (u8*)ADDR_SYS_RETURN0;
static volatile u8* const REG_SYS_RETURN1 = (u8*)ADDR_SYS_RETURN1;
static volatile u8* const REG_SYS_RETURN2 = (u8*)ADDR_SYS_RETURN2;
static volatile u8* const REG_SYS_RETURN3 = (u8*)ADDR_SYS_RETURN3;
static volatile u8* const REG_SYS_RETURN4 = (u8*)ADDR_SYS_RETURN4;
static volatile u8* const REG_SYS_RETURN5 = (u8*)ADDR_SYS_RETURN5;
static volatile u8* const REG_SYS_RETURN6 = (u8*)ADDR_SYS_RETURN6;
static volatile u8* const REG_SYS_RETURN7 = (u8*)ADDR_SYS_RETURN7;

static volatile u8* const REG_LV_HANDLER_LO   = (u8*)ADDR_LV_HANDLER_LO;
static volatile u8* const REG_LV_HANDLER_HI   = (u8*)ADDR_LV_HANDLER_HI;
static volatile u8* const REG_LV_THRESHOLD_LO = (u8*)ADDR_LV_THRESHOLD_LO;
static volatile u8* const REG_LV_THRESHOLD_HI  = (u8*)ADDR_LV_THRESHOLD_HI;

#define REG_LOW_BATTERY_HANDLER_LO   REG_LV_HANDLER_LO
#define REG_LOW_BATTERY_HANDLER_HI   REG_LV_HANDLER_HI
#define REG_LOW_BATTERY_THRESHOLD_LO REG_LV_THRESHOLD_LO
#define REG_LOW_BATTERY_THRESHOLD_HI REG_LV_THRESHOLD_HI

static volatile u8* const REG_SCAN_COUNT = (u8*)ADDR_SCAN_COUNT;

/* Scanner page entry: [id][rel_x][rel_y][param] */
typedef struct ScanItem {
    u8 id;
    s8 rel_x;
    s8 rel_y;
    u8 param;
} ScanItem;
static volatile ScanItem* const SCAN_PAGE = (volatile ScanItem*)ADDR_SCAN_PAGE;

/* --- Aliases for backward compatibility --- */
#define REG_DIR         REG_MOVE_DIRECTION
#define REG_CMD         REG_COMMAND
#define REG_POS_X       REG_POS_X_LO
#define REG_POS_Y       REG_POS_Y_LO
#define REG_ARG         REG_SYS_ARG0
#define REG_RETURN      REG_SYS_RETURN0
#define REG_RAND        REG_RAND_0
#define TIMER_MS        REG_TIMER_MS_0
#define REG_SCAN_CTRL    REG_SCAN_CONTROL
#define REG_SCAN_TIMEOUT REG_SCAN_REMAIN_LO

#define SCAN_FOUND REG_SCAN_COUNT

#endif /* ROBOT_H */
