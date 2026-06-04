/* C equivalent of my_robot/target.asm for the 6502 robot MMIO. */

#include "robot.h"

#define TARGET_X 3u
#define TARGET_Y 5u

static u8 state;

enum {
    STATE_SEARCH=0, 
    STATE_GATHER, 
    STATE_PICKUP, 
    STATE_BRINGBACK
};

static u8 step_toward_target(u8 target_x, u8 target_y) {
  u8 x = *REG_POS_X;
  if (x < target_x) {
    *REG_DIR = DIR_RIGHT;
    *REG_CMD = CMD_MOVE;
    return 0;
  }
  if (x > target_x) {
    *REG_DIR = DIR_LEFT;
    *REG_CMD = CMD_MOVE;
    return 0;
  }

  {
    u8 y = *REG_POS_Y;
    if (y < target_y) {
      *REG_DIR = DIR_DOWN;
      *REG_CMD = CMD_MOVE;
      return 0;
    }
    if (y > target_y) {
      *REG_DIR = DIR_UP;
      *REG_CMD = CMD_MOVE;
      return 0;
    }
  }

  // reached position!
  return 1; 
}

// global helper variables 
u8 get_item_x = 0; 
u8 get_item_y = 0; 
u8 slot_no = 0; 
u8 rand_target_search_x = 0; 
u8 rand_target_search_y = 0; 
u8 toggler = 0; 
u8 stall; 
u8 last_x; 
u8 last_y; 
u8 tmp_1; 
u8 tmp_2; 
u8 scan = 0; 
u8 exit_x = 0; 
u8 tiny_bot_status = 1; 
u8 tiny_bot_state = 0; 

// we currently do not know of an item 
static void search_item(void) {
    u8 num_found; 
    u8 i; 
    u8 a; 
    u8 r1; 
    u8 r2; 
    u8 ax; 
    u8 ay; 
    u8 blocked; 

    REG_DEBUG[0] = REG_RAND[0]; 
    REG_DEBUG[1] = REG_RAND[1]; 



    // 1. scan: is an item in sight? 
    *REG_SCAN_CTRL = 1; 
    
    // wait till scan done
    while ((*REG_SCAN_STATUS & 0x1) != 0) {}

    // look through the scan results for an item 
    num_found = *SCAN_FOUND; 

    for(i=0; i<num_found; ++i) {
        blocked = 0; 
        if(SCAN_PAGE[i].id == ITEM_TYPE_ITEM) {
            // we cound an item, store its coordinates as new target
            // 1. calculate absolute coordinate 
            get_item_x = SCAN_PAGE[i].rel_x + *REG_POS_X; 
            get_item_y = SCAN_PAGE[i].rel_y + *REG_POS_Y;

            // check if robot already on the item position, if so, ignore 
            for(a=0; a<num_found; ++a) {
                if(a == i) {
                    continue; // skip same item 
                }
                ax = SCAN_PAGE[a].rel_x + *REG_POS_X; 
                ay = SCAN_PAGE[a].rel_y + *REG_POS_Y;

                if(SCAN_PAGE[a].id == ITEM_TYPE_ROBOT 
                   && ax == get_item_x 
                   && ay == get_item_y) {
                    blocked = 1; 
                   }
            }
            if(blocked) { 
                continue; 
            }
            // 2. gather item state 
            state = STATE_GATHER; 
            break; 
        }
    }

    if(state == STATE_GATHER) 
        return; 

    // to a random step
    r1 = REG_RAND[0] & 1; 
    r2 = REG_RAND[1] & 1; 

    /* 
    if(r1) { // up down
        if(r2) {
            *REG_DIR = DIR_UP; 
        }
        else {
            *REG_DIR = DIR_DOWN; 
        }
    }
    else { // left right
        if(r2) {
            *REG_DIR = DIR_LEFT; 
        }
        else {
            *REG_DIR = DIR_RIGHT; 
        }
    }
    *REG_CMD = CMD_MOVE; 
    */
   last_x = *REG_POS_X; 
   last_y = *REG_POS_Y; 
   if(step_toward_target(rand_target_search_x, rand_target_search_y)) {
        rand_target_search_x = REG_RAND[0]; 
        rand_target_search_y = REG_RAND[1]; 
   } else {
        // did we move? 
        if(last_x == *REG_POS_X && last_y == *REG_POS_Y) {
            stall++; 

            if(stall > 3) {
                if(REG_RAND[1] > 128) {
                    *REG_DIR = DIR_LEFT; 
                    tmp_1 = DIR_LEFT; 
                }
                else {
                    *REG_DIR = DIR_RIGHT; 
                    tmp_1 = DIR_RIGHT; 
                }
                for(tmp_2=0; tmp_2<5; ++tmp_2) {
                    *REG_DIR = tmp_1; 
                    *REG_CMD = CMD_MOVE; 

                    REG_DEBUG[2] = *REG_CMD; 
                    while(*REG_CMD) { }; 
                    REG_DEBUG[2] = *REG_CMD; 
                }
                if(REG_RAND[0] > 128) {
                    *REG_DIR = DIR_DOWN;
                    tmp_1 = DIR_DOWN; 
                }
                else {
                    *REG_DIR = DIR_UP; 
                    tmp_1 = DIR_UP; 
                }
                for(tmp_2=0; tmp_2<5; ++tmp_2) {
                    *REG_DIR = tmp_1; 
                    *REG_CMD = CMD_MOVE; 

                    REG_DEBUG[2] = *REG_CMD; 
                    while(*REG_CMD) { }; 
                    REG_DEBUG[2] = *REG_CMD;
                }
            }

        } else {
            stall = 0; 
        }
   }
}

