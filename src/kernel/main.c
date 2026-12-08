#include "kernel.h"
#include <termios.h>
#include <sys/ioctl.h>
#include "tty.h"
#include "proc.h"
#include "irq_frame.h"
#include "cardputer.h"
#include "rootdisk.h"
#include "display.h"
#include "cp32-shell.h"
#include <string.h>
#include <minix/com.h>

extern char _stack_bottom[];
extern char _task_stack_start[];
/* esp32s3.ld reserves runtime stacks through bottom + 0x13000. */
#if LOW_USER > 2 || NR_TASKS > 12
#error Update runtime stack reservation for the configured process count
#endif
/* Unlike MINIX's separate shell process, CP32 keeps launch and FS work on
 * one call chain. Allocate a dedicated stack; never borrow MM's adjacent one.
 * The block remains owned by FS for the lifetime of this boot. */
CP32_IRAM_EXT static reg_t cp32_fs_stack_allocate(void)
{
  phys_clicks base = cp32_mem_alloc(CP32_FS_STACK_BYTES >> CLICK_SHIFT, FS_PROC_NR);
  if (!base) { panic("FS stack allocation", NO_NUM); return 0; }
  return (reg_t)(base << CLICK_SHIFT) + CP32_FS_STACK_BYTES;
}

extern void systimer_irq_start(void);
extern void clock_task(void);
extern void sys_task(void);
extern void tty_task(void);
extern void mm_task(void);
extern struct proc *current_proc;
extern struct proc *proc_ptr;

extern volatile int cp32_clock_irq_bridge_enabled;
extern volatile int cp32_context_restore_gate;
extern volatile int cp32_context_handoff_gate;
extern volatile int cp32_blocked_handoff_gate;
extern volatile int cp32_user_handoff_gate;
extern volatile uint32_t cp32_timer_irq_ticks;
extern int _sendrec(int dest, message *m);
extern void cp32_init_task(void);
extern unsigned cardputer_keyboard_stale_events;
extern tty_t tty_table[];

/* Only implemented services are runnable at boot. Keep reserved descriptors
 * and their frames available, but do not schedule copies of the idle loop.
 * MINIX runs IDLE only when the ready queues have no work. */
CP32_IRAM_EXT static int cp32_boot_process_flags(int endpoint)
{
  if (endpoint == TTY_PROC_NR || endpoint == CLOCK || endpoint == SYSTASK ||
      endpoint == MM_PROC_NR || endpoint == FS_PROC_NR || endpoint == MEM ||
      endpoint == LOW_USER || endpoint == IDLE || endpoint == HARDWARE) return 0;
  return P_STOP;
}

/* Validate the first task-owned descriptor before the IRQ return path is
 * enabled.  CLOCK is the first production task and its private stack window
 * is the smallest useful proof that the saved call0 frame is self-owned. */
static int cp32_boot_clock_descriptor_check(void)
{
  struct proc *rp = proc_addr(CLOCK);
  reg_t stack_lo = (reg_t)_stack_bottom;
  reg_t stack_hi = stack_lo + 0x10000;

  if (rp == NIL_PROC || rp->p_flags == P_SLOT_FREE ||
      rp->p_reg.pc != (reg_t)clock_task || rp->p_reg.sp == 0 ||
      rp->p_reg.a[1] != rp->p_reg.sp || rp->p_reg.a[15] == 0 ||
      rp->p_reg.psw == 0 || (rp->p_reg.sp & 0x0F) != 0)
    return FALSE;

  /* The task stack must be inside the reserved DRAM stack area and leave a
   * complete 4 KiB window below its top for call0 frames. */
  if (rp->p_reg.sp <= stack_lo || rp->p_reg.sp > stack_hi ||
      rp->p_reg.sp - stack_lo < 4096)
    return FALSE;
  return TRUE;
}

CP32_IRAM_EXT void kernel_idle_loop(void)
{
  static uint32_t heartbeat;
  static uint32_t executions;
  static int announced;

  /* main() enters here with the boot lock held so its test marker cannot be
   * interrupted; open the CPU gate at the first instruction of the loop. */
  unlock();
  if (!announced) {
    announced = 1;
    status_line("\r\nSTABLE idle-entry", 2);
  }

  for (;;) {
    wdt_feed_all();
    cp32_console_poll();
    delay(100000);
    /* Only the IRQ/syscall return boundary may restore another task. IDLE
     * must retain its own frame until that boundary selects a ready process;
     * LOW_USER is INIT and blocks in its separate child-reaping loop. */
    /* Rate-limit the idle heartbeat to one report per 400 iterations. */
    if (++executions % 400 == 0) {
      usbj_print("[CTX kernel-running ticks=");
      usbj_print_u32(cp32_timer_irq_ticks);
      usbj_print(" heartbeat=");
      usbj_print_u32(++heartbeat);
      usbj_print("]\r\n");
    }
  }
}

