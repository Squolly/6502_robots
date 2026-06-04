/*
  robot_scavenger.c
  C version of examples/robot_scavenger.asm for cc65.

  Behavior:
  1) Scan for nearby items.
  2) Move to item and grab.
  3) Carry item to bottom-right drop zone and drop.
  4) Random search when no item is visible.
  5) If stuck near edge while carrying, drop and escape left for a few steps.
*/

typedef unsigned char u8;
typedef signed char s8;

enum {
  DIR_UP = 1,
  DIR_RIGHT = 2,
  DIR_DOWN = 3,
  DIR_LEFT = 4
};

enum {
  CMD_MOVE = 0x01,
  CMD_GRAB = 0x02,
  CMD_DROP = 0x04
};

enum {
  STATUS_MOVE_FAILED = 0x01,
  STATUS_DROP_FAILED = 0x04
};

enum {
  ENTITY_ITEM = 2
};

#define DROP_TARGET_X 46u
#define DROP_TARGET_Y 30u

static volatile u8* const MMIO_DIR = (u8*)0xFF00;
static volatile u8* const MMIO_CMD = (u8*)0xFF01;
static volatile u8* const MMIO_STATUS = (u8*)0xFF02;
static volatile u8* const MMIO_POS_X_LO = (u8*)0xFF10;
static volatile u8* const MMIO_POS_Y_LO = (u8*)0xFF12;
static volatile u8* const MMIO_CARRYING = (u8*)0xFF14;
static volatile u8* const MMIO_ITEM_HERE = (u8*)0xFF15;
static volatile u8* const MMIO_RAND0 = (u8*)0xFF24;
static volatile u8* const MMIO_RAND1 = (u8*)0xFF25;
static volatile u8* const MMIO_SCAN_CONTROL = (u8*)0xFF30;
static volatile u8* const MMIO_SCAN_STATUS = (u8*)0xFF31;
static volatile u8* const MMIO_SCAN_RANGE = (u8*)0xFF32;
static volatile u8* const MMIO_SCAN_LATENCY = (u8*)0xFF33;

static volatile u8* const SCAN_PAGE = (u8*)0xFE00;

static u8 found_item;
static s8 target_dx;
static s8 target_dy;
static u8 stuck_ctr;
static u8 escape_ctr;

static void cmd_move(u8 dir) {
  *MMIO_DIR = dir;
  *MMIO_CMD = CMD_MOVE;
  while ((*MMIO_CMD & CMD_MOVE) != 0) {
  }
}

static void cmd_grab(void) {
  *MMIO_CMD = CMD_GRAB;
  while ((*MMIO_CMD & CMD_GRAB) != 0) {
  }
}

static void cmd_drop(void) {
  *MMIO_CMD = CMD_DROP;
  while ((*MMIO_CMD & CMD_DROP) != 0) {
  }
}

static void random_step(void) {
  u8 r = (u8)((*MMIO_RAND0 ^ *MMIO_RAND1) & 0x03);
  cmd_move((u8)(r + 1));
}

static void scan_for_item(void) {
  u8 count;
  u8 i;
  u8 ptr;

  found_item = 0;
  target_dx = 0;
  target_dy = 0;

  *MMIO_SCAN_CONTROL = 1;
  while ((*MMIO_SCAN_STATUS & 0x01) != 0) {
  }

  count = SCAN_PAGE[0];
  ptr = 1;
  for (i = 0; i < count; ++i) {
    if (SCAN_PAGE[ptr] == ENTITY_ITEM) {
      target_dx = (s8)SCAN_PAGE[ptr + 1];
      target_dy = (s8)SCAN_PAGE[ptr + 2];
      found_item = 1;
      return;
    }
    ptr = (u8)(ptr + 4);
  }
}

static void move_towards_rel_target(void) {
  if (target_dx > 0) {
    cmd_move(DIR_RIGHT);
    return;
  }
  if (target_dx < 0) {
    cmd_move(DIR_LEFT);
    return;
  }
  if (target_dy > 0) {
    cmd_move(DIR_DOWN);
    return;
  }
  if (target_dy < 0) {
    cmd_move(DIR_UP);
    return;
  }
}

static void move_to_drop_zone(void) {
  u8 x = *MMIO_POS_X_LO;
  if (x < DROP_TARGET_X) {
    cmd_move(DIR_RIGHT);
    return;
  }
  if (x > DROP_TARGET_X) {
    cmd_move(DIR_LEFT);
    return;
  }

  {
    u8 y = *MMIO_POS_Y_LO;
    if (y < DROP_TARGET_Y) {
      cmd_move(DIR_DOWN);
      return;
    }
    if (y > DROP_TARGET_Y) {
      cmd_move(DIR_UP);
      return;
    }
  }

  cmd_drop();
}

int main(void) {
  *MMIO_SCAN_RANGE = 7;
  *MMIO_SCAN_LATENCY = 10;
  found_item = 0;
  target_dx = 0;
  target_dy = 0;
  stuck_ctr = 0;
  escape_ctr = 0;

  for (;;) {
    if (*MMIO_CARRYING == 0) {
      scan_for_item();
      if (found_item != 0) {
        move_towards_rel_target();
        if (*MMIO_ITEM_HERE != 0) {
          cmd_grab();
        }
      } else {
        random_step();
      }
      continue;
    }

    if (escape_ctr != 0) {
      cmd_move(DIR_LEFT);
      --escape_ctr;
      continue;
    }

    move_to_drop_zone();
    if ((*MMIO_STATUS & (STATUS_MOVE_FAILED | STATUS_DROP_FAILED)) != 0) {
      ++stuck_ctr;
      if (stuck_ctr >= 6) {
        cmd_drop();
        escape_ctr = 6;
        stuck_ctr = 0;
      }
    } else {
      stuck_ctr = 0;
    }
  }
}