static void gather_item(void) {
    if(step_toward_target(get_item_x, get_item_y)) {
        state = STATE_PICKUP; 
    } 
}

static void pickup_item(void) {
    // try to pickup 
    if(!*REG_ITEM_HERE) { // reset state to search
        state = STATE_SEARCH; 
        return; 
    }

    // item on our spot! pickup
    *REG_CMD = CMD_GRAB; 
    while(!*REG_CARRYING) {} // wait for pickup
    state = STATE_BRINGBACK; 
    // random one of the four spots 
    //slot_no = *REG_RAND & 0x3; 

}

static void bringback_item(void) {
    u8 num_found; 
    u8 i; 
    u8 blocked[5] = {0, 0, 0, 0, 0}; 
    u8 abs_x, abs_y; 
    // go to one of the top positions
    last_x = *REG_POS_X; 
    last_y = *REG_POS_Y; 

    if(last_x < 4 && last_y < 4) {
        REG_DEBUG[8] = 1; 
        // search free spot 
        // 1. scan 
        *REG_SCAN_CTRL = 1; 
        while((*REG_SCAN_STATUS & 0x1) != 0) {}
        num_found = *SCAN_FOUND; 
        for(i=0; i<num_found; ++i) {
            abs_x = SCAN_PAGE[i].rel_x + *REG_POS_X; 
            abs_y = SCAN_PAGE[i].rel_y + *REG_POS_Y; 
            if(SCAN_PAGE[i].id == ITEM_TYPE_ROBOT && abs_y == 0) {
                if(blocked[abs_x] <= 5) {
                    blocked[abs_x]++; 
                }
            }
        }

        // search for first free spot 
        for(i=0; i<5; ++i) {
            if(blocked[i] == 0) {
                exit_x = i; 
                REG_DEBUG[9] = exit_x; 
                break; 
            }
        }
    }
    REG_DEBUG[8] = 0; 
    if(!step_toward_target(exit_x, 0)) {
        // did we move? 
        if(last_x == *REG_POS_X && last_y == *REG_POS_Y) {
            stall++; 
            if(stall > 3) {
                if(REG_RAND[1] > 128) {
                    *REG_DIR = DIR_LEFT; 
                    tmp_1 = DIR_LEFT; 
                }
                else {
                    *REG_DIR = DIR_RIGHT; 
                    tmp_1 = DIR_RIGHT; 
                }
                for(tmp_2=0; tmp_2<5; ++tmp_2) {
                    *REG_DIR = tmp_1; 
                    *REG_CMD = CMD_MOVE; 

                    REG_DEBUG[2] = *REG_CMD; 
                    while(*REG_CMD) { }; 
                    REG_DEBUG[2] = *REG_CMD; 
                }
                if(REG_RAND[0] > 128) {
                    *REG_DIR = DIR_DOWN;
                    tmp_1 = DIR_DOWN; 
                }
                else {
                    *REG_DIR = DIR_UP; 
                    tmp_1 = DIR_UP; 
                }
                for(tmp_2=0; tmp_2<5; ++tmp_2) {
                    *REG_DIR = tmp_1; 
                    *REG_CMD = CMD_MOVE; 

                    REG_DEBUG[2] = *REG_CMD; 
                    while(*REG_CMD) { }; 
                    REG_DEBUG[2] = *REG_CMD;
                }
            }

        } else {
            stall = 0; 
        }
        return; 
    }

    // we reached the slot! drop
    *REG_CMD = CMD_DROP; 
    while(*REG_CARRYING) {}
    while(!step_toward_target(10,10)) {}
    state = STATE_SEARCH; 
}

