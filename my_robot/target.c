/* C equivalent of my_robot/target.asm for the 6502 robot MMIO. */

#define TARGET_X 3u
#define TARGET_Y 5u

#define DIR_UP 1u
#define DIR_RIGHT 2u
#define DIR_DOWN 3u
#define DIR_LEFT 4u

#define CMD_MOVE 1u

static volatile unsigned char* const REG_DIR = (unsigned char*)0xFF00;
static volatile unsigned char* const REG_CMD = (unsigned char*)0xFF01;
static volatile unsigned char* const REG_POS_X = (unsigned char*)0xFF10;
static volatile unsigned char* const REG_POS_Y = (unsigned char*)0xFF12;
static volatile unsigned char* const REG_SCAN_CMD = (unsigned char*)0xFF30;
static volatile unsigned char* const REG_SCAN_RANGE = (unsigned char*)0xFF32;

static void step_toward_target(void) {
  unsigned char x = *REG_POS_X;
  if (x < TARGET_X) {
    *REG_DIR = DIR_RIGHT;
    *REG_CMD = CMD_MOVE;
    return;
  }
  if (x > TARGET_X) {
    *REG_DIR = DIR_LEFT;
    *REG_CMD = CMD_MOVE;
    return;
  }

  {
    unsigned char y = *REG_POS_Y;
    if (y < TARGET_Y) {
      *REG_DIR = DIR_DOWN;
      *REG_CMD = CMD_MOVE;
      return;
    }
    if (y > TARGET_Y) {
      *REG_DIR = DIR_UP;
      *REG_CMD = CMD_MOVE;
      return;
    }
  }
}

int main(void) {
  for (;;) {
    step_toward_target();
    *REG_SCAN_RANGE = 5u;
    *REG_SCAN_CMD = 1u;
  }
}
