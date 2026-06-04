/* Low voltage interrupt registers */
static volatile u8* const LV_HANDLER_LO  = (u8*)0xFFF0;
static volatile u8* const LV_HANDLER_HI  = (u8*)0xFFF1;
static volatile u8* const LV_THRESHOLD_LO = (u8*)0xFFF2;
static volatile u8* const LV_THRESHOLD_HI = (u8*)0xFFF3;

/* Battery (read-only) */
static volatile u8* const REG_BATTERY_LO = (u8*)0xFF16;
static volatile u8* const REG_BATTERY_HI = (u8*)0xFF17;

/* Low voltage handler - called when battery drops below threshold */
void low_voltage_handler(void) {
    __asm__("sei");   /* Disable further interrupts */
    /* Emergency: rush to drop zone and drop item */
    *REG_DIR = DIR_UP;
    while (*REG_POS_Y > 0) {
        *REG_CMD = CMD_MOVE;
        while (*REG_CMD & CMD_MOVE) { /* wait for command clear */ }
    }
    if (*REG_CARRYING) {
        *REG_CMD = CMD_DROP;
        while (*REG_CMD & CMD_DROP) { }
    }
    __asm__("rti");   /* Return from interrupt */
}

static void setup_low_voltage_interrupt(void) {
    unsigned short addr = (unsigned short)(void*)low_voltage_handler;
    *LV_HANDLER_LO  = (u8)(addr & 0xFF);
    *LV_HANDLER_HI  = (u8)(addr >> 8);
    *LV_THRESHOLD_LO = (u8)(1000 & 0xFF);   /* ~1.5% of full battery */
    *LV_THRESHOLD_HI = (u8)(1000 >> 8);
}

void main(void) {
    setup_low_voltage_interrupt();
    __asm__("cli");   /* Enable interrupts */

    /* Normal program loop */
    for (;;) {
        /* ... your usual find/grab/drop logic ... */
    }
}