static void low_voltage_handler(void) {
    IRQ_SAVE_REGS();

    *REG_FUNCTION_ARG = 0;  /* deploy solar panel (FUNCTION uses 0xFF5F) */
    *REG_CMD = CMD_FUNCTION;
    while (*REG_CMD & CMD_FUNCTION) { }  /* wait for world to process */

    /* wait until battery charged */
    while (*REG_BATTERY_LO < 255 || *REG_BATTERY_HI < 255) {
        REG_DEBUG[10] = *REG_BATTERY_LO;
        REG_DEBUG[11] = *REG_BATTERY_HI;
    }

    *REG_FUNCTION_ARG = 1;  /* stow solar panel */
    *REG_CMD = CMD_FUNCTION;
    while (*REG_CMD & CMD_FUNCTION) { }

    IRQ_RESTORE_REGS();
    __asm__("rti");
}

static void wake_up_handler(void) {
    IRQ_SAVE_REGS();

    /* Wake interrupt fired - simulation clears sleep, we just return to main loop */

    IRQ_RESTORE_REGS();
    __asm__("rti");
}

/* Position-independent tiny bot code using hardcoded MMIO at 0x1F00.
   Main robot uses 0xFF00; tiny bot's 8K space maps 0xFF00 -> 0x1F00.
   Compiled C would use _REG_DIR/_REG_CMD from RODATA (wrong addresses in tiny bot). */
static const u8 tiny_bot_code[] = {
    /* Move 10 steps right, then 10 left, repeat forever */
    0xA2, 0x0A,             /* right_loop: LDX #10 */
    0xA9, 0x02, 0x8D, 0x00, 0x1F,  /* LDA #2, STA $1F00 (DIR_RIGHT) */
    0xA9, 0x01, 0x8D, 0x01, 0x1F,  /* LDA #1, STA $1F01 (CMD_MOVE) */
    0xAD, 0x01, 0x1F, 0xD0, 0xFB,  /* wait: LDA $1F01, BNE wait */
    0xCA, 0xD0, 0xEC,             /* DEX, BNE right_loop */
    0xA2, 0x0A,             /* left_loop: LDX #10 */
    0xA9, 0x04, 0x8D, 0x00, 0x1F,  /* LDA #4, STA $1F00 (DIR_LEFT) */
    0xA9, 0x01, 0x8D, 0x01, 0x1F,  /* LDA #1, STA $1F01 (CMD_MOVE) */
    0xAD, 0x01, 0x1F, 0xD0, 0xFB,  /* wait: LDA $1F01, BNE wait */
    0xCA, 0xD0, 0xEC,             /* DEX, BNE left_loop */
    0x4C, 0x00, 0x02,             /* JMP $0200 (restart) */
};

void write_tiny_bot_memory(void) {
    int i;
    const int code_len = (int)(sizeof(tiny_bot_code) / sizeof(tiny_bot_code[0]));
    /* FUNCTION 5 = write byte to tiny bot memory. Args: FF60=addr_lo, FF61=addr_hi, FF62=byte */
    *REG_FUNCTION_ARG = 5;
    for (i = 0; i < code_len; i++) {
        unsigned short addr = 0x0200 + (unsigned short)i;
        REG_ARG[0] = (u8)(addr & 0xFF);
        REG_ARG[1] = (u8)(addr >> 8);
        REG_ARG[2] = tiny_bot_code[i];
        *REG_CMD = CMD_FUNCTION;
    }
}

