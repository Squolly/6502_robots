/*
  lord_dump.c - LordDumb reference (User 6).
  Compile with: -I ../my_robot -C ../backend/cc65_robot.cfg
*/
#include "../my_robot/robot.h"

enum {
    ROBOT_STATE_FIND_ITEM = 0,
    ROBOT_STATE_MOVE_TO_ITEM = 1,
    ROBOT_STATE_MOVE_TO_DROP_ZONE = 2,
} RobotState;

#define DROP_ZONE_X 0
#define DROP_ZONE_Y 0

struct {
    volatile u8* x;
    volatile u8* y;
    u8 item_x, item_y;
    u8 target_x, target_y;
    u8 moved;
} Robot;

u8 last_x, last_y;

void move(u8 direction);
void scan(void);
void pick_up(void);
void drop(void);
void state_find_item(void);
void state_move_to_item(void);
void state_move_to_drop_zone(void);

u8 step_toward_target(u8 target_x, u8 target_y) {
    if (*Robot.x < target_x) { move(DIR_RIGHT); return 1; }
    if (*Robot.x > target_x) { move(DIR_LEFT); return 1; }
    if (*Robot.y < target_y) { move(DIR_DOWN); return 1; }
    if (*Robot.y > target_y) { move(DIR_UP); return 1; }
    return 0;
}

u8 safe_step_toward_target(u8 target_x, u8 target_y) {
    u8 last_x, last_y;
    last_x = *Robot.x;
    last_y = *Robot.y;
    if (*Robot.x < target_x) move(DIR_RIGHT);
    if (*Robot.x > target_x) move(DIR_LEFT);
    if (*Robot.y < target_y) move(DIR_DOWN);
    if (*Robot.y > target_y) move(DIR_UP);
    if (last_x == *Robot.x && last_y == *Robot.y) return 0;
    return 1;
}

void move(u8 direction) {
    *REG_DIR = direction;
    *REG_CMD = CMD_MOVE;
    while (*REG_CMD & CMD_MOVE) { }
}

void scan(void) {
    *REG_SCAN_CTRL = 1;
    while ((*REG_SCAN_STATUS & 0x1) != 0) {}
}

void pick_up(void) { *REG_CMD = CMD_GRAB; }
void drop(void) { *REG_CMD = CMD_DROP; }

void state_find_item(void) {
    u8 num_found, i, j;

    if (Robot.moved == 0) {
        scan();
        num_found = *SCAN_FOUND;
        if (num_found > 62) num_found = 62;

        for (i = 0; i < num_found; i++) {
            u8 id = SCAN_PAGE[i].id;
            s8 rel_x = SCAN_PAGE[i].rel_x;
            s8 rel_y = SCAN_PAGE[i].rel_y;

            if (id == ITEM_TYPE_ITEM) {
                u8 skip = 0;
                for (j = 0; j < num_found; j++) {
                    if (j == i) continue;
                    if (SCAN_PAGE[j].id == ITEM_TYPE_ROBOT && SCAN_PAGE[j].rel_x == rel_x && SCAN_PAGE[j].rel_y == rel_y) {
                        skip = 1;
                        break;
                    }
                }
                if (skip == 0) {
                    RobotState = ROBOT_STATE_MOVE_TO_ITEM;
                    Robot.item_x = rel_x + *Robot.x;
                    Robot.item_y = rel_y + *Robot.y;
                    Robot.target_x = Robot.item_x;
                    Robot.target_y = Robot.item_y;
                    return;
                }
            }
        }
    }

    last_x = *Robot.x;
    last_y = *Robot.y;
    if (step_toward_target(Robot.target_x, Robot.target_y) == 0) {
        Robot.target_x = REG_RAND[0];
        Robot.target_y = REG_RAND[1];
        return;
    }
    Robot.moved++;
    if (Robot.moved > 10) Robot.moved = 0;

    if (last_x == *Robot.x && last_y == *Robot.y) {
        u8 safe_x, safe_y;
        s8 rx, ry;
        safe_x = Robot.target_x;
        safe_y = Robot.target_y;
        rx = REG_RAND[0] % 10 - 5;
        ry = REG_RAND[1] % 10 - 5;
        Robot.target_x = safe_x + rx;
        Robot.target_y = safe_y + ry;
        while (safe_step_toward_target(Robot.target_x, Robot.target_y)) { }
        Robot.target_x = safe_x;
        Robot.target_y = safe_y;
    }
}

