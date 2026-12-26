/* function to log/write to serial */
#include "kernel.h"

/* Keep this fallback local because serial.c is also used by freestanding
 * builds that do not include kernel.h. */
#if defined(__XTENSA__)
#define CP32_IRAM_EXT __attribute__((section(".iram_ext.text")))
#else
#define CP32_IRAM_EXT
#endif

extern void cp32_hardware_reset(void);

/* Cleared by CP32 on every reset. Standalone diagnostics never touch the
 * USB FIFO, so shell/TTY/IRQ work cannot wait for a disconnected reader. */
static int console_standalone;
static int usbj_stalled;

CP32_IRAM_EXT static void usbj_putc(char c) {
    volatile uint32_t t = 200000;
    if (console_standalone) return;
    while (!(USBJ_EP1_CONF & USBJ_IN_EP_DATA_FREE)) {
        if (usbj_stalled) return;
        if (!--t) {
            /* One bounded wait after a disconnect, not one per byte. A
             * draining FIFO below re-enables the normal USB output path. */
            usbj_stalled = 1;
            return;
        }
    }
    usbj_stalled = 0;
    USBJ_EP1      = (uint8_t)c;
    USBJ_EP1_CONF |= USBJ_WR_DONE;
}

void usbj_print(const char *s) {
    if (console_standalone) return;
    while (*s) usbj_putc(*s++);
}

/* Read one byte from the host-to-device EP1 FIFO without blocking. */
CP32_IRAM_EXT int usbj_read_byte(unsigned char *byte)
{
    if (!byte || !(USBJ_EP1_CONF & USBJ_OUT_EP_DATA_AVAIL)) return 0;
    *byte = (unsigned char)USBJ_EP1;
    return 1;
}

CP32_IRAM_EXT void cp32_console_poll(void)
{
    /* Called from the normal idle path, never from an IRQ or a print.
     * A fresh serial IN token means development output is requested.
     * Wait for G0 release so reset cannot enter download mode. */
    if (console_standalone && (USBJ_INT_RAW & USBJ_IN_TOKEN_REC) &&
        (CP32_GPIO_IN & CP32_GO_MASK))
        cp32_hardware_reset();
}

CP32_IRAM_EXT static void console_boot_marker(void)
{
    usbj_print("[BOOT V74 console=usb]\r\n");
}

void usbj_print_u32(uint32_t v) {
    char buf[11];          /* max "4294967295\0" */
    char *p = buf + 10;
    *p = '\0';
    do {
        *--p = '0' + (v % 10);
        v /= 10;
    } while (v);
    usbj_print(p);
}

void usbj_print_hex32(uint32_t v) {
    const char *hex = "0123456789ABCDEF";
    char buf[11];
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 8; i++)
        buf[2 + i] = hex[(v >> (28 - i * 4)) & 0xF];
    buf[10] = '\0';
    usbj_print(buf);
}

/* ── print_diagnostics ────────────────────────────────────────────────────────
 * Prints the live values of every watchdog register plus the reset-reason
 * field so we can confirm all WDTs are off and identify what caused the
 * previous reset.
 *
 * Expected good values after a clean disable:
 *   TG0/TG1 WDTCONFIG0  : 0x00000000  (WDT disabled)
 *   RTC_WDTCONFIG0      : 0x00000000  (WDT disabled)
 *   RTC_WDTWPROTECT     : 0x00000000  (locked — normal after WDT_LOCK_KEY)
 *   RTC_SWD_CONF        : 0xC0000000  (bit31=disable, bit30 already cleared
 *                                      by hardware after feed strobe)
 *   RTC_SWD_WPROTECT    : 0x00000000  (locked)
 *
 * The extended dump of raw offsets lets us cross-check that the macro
 * definitions in const.h are pointing at the right physical registers. */
