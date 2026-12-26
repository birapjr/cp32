#ifndef APP_LAYOUT_H
#define APP_LAYOUT_H
/* Fixed internal SRAM application slot, usable from assembly and C.
 * Instruction/data alias offset0x6f0000; last4KiB is the app stack. */
#define APP_TEXT 0x403d8000
#define APP_TEXT_END 0x403dc000
#define APP_DATA 0x3fcec000
#define APP_STACK 0x3fcef000
#define APP_TOP 0x3fcf0000
#endif