int main(void) {
  stall = 0; 
  rand_target_search_x = REG_RAND[0]; 
  rand_target_search_y = REG_RAND[1]; 

  /* Initialize low voltage interrupt */
  {
    unsigned short addr = (unsigned short)(void *)low_voltage_handler;
    *REG_LOW_BATTERY_HANDLER_LO = (u8)(addr & 0xFF);
    *REG_LOW_BATTERY_HANDLER_HI = (u8)(addr >> 8);
  }
  *REG_LOW_BATTERY_THRESHOLD_LO = (u8)(1000 & 0xFF);
  *REG_LOW_BATTERY_THRESHOLD_HI = (u8)(1000 >> 8);

  /* Initialize wake up interrupt */
  {
    unsigned short addr = (unsigned short)(void *)wake_up_handler;
    *REG_WAKE_HANDLER_LO = (u8)(addr & 0xFF);
    *REG_WAKE_HANDLER_HI = (u8)(addr >> 8);
  }

  __asm__("cli");   /* Enable interrupts - required or low voltage never fires */

  for (;;) {
    /* Tiny bot logic first - must run before CMD_WRITE so deploy/buy isn't overwritten */
    if(tiny_bot_status == 0) {
        /* money >= 5 (DumbBot price)? score is 16-bit: LO | (HI<<8) */
        if((*REG_SCORE_LO | (*REG_SCORE_HI << 8)) >= 5u) {
            // buy tiny bot
            *REG_FUNCTION_ARG = 8;
            REG_ARG[0] = 1;
            *REG_CMD = CMD_FUNCTION;
            while (*REG_CMD & CMD_FUNCTION) { }
            if(*REG_RETURN == 0) { // 0 == success
                tiny_bot_status = 1;
            }
        }
    }
    else if(tiny_bot_status == 1) {
        /* deploy tiny bot (spawns if needed, then releases into world). FF70: 0=ok, 1=fail */
        *REG_FUNCTION_ARG = 6;
        *REG_CMD = CMD_FUNCTION;
        while (*REG_CMD & CMD_FUNCTION) { }
        if (*REG_RETURN == 0) tiny_bot_status = 3;
        /* else stay at 1 and retry next iteration */
    }
    else if(tiny_bot_status >= 3) {
        /* deployed, send move command to DumbBot (DIR_DOWN=3) */
        *REG_FUNCTION_ARG = 7;
        if(tiny_bot_state < 10) {
            REG_ARG[0] = 3;
        }
        else if(tiny_bot_state < 20) {
            REG_ARG[0] = 2;
        }
        else if(tiny_bot_state < 30) {
            REG_ARG[0] = 1;
        }
        else if(tiny_bot_state < 40) {
            REG_ARG[0] = 4;
        }
        *REG_CMD = CMD_FUNCTION;
        while (*REG_CMD & CMD_FUNCTION) { }  /* wait so command is processed before CMD_WRITE overwrites */
        tiny_bot_state++;
        if(tiny_bot_state > 40) {
            tiny_bot_state = 0;
        }
    }

    // show tiny bot status in DEBUG
    REG_DEBUG[3] = tiny_bot_status; 

    /* Scribble and debug */
    REG_ARG[0] = '0' + state;
    REG_ARG[1] = REG_RAND[0];
    REG_ARG[2] = REG_RAND[1];
    REG_ARG[3] = REG_RAND[0] + REG_RAND[1] + REG_RAND[0];
    *REG_CMD = CMD_WRITE;
    REG_DEBUG[5] = state;
    REG_DEBUG[10] = *REG_BATTERY_LO;
    REG_DEBUG[11] = *REG_BATTERY_HI;
    REG_DEBUG[12] = *REG_SCORE_LO;
    REG_DEBUG[13] = *REG_SCORE_HI;
    REG_DEBUG[14] = tiny_bot_status;  /* 0=no buy, 1=need deploy, 3=deployed */
    REG_DEBUG[15] = *REG_RETURN;      /* last syscall return (buy/deploy) */

    if (*REG_DAYLIGHT < 100) {
      /* Night: sleep to save battery; wake interrupt will resume us */
      *REG_FUNCTION_ARG = 2;  /* sleep */
      *REG_CMD = CMD_FUNCTION;
      while (*REG_CMD & CMD_FUNCTION) { }
    }

    switch(state) {
        case STATE_SEARCH: 
            search_item(); 
            break; 

        case STATE_GATHER: 
            gather_item(); 
            break; 

        case STATE_PICKUP: 
            pickup_item(); 
            break; 

        case STATE_BRINGBACK: 
            bringback_item(); 
    }
  }
}