void state_move_to_item(void) {
    if (step_toward_target(Robot.target_x, Robot.target_y) == 0) {
        RobotState = ROBOT_STATE_MOVE_TO_DROP_ZONE;
        Robot.target_x = DROP_ZONE_X;
        Robot.target_y = DROP_ZONE_Y;
        pick_up();
        return;
    }
}

void state_move_to_drop_zone(void) {
    u8 pre_x, pre_y;
    pre_x = *Robot.x;
    pre_y = *Robot.y;
    if (step_toward_target(Robot.target_x, Robot.target_y) == 0) {
        if (Robot.target_y >= 1 || Robot.target_x > 5) {
            Robot.target_x = REG_RAND[0] % 5;
            Robot.target_y = 0;
            return;
        }
        drop();
        RobotState = ROBOT_STATE_FIND_ITEM;
        Robot.target_x = REG_RAND[0];
        Robot.target_y = REG_RAND[1];
        return;
    }
    if (pre_x == *Robot.x && pre_y == *Robot.y) {
        Robot.target_x = REG_RAND[0] % 10 + 3;
        Robot.target_y = REG_RAND[1] % 10 + 3;
        return;
    }
}

void low_voltage_irq(void) {
    IRQ_SAVE_REGS();

    *REG_FUNCTION_ARG = 0;
    *REG_CMD = CMD_FUNCTION;
    while (*REG_CMD & CMD_FUNCTION) { }

    while (*REG_BATTERY_LO < 255 || *REG_BATTERY_HI < 255) {
        REG_DEBUG[10] = *REG_BATTERY_LO;
        REG_DEBUG[11] = *REG_BATTERY_HI;
    }

    *REG_FUNCTION_ARG = 1;
    *REG_CMD = CMD_FUNCTION;
    while (*REG_CMD & CMD_FUNCTION) { }

    IRQ_RESTORE_REGS();
    __asm__("rti");
}

int main(void) {
    Robot.x = REG_POS_X;
    Robot.y = REG_POS_Y;
    RobotState = ROBOT_STATE_FIND_ITEM;
    Robot.item_x = 0;
    Robot.item_y = 0;
    Robot.moved = 0;

    {
        unsigned short addr = (unsigned short)(void *)low_voltage_irq;
        *REG_LOW_BATTERY_HANDLER_LO = (u8)(addr & 0xFF);
        *REG_LOW_BATTERY_HANDLER_HI = (u8)(addr >> 8);
    }
    *REG_LOW_BATTERY_THRESHOLD_LO = (u8)(1000 & 0xFF);
    *REG_LOW_BATTERY_THRESHOLD_HI = (u8)(1000 >> 8);

    __asm__("cli");

    while (1) {
        REG_DEBUG[8] = *REG_LOW_BATTERY_THRESHOLD_LO;
        REG_DEBUG[9] = *REG_LOW_BATTERY_THRESHOLD_HI;
        switch (RobotState) {
            case ROBOT_STATE_FIND_ITEM:
                state_find_item();
                break;
            case ROBOT_STATE_MOVE_TO_ITEM:
                state_move_to_item();
                break;
            case ROBOT_STATE_MOVE_TO_DROP_ZONE:
                state_move_to_drop_zone();
                break;
            default:
                RobotState = ROBOT_STATE_FIND_ITEM;
                break;
        }
    }
}
