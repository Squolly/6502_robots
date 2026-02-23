/* C equivalent of my_robot/target.asm for the 6502 robot MMIO. */

#define TARGET_X 3u
#define TARGET_Y 5u

#define DIR_UP 1u
#define DIR_RIGHT 2u
#define DIR_DOWN 3u
#define DIR_LEFT 4u

#define CMD_MOVE 1u
#define CMD_GRAB 2u
#define CMD_DROP 4u
#define CMD_WRITE 8u

typedef unsigned char u8; 
typedef signed char s8; 

static volatile u8* const REG_DIR = (u8*)0xFF00;
static volatile u8* const REG_CMD = (u8*)0xFF01;
static volatile u8* const REG_STATUS = (u8*)0xFF02;
static volatile u8* const REG_POS_X = (u8*)0xFF10;
static volatile u8* const REG_POS_Y = (u8*)0xFF12;
static volatile u8* const REG_CARRYING = (u8*)0xFF14;
static volatile u8* const REG_ITEM_HERE = (u8*)0xFF15;
static volatile u8* const TIMER_MS = (u8*)0xFF20;
static volatile u8* const REG_RAND = (u8*)0xFF24;

static volatile u8* const REG_SCAN_CTRL = (u8*)0xFF30;
static volatile u8* const REG_SCAN_STATUS = (u8*)0xFF31;
static volatile u8* const REG_SCAN_RANGE = (u8*)0xFF32;

static volatile u8* const REG_SCAN_LATENCY = (u8*)0xFF33;
static volatile u8* const REG_SCAN_TIMEOUT = (u8*)0xFF34;

static volatile u8* const REG_DEBUG = (u8*)0xFF40;
static volatile u8* const REG_ARG = (u8*)0xFF60;


static u8 state; 

typedef struct ScanItem {
    u8 id; 
    s8 rel_x; 
    s8 rel_y; 
    u8 param; // meaning depends on id (item value / robot id / env object type)
} ScanItem; 

static volatile u8* const SCAN_FOUND = (u8*)0xFE00;
static volatile ScanItem* const SCAN_PAGE = (volatile ScanItem*)0xFE01;

enum {
    STATE_SEARCH=0, 
    STATE_GATHER, 
    STATE_PICKUP, 
    STATE_BRINGBACK
};

enum {
    ITEM_TYPE_ROBOT=1, 
    ITEM_TYPE_ITEM=2, 
    ITEM_TYPE_WALL=3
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

int main(void) {
  stall = 0; 
  rand_target_search_x = REG_RAND[0]; 
  rand_target_search_y = REG_RAND[1]; 
  for (;;) {
    // just write to current position 
    REG_ARG[0] = '0' + state; 
    REG_ARG[1] = REG_RAND[0]; 
    REG_ARG[2] = REG_RAND[1]; 
    REG_ARG[3] = REG_RAND[0] + REG_RAND[1] + REG_RAND[0]; 
    *REG_CMD = CMD_WRITE; 
    // check state 
    REG_DEBUG[5] = state;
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