void main(void)
{
  cardputer_display_init();
  cardputer_display_write("CP32\r\n");
  unsigned char kbd_status = 0, kbd_count = 0;
  int kbd_init_result;
  status_line("\r\nmain() started", 2);
  struct proc *rp;
  int t;
  reg_t kernel_stack = (reg_t)_task_stack_start;

  status_line("init process table", 0);
  for (rp = BEG_PROC_ADDR, t = -NR_TASKS;
       rp < END_PROC_ADDR; ++rp, ++t) {
    rp->p_flags = P_SLOT_FREE;
    rp->p_nr = t;
    /* PID 1 INIT adopts orphans; the linked shell/FS service uses PID 2. */
    rp->p_pid = t == LOW_USER ? 1 : t == FS_PROC_NR ? 2 : 0;
    if (t == LOW_USER) strcpy(rp->p_name, "init");
    (pproc_addr + NR_TASKS)[t] = rp;
  }

  status_line("init stack", 0);
  for (t = 0; t < NQ; ++t) {
    rdy_head[t] = NIL_PROC;
    rdy_tail[t] = NIL_PROC;
  }

  status_line("init TASKS", 0);
  for (t = -NR_TASKS; t <= LOW_USER; ++t) {
    rp = proc_addr(t);
    /* Start the first production descriptor. CLOCK owns the normal receive
     * loop and is the first real consumer of task-owned IPC suspension. */
    rp->p_reg.pc = (t == CLOCK) ? (reg_t)clock_task :
        (t == MEM) ? (reg_t)mem_task :
        (t == SYSTASK) ? (reg_t)sys_task :
        (t == TTY_PROC_NR) ? (reg_t)tty_task :
        (t == MM_PROC_NR) ? (reg_t)mm_task :
        (t == FS_PROC_NR) ? (reg_t)cp32_tty_read_client :
        (t == LOW_USER) ? (reg_t)cp32_init_task :
        (reg_t)kernel_idle_loop;
    /* The level-1 epilogue writes PS and uses RFE to clear EXCM.  Keep
     * INTLEVEL zero in the initial call0 task/server status. */
    rp->p_reg.psw = 0x100;
    memset(rp->p_reg.a, 0, sizeof(rp->p_reg.a));
    rp->p_reg.sar = rp->p_reg.lbeg = rp->p_reg.lend = rp->p_reg.lcount = 0;

    if (t < 0) {
      rp->p_reg.sp = (kernel_stack + 4096) & ~0x0F;
      kernel_stack += 4096;
    } else if (t == FS_PROC_NR) {
      rp->p_reg.sp = cp32_fs_stack_allocate();
    } else {
      rp->p_reg.sp = ((reg_t)_stack_bottom + 0x10000 +
                      (t * 4096) + 4096) & ~0x0F;
    }
    rp->p_reg.a[1] = rp->p_reg.sp;
    /* call0 uses a15 as the frame pointer. Keep every fresh descriptor's
     * frame in its own stack window; a shared fixed base faults on entry. */
    rp->p_reg.a[15] = rp->p_reg.sp;
    rp->p_map[T].mem_phys = 0;
    rp->p_map[T].mem_len = 0;
    rp->p_map[T].mem_vir = 0x3FC00000;
    rp->p_map[D].mem_phys = 0;
    rp->p_map[D].mem_len = 0;
    rp->p_map[D].mem_vir = 0x3FC00000;
    if (t < 0) {
      /* Kernel tasks exchange messages from their private stack windows.
       * Keep an explicit flat map for descriptor validation; numap() still
       * applies the bounded task-stack fast path on ESP32-S3. */
      rp->p_map[T].mem_phys = 0x3FC00000 >> CLICK_SHIFT;
      rp->p_map[T].mem_len = 0x100;
      rp->p_map[D].mem_phys = 0x3FC00000 >> CLICK_SHIFT;
      rp->p_map[D].mem_len = 0x100;
    }
    if (t == FS_PROC_NR || t == MM_PROC_NR || t == LOW_USER) {
      /* MM, FS and PID1 INIT use physical SRAM stack buffers. Their endpoints
       * are nonnegative, so numap's kernel-task fast path does not apply. */
      rp->p_map[D].mem_vir = 0x3FC00000;
      rp->p_map[D].mem_phys = 0x3FC00000 >> CLICK_SHIFT;
      rp->p_map[D].mem_len = 0x1000;
    }
    rp->p_map[S].mem_phys = rp->p_reg.sp >> CLICK_SHIFT;
    rp->p_map[S].mem_len = 4;
    if (t == FS_PROC_NR) {
      rp->p_map[S].mem_phys = (rp->p_reg.sp - CP32_FS_STACK_BYTES) >> CLICK_SHIFT;
      rp->p_map[S].mem_len = CP32_FS_STACK_BYTES >> CLICK_SHIFT;
    }
    rp->p_flags = cp32_boot_process_flags(t);

    /* Implemented services, including MEM, suspend on their receive frames. */
    if (!isidlehardware(t) && rp->p_flags == 0) lock_ready(rp);
  }

  proc_ptr = proc_addr(IDLE);
  current_proc = proc_ptr;
  bill_ptr = proc_ptr;
  cp32_clock_irq_bridge_enabled = 1;
  cp32_context_restore_gate = 1;
  cp32_context_handoff_gate = 1;
  cp32_blocked_handoff_gate = 1;
  cp32_user_handoff_gate = 1;

  status_line("systemer irq start", 0);
  usbj_print("[FEATURE SYS-REBOOT 222]");
  usbj_print_u32((uint32_t)cp32_boot_clock_descriptor_check());
  usbj_print("\r\n");

  usbj_print("[KBD probe=");
  usbj_print_u32((uint32_t)cardputer_keyboard_probe());
  usbj_print("]\r\n");
  {
    phys_clicks probe = cp32_mem_alloc(1, FS_PROC_NR);
    int denied = probe != 0 && cp32_mem_free(probe, MM_PROC_NR) == EACCES;
    int released = probe != 0 && cp32_mem_free(probe, FS_PROC_NR) == OK;
    int zero_rejected = cp32_mem_alloc(0, FS_PROC_NR) == 0;
    int huge_rejected = cp32_mem_alloc((phys_clicks)0xFFFFFFFFu, FS_PROC_NR) == 0;
    phys_clicks block_a = cp32_mem_alloc(2, FS_PROC_NR);
    phys_clicks block_b = cp32_mem_alloc(3, FS_PROC_NR);
    int fragmented = block_a != 0 && block_b == block_a + 2;
    int owned = block_a != 0 && cp32_mem_owned(block_a, 2, FS_PROC_NR);
    int merged = block_b != 0 && cp32_mem_free(block_b, FS_PROC_NR) == OK &&
                 block_a != 0 && cp32_mem_free(block_a, FS_PROC_NR) == OK;
    int released_not_owned = block_a != 0 &&
                             !cp32_mem_owned(block_a, 2, FS_PROC_NR);
  usbj_print("[MM probe alloc=");
    usbj_print_u32((uint32_t)(probe != 0));
    usbj_print(" release=");
    usbj_print_u32((uint32_t)released);
    usbj_print(" deny=");
    usbj_print_u32((uint32_t)denied);
    usbj_print(" zero=");
    usbj_print_u32((uint32_t)zero_rejected);
    usbj_print(" huge=");
    usbj_print_u32((uint32_t)huge_rejected);
    usbj_print(" adjacent=");
    usbj_print_u32((uint32_t)fragmented);
    usbj_print(" merge=");
    usbj_print_u32((uint32_t)merged);
    usbj_print(" owned=");
    usbj_print_u32((uint32_t)owned);
    usbj_print(" clear=");
    usbj_print_u32((uint32_t)released_not_owned);
    usbj_print("]\r\n");
  }
  kbd_init_result = cardputer_keyboard_init();
  usbj_print("[KBD V122 init=");
  usbj_print_u32((uint32_t)kbd_init_result);
  usbj_print(" stale=");
  usbj_print_u32((uint32_t)cardputer_keyboard_stale_events);
  usbj_print(" int=");
  usbj_print_u32((uint32_t)(cardputer_keyboard_interrupt_asserted() != 0));
  usbj_print(" status=");
  usbj_print_u32((uint32_t)(cardputer_keyboard_read_status(&kbd_status, &kbd_count) == 0));
  usbj_print(" fifo=");
  usbj_print_u32((uint32_t)kbd_count);
  usbj_print("]\r\n");
  {
    int storage_result=cp32_root_init();
#if !CP32_ROOT_RAM
#ifdef CP32_SD_SOFT
    usbj_print("[SD V222 transport=gpio]\r\n");
#else
    usbj_print("[SD V222 transport=spi2 init-hz=400000 read-hz=4000000]\r\n");
#endif
#endif
    usbj_print("[ROOT V222 backend=" CP32_ROOT_NAME " result=");
    if(storage_result<0)usbj_print("-");
    usbj_print_u32((uint32_t)(storage_result<0 ? -storage_result:storage_result));
  }
  usbj_print(" capacity=");
  usbj_print_u32((uint32_t)cp32_root_capacity());
  usbj_print("]\r\n");
  cardputer_display_clear();
  usbj_print("[LCD clear-done]\r\n");
  cardputer_display_write("CP32 OS\r\n$ ");
  usbj_print("[TTY user-ready nr=");
  usbj_print_u32((uint32_t)FS_PROC_NR);
  usbj_print(" pc=");
  usbj_print_hex32((uint32_t)proc_addr(FS_PROC_NR)->p_reg.pc);
  usbj_print(" sp=");
  usbj_print_hex32((uint32_t)proc_addr(FS_PROC_NR)->p_reg.sp);
  usbj_print(" flags=");
  usbj_print_u32((uint32_t)proc_addr(FS_PROC_NR)->p_flags);
  usbj_print("]\r\n");
  /* Do not enable preemption until all boot-time keyboard diagnostics finish. */
  lock();
  systimer_irq_start();
    usbj_print("[TEST SCHEDULER 2]\r\n");

    usbj_print("[CORE readyq=");
    usbj_print_u32((uint32_t)cp32_ready_queue_check());
    usbj_print("]\r\n");
    usbj_print("[CORE heldq=");
    usbj_print_u32((uint32_t)cp32_held_queue_check());
    usbj_print("]\r\n");
    usbj_print("[CORE blockedowner=");
    usbj_print_u32((uint32_t)cp32_blocked_owner_check());
    usbj_print("]\r\n");
    usbj_print("[CORE blockedframe=");
    usbj_print_u32((uint32_t)cp32_blocked_frame_check());
    usbj_print("]\r\n");
    usbj_print("[CORE runtime=");
    usbj_print_u32((uint32_t)cp32_runtime_owner_check());
    usbj_print("]\r\n");
    usbj_print("[CORE maps=");
    usbj_print_u32((uint32_t)cp32_map_state_check());
    usbj_print("]\r\n");
    usbj_print("[CORE flags=");
    usbj_print_u32((uint32_t)cp32_process_flags_check());
    usbj_print("]\r\n");
    usbj_print("[CORE contexts=");
    usbj_print_u32((uint32_t)cp32_saved_context_check());
    usbj_print("]\r\n");
    usbj_print("[CORE owners=");
    usbj_print_u32((uint32_t)cp32_scheduler_owner_check());
    usbj_print("]\r\n");
    usbj_print("[CORE ipcstate=");
    usbj_print_u32((uint32_t)cp32_ipc_state_check());
    usbj_print("]\r\n");
    usbj_print("[CORE ipcqueue=");
    usbj_print_u32((uint32_t)cp32_ipc_queue_check());
    usbj_print("]\r\n");
    usbj_print("[CORE ipclinks=");
    usbj_print_u32((uint32_t)cp32_ipc_link_check());
    usbj_print("]\r\n");
    usbj_print("[CORE proctab=");
    usbj_print_u32((uint32_t)cp32_process_table_check());
    usbj_print("]\r\n");
    usbj_print("[CORE tasks=");
    usbj_print_u32((uint32_t)cp32_task_table_check());
    usbj_print("]\r\n");
    usbj_print("[CORE systask=");
    usbj_print_u32((uint32_t)cp32_system_task_check());
    usbj_print("]\r\n");
  /* Keep image identity adjacent to the handoff into the idle workload. */
#if CP32_UPDATE_APPS
  usbj_print("[UPDATER 222 enabled]\r\n");
#endif
  usbj_print("[TEST SYS-REBOOT 222]\r\n");
  kernel_idle_loop();
}

/* MINIX main.c reports the kernel reason before termination. Emit it directly
 * on USB even when FS, TTY or the scheduler is the component that failed. */
PUBLIC void panic(const char *reason, int number)
{
  static int reported;
  char text[49];
  unsigned i;

  /* Terminal on the scheduling core. Never restore interrupts or enter IPC. */
  (void)lock_save();
  if (!reported) {
    reported = 1;
    usbj_print("\r\n[PANIC V206");
    if (reason && *reason) {
      for (i = 0; i < sizeof(text) - 1 && reason[i]; ++i)
        text[i] = reason[i];
      text[i] = 0;
      usbj_print(" reason=");
      usbj_print(text);
    }
    if (number != NO_NUM) {
      usbj_print(" n=");
      if (number < 0) usbj_print("-");
      usbj_print_u32(number < 0 ? 0U - (unsigned)number : (unsigned)number);
    }
    usbj_print("]\r\n");
  }
  for (;;) __asm__ volatile("nop");
}