void print_diagnostics(void) {
    usbj_print("-- WDT register dump --\r\n");
    usbj_print("TG0_WDTCONFIG0:  "); usbj_print_hex32(TIMG0_WDTCONFIG0);  usbj_print("\r\n");
    usbj_print("TG1_WDTCONFIG0:  "); usbj_print_hex32(TIMG1_WDTCONFIG0);  usbj_print("\r\n");
    usbj_print("RTC_WDTCONFIG0:  "); usbj_print_hex32(RTC_WDTCONFIG0);    usbj_print("\r\n");
    usbj_print("RTC_WDTWPROTECT: "); usbj_print_hex32(RTC_WDTWPROTECT);   usbj_print("\r\n");
    usbj_print("RTC_SWD_CONF:    "); usbj_print_hex32(RTC_SWD_CONF);      usbj_print("\r\n");
    usbj_print("RTC_SWD_WPROTECT:"); usbj_print_hex32(RTC_SWD_WPROTECT);  usbj_print("\r\n");

    /* Reset reason is stored in bits [5:0] of RTC_CNTL_RESET_STATE_REG.
     * Common values:
     *   0x01 = power-on reset
     *   0x10 = RTC WDT reset
     *   0x12 = Super WDT reset */
    usbj_print("reset reason:    ");
    usbj_print_hex32(*(volatile uint32_t*)(RTC_CNTL_BASE + 0x0038));
    usbj_print("\r\n");

    /* Raw offset dump — cross-check that our macros hit the right addresses.
     * With correct offsets you should see:
     *   +0xAC = 0x00000000  (WDTFEED — write-only, reads 0)
     *   +0xB0 = 0x00000000  (WDTWPROTECT — locked = 0)
     *   +0xB4 = 0xC0000000  (SWD_CONF — disable+feed latched)
     *   +0xB8 = 0x00000000  (SWD_WPROTECT — locked = 0) */
    usbj_print("-- raw RTC offsets --\r\n");
    usbj_print("RTC+0xAC: "); usbj_print_hex32(*(volatile uint32_t*)(RTC_CNTL_BASE + 0xAC)); usbj_print("\r\n");
    usbj_print("RTC+0xB0: "); usbj_print_hex32(*(volatile uint32_t*)(RTC_CNTL_BASE + 0xB0)); usbj_print("\r\n");
    usbj_print("RTC+0xB4: "); usbj_print_hex32(*(volatile uint32_t*)(RTC_CNTL_BASE + 0xB4)); usbj_print("\r\n");
    usbj_print("RTC+0xB8: "); usbj_print_hex32(*(volatile uint32_t*)(RTC_CNTL_BASE + 0xB8)); usbj_print("\r\n");
    usbj_print("RTC+0xBC: "); usbj_print_hex32(*(volatile uint32_t*)(RTC_CNTL_BASE + 0xBC)); usbj_print("\r\n");
    usbj_print("RTC+0xC0: "); usbj_print_hex32(*(volatile uint32_t*)(RTC_CNTL_BASE + 0xC0)); usbj_print("\r\n");
    usbj_print("-- end dump --\r\n");
}

/* MINIX cstart has a local console and no USB dependency. CP32 chooses its
 * diagnostic sink before the first print, retaining the same main()/TTY
 * startup for both choices. Keep interrupts disabled and watchdogs fed. */
CP32_IRAM_EXT void startup_usb_conn(void) {
    unsigned go_samples = 0;
    CP32_GPIO_ENABLE_W1TC = CP32_GO_MASK;
    CP32_GO_IO_MUX = (CP32_GO_IO_MUX &
        ~(CP32_IO_MUX_PD | CP32_IO_MUX_FUNC_MASK)) |
        CP32_IO_MUX_PU | CP32_IO_MUX_IE | CP32_IO_MUX_GPIO;
    /* Ignore tokens left by the loader; only a live reader selects USB. */
    USBJ_INT_CLR = USBJ_IN_TOKEN_REC;
    for (;;) {
        /* Super WDT — re-latch disable every chunk */
        RTC_SWD_WPROTECT = SWD_UNLOCK_KEY;
        RTC_SWD_CONF     = SWD_DISABLE_BIT | SWD_FEED_BIT;
        RTC_SWD_WPROTECT = 0;

        /* RTC WDT — re-disable in case ROM re-armed it */
        RTC_WDTWPROTECT = WDT_UNLOCK_KEY;
        RTC_WDTCONFIG0  = 0;
        RTC_WDTFEED     = 1;
        RTC_WDTWPROTECT = WDT_LOCK_KEY;

        /* TG0 / TG1 — feed to reset their counters */
        TIMG0_WDTWPROTECT = WDT_UNLOCK_KEY;
        TIMG0_WDTFEED     = 1;
        TIMG0_WDTWPROTECT = WDT_LOCK_KEY;

        TIMG1_WDTWPROTECT = WDT_UNLOCK_KEY;
        TIMG1_WDTFEED     = 1;
        TIMG1_WDTWPROTECT = WDT_LOCK_KEY;

        delay(100000); /* Existing boot delay; nominally ~5.8 ms per sample. */
        /* Prefer USB if both choices arrive together. This also prevents
         * repeated resets if G0 is still held when the USB reader opens. */
        if (USBJ_INT_RAW & USBJ_IN_TOKEN_REC) {
            console_boot_marker();
            return;
        }
        if (CP32_GPIO_IN & CP32_GO_MASK) go_samples = 0;
        else if (++go_samples == 3) {
            console_standalone = 1;
            return;
        }
    }
}

/**
 * Print kernel startup stage to serial connection
 */
void status_line(const char *msg, int width) {
    int widthF = width + BASE_PRINT_WIDTH;
    printk("%-*s...\r\n", widthF, msg);
}

/* Terminal reporter for system/unsupported faults. Supported faults in an
 * active application are redirected by irq.S before reaching this path. */
void exception_dump(uint32_t cause, uint32_t address, uint32_t epc, uint32_t ps) {
    usbj_print("\r\n!! CP32 EXCEPTION !!\r\n");
    usbj_print("EXCCAUSE: "); usbj_print_hex32(cause); usbj_print("\r\n");
    usbj_print("EXCVADDR: "); usbj_print_hex32(address); usbj_print("\r\n");
    usbj_print("EPC1:     "); usbj_print_hex32(epc); usbj_print("\r\n");
    usbj_print("PS:       "); usbj_print_hex32(ps); usbj_print("\r\n");
    usbj_print("system halted\r\n");
    for (;;) { }
}
