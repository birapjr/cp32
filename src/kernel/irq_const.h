/* Constants safe to include from Xtensa assembly and C preprocessing. */
#ifndef IRQ_FRAME_BYTES
#define IRQ_FRAME_BYTES 80

/* The temporary frame includes a0 and the interrupted a1 before a2-a15. */
#define IRQ_A0_OFFSET   0
#define IRQ_A1_OFFSET   4
#define IRQ_A2_OFFSET   8
#define IRQ_A3_OFFSET  12
#define IRQ_A4_OFFSET  16
#define IRQ_A5_OFFSET  20
#define IRQ_A6_OFFSET  24
#define IRQ_A7_OFFSET  28
#define IRQ_A8_OFFSET  32
#define IRQ_A9_OFFSET  36
#define IRQ_A10_OFFSET 40
#define IRQ_A11_OFFSET 44
#define IRQ_A12_OFFSET 48
#define IRQ_A13_OFFSET 52
#define IRQ_A14_OFFSET 56
#define IRQ_A15_OFFSET 60

/* struct stackframe_s offsets in proc.p_reg (bytes). */
#define PROC_FRAME_BYTES 92
#define REG_A0_OFFSET   0
#define REG_A1_OFFSET   4
#define REG_A15_OFFSET 60
#define REG_PC_OFFSET  64
#define REG_PSW_OFFSET 68
#define REG_SP_OFFSET  72
#define REG_SAR_OFFSET 76
#define REG_LBEG_OFFSET 80
#define REG_LEND_OFFSET 84
#define REG_LCOUNT_OFFSET 88
#endif
