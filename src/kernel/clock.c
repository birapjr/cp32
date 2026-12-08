/* This file contains the code and data for the clock task.  The clock task
 * accepts six message types:
 *
 *   HARD_INT:    a clock interrupt has occurred
 *   GET_UPTIME:  get the time since boot in ticks
 *   GET_TIME:    a process wants the real time in seconds
 *   SET_TIME:    a process wants to set the real time in seconds
 *   SET_ALARM:   a process wants to be alerted after a specified interval
 *   SET_SYN_AL:  set the sync alarm
 *
 * The input message is format m6.  The parameters are as follows:
 *
 *     m_type    CLOCK_PROC   FUNC    NEW_TIME
 * ---------------------------------------------
 * | HARD_INT   |          |         |         |
 * |------------+----------+---------+---------|
 * | GET_UPTIME |          |         |         |
 * |------------+----------+---------+---------|
 * | GET_TIME   |          |         |         |
 * |------------+----------+---------+---------|
 * | SET_TIME   |          |         | newtime |
 * |------------+----------+---------+---------|
 * | SET_ALARM  | proc_nr  |f to call|  delta  |
 * |------------+----------+---------+---------|
 * | SET_SYN_AL | proc_nr  |         |  delta  |
 * ---------------------------------------------
 * NEW_TIME, DELTA_CLICKS, and SECONDS_LEFT all refer to the same field in
 * the message, depending upon the message type.
 *
 * Reply messages are of type OK, except in the case of a HARD_INT, to
 * which no reply is generated. For the GET_* messages the time is returned
 * in the NEW_TIME field, and for SET_ALARM and SET_SYN_AL the time in
 * seconds remaining until the alarm fires is returned in the same field.
 *
 * When an alarm goes off, if the caller is a user process, a SIGALRM signal
 * is sent to it.  If it is a task, a function specified by the caller will
 * be invoked.  This function may, for example, send a message, but only if
 * it is certain that the task will be blocked when the timer goes off.  A
 * synchronous alarm sends a message to the synchronous alarm task, which
 * in turn can dispatch a message to another server.  This is the only way
 * to send an alarm to a server, since servers cannot use the function-call
 * mechanism available to tasks and servers cannot receive signals.
 *
 * ESP32-S3 notes:
 *   - Clock source: SYSTIMER peripheral, UNIT0 counter (16 MHz fixed clock).
 *   - Clock tick: SYSTIMER TARGET0 alarm, one-shot mode, reloaded each ISR.
 *   - No PIC, no 8253 PIT, no Port B acknowledge needed.
 *   - Interrupt acknowledgement: clear TARGET0 flag in SYSTIMER_INT_CLR_REG.
 *   - milli_delay() uses SYSTIMER UNIT0 as a 64-bit free-running counter;
 *     no accumulation loop needed (unlike the 8253 latch approach).
 */

#include "kernel.h"
#include "irq_frame.h"
#include <signal.h>
#include <minix/callnr.h>
#include <minix/com.h>
#include "proc.h"
#include "app_process.h"
#include "launch_trace.h"

extern struct proc *current_proc;
extern volatile struct proc *cp32_irq_saved_owner;
extern volatile struct proc *cp32_irq_return_proc;
extern volatile int cp32_context_handoff_gate;
extern volatile int cp32_irq_dispatch_active;
extern void kernel_idle_loop(void);

extern void sched(void);
#include "esp32s3/systimer.h"

/* Constant definitions. */
#define MILLISEC      100                       /* how often to call the scheduler (msec) */
#define SCHED_RATE    (MILLISEC*HZ/1000)        /* number of ticks per schedule */

/* ESP32-S3 SYSTIMER clock parameters.
 * SYSTIMER UNIT0 runs at a fixed 16 MHz regardless of CPU frequency.
 * TIMER_COUNT is the number of SYSTIMER ticks between each Minix HZ tick.
 */
#define TIMER_FREQ    16000000L                 /* SYSTIMER UNIT0 frequency: 16 MHz */
#define TIMER_COUNT   (TIMER_FREQ / HZ)         /* SYSTIMER ticks per Minix tick    */

/* Clock task variables. */
PRIVATE clock_t realtime;                       /* real time clock in ticks         */
PRIVATE time_t  boot_time;                      /* time in seconds of system boot   */
PRIVATE clock_t next_alarm;                     /* probable time of next alarm      */
PRIVATE message mc;                             /* message buffer for input/output  */
PRIVATE int     watchdog_proc;                  /* proc_nr at call of *watch_dog[]  */
PRIVATE watchdog_t watch_dog[NR_TASKS+NR_PROCS];

/* Variables used by both clock task and synchronous alarm task. */
PRIVATE int syn_al_alive = TRUE;                /* don't wake syn_alrm_task before inited */
PRIVATE int syn_table[NR_TASKS+NR_PROCS];      /* which tasks get CLOCK_INT        */

/* Variables changed by interrupt handler. */
PRIVATE clock_t pending_ticks;                  /* ticks seen by low level only     */
PRIVATE int sched_ticks = SCHED_RATE;           /* counter: when 0, call scheduler  */
PRIVATE struct proc *prev_ptr;                  /* last user process run by clock task */

/* Count only interrupts dispatched to the registered TARGET0 handler. */
volatile uint32_t cp32_timer_irq_ticks;
volatile uint32_t cp32_clock_accounted_ticks;
volatile uint32_t cp32_clock_alarm_expiries;
volatile uint32_t cp32_clock_dispatch_count;
volatile int cp32_clock_irq_bridge_enabled;
volatile uint32_t cp32_clock_irq_bridge_calls;
volatile uint32_t cp32_clock_irq_frame_aligned_calls;
volatile uint32_t cp32_clock_irq_frame_stack_calls;
volatile uint32_t cp32_handoff_owner_mismatch_count;
volatile uint32_t cp32_handoff_blocked_target_count;
volatile uint32_t cp32_irq_status_reports;
volatile uint32_t cp32_irq_unknown_count;

typedef void (*cp32_irq_handler_t)(cp32_irq_frame_t *frame);
PRIVATE cp32_irq_handler_t cp32_irq_handlers[32];

extern char _stack_bottom[];
extern char _stack_top[];

FORWARD _PROTOTYPE( void common_setalarm, (int proc_nr,
        long delta_ticks, watchdog_t function) );
FORWARD _PROTOTYPE( void do_clocktick,    (void) );
FORWARD _PROTOTYPE( void do_get_time,     (void) );
FORWARD _PROTOTYPE( void do_getuptime,    (void) );
FORWARD _PROTOTYPE( void do_set_time,     (message *m_ptr) );
FORWARD _PROTOTYPE( void do_setalarm,     (message *m_ptr) );
FORWARD _PROTOTYPE( void cause_alarm,     (void) );
FORWARD _PROTOTYPE( void do_setsyn_alrm,  (message *m_ptr) );
FORWARD _PROTOTYPE( int  clock_handler,   (int irq) );
PUBLIC int cp32_clock_task_dispatch(int opcode);

CP32_IRAM_EXT PUBLIC int cp32_irq_register(unsigned line, cp32_irq_handler_t handler)
{
  if (line >= 32 || handler == (cp32_irq_handler_t)0)
    return -1;
  cp32_irq_handlers[line] = handler;
  return 0;
}

/* Removable production trace: one report per exception entry kind. Read the
 * actual C stack, not the saved application's SP. EXCM keeps updates atomic. */
CP32_IRAM_EXT PUBLIC void cp32_trace_exception_stack(unsigned kind)
{
#if defined(__XTENSA__)
  static unsigned seen;
  unsigned sp;
  extern char _exception_stack_bottom[],_exception_stack_top[];
  if(seen&kind)return;
  seen|=kind;
  __asm__ volatile("mov %0, a1" : "=r"(sp));
  usbj_print("[CTX V203 stack=");usbj_print_u32(kind);
  usbj_print(" ok=");
  usbj_print_u32(sp>=(unsigned)_exception_stack_bottom && sp<(unsigned)_exception_stack_top);
  usbj_print("]\r\n");
#else
  (void)kind;
#endif
}

/* IRQ entry supplies INTERRUPT & INTENABLE. Dispatch each enabled pending
 * CPU line; keep enabled unregistered sources visible in unknown_count. */
/* Entered directly from the level-1 assembly stub in low IRAM. */
PUBLIC void cp32_irq_dispatch(cp32_irq_frame_t *frame, uint32_t pending)
{
  unsigned line;
  cp32_trace_exception_stack(cp32_irq_saved_owner != NIL_PROC &&
      cp32_irq_saved_owner->p_nr > LOW_USER ? 4:1);
  for (line = 0; line < 32; line++) {
    uint32_t bit = 1u << line;
    if ((pending & bit) == 0) continue;
    if (cp32_irq_handlers[line] != (cp32_irq_handler_t)0)
      cp32_irq_handlers[line](frame);
    else
      cp32_irq_unknown_count++;
  }
}

/* Recurring timer diagnostics: retain startup samples, then report sparsely. */
#define CP32_TIMER_TRACE_INTERVAL 5000u

CP32_IRAM_EXT PRIVATE void cp32_print_irq_status(void)
{
#if CP32_VERBOSE_DIAGNOSTICS
  int owner = cp32_irq_saved_owner != NIL_PROC ? cp32_irq_saved_owner->p_nr : 9999;
  int selected = proc_ptr != NIL_PROC ? proc_ptr->p_nr : 9999;
  int handed_off = cp32_irq_saved_owner != NIL_PROC &&
      proc_ptr != NIL_PROC && cp32_irq_saved_owner != proc_ptr;
  usbj_print("[IRQ V68 count="); usbj_print_u32(cp32_timer_irq_ticks);
  usbj_print(" nest="); usbj_print_u32((uint32_t)k_reenter);
  usbj_print(" owner="); usbj_print_u32((uint32_t)owner);
  usbj_print(" selected="); usbj_print_u32((uint32_t)selected);
  usbj_print(" handoff="); usbj_print_u32((uint32_t)handed_off);
  usbj_print(" gates="); usbj_print_u32((uint32_t)(cp32_clock_irq_bridge_enabled && cp32_context_handoff_gate));
  usbj_print(" unknown="); usbj_print_u32(cp32_irq_unknown_count);
  usbj_print(" clock-msgs="); usbj_print_u32(cp32_clock_dispatch_count);
  usbj_print("]\r\n");
  cp32_irq_status_reports++;
#endif
}

/* Removable bring-up diagnostics.  Capture before/after rearm without USB
 * output between the counter read and comparator load.  The first two
 * samples prove a second delivery; later samples are limited to CP32_TIMER_TRACE_INTERVAL ticks.
 */
#if CP32_VERBOSE_DIAGNOSTICS
struct cp32_systimer_sample {
  uint64_t counter;
  uint64_t target;
  uint32_t conf, raw, status;
};
PRIVATE struct cp32_systimer_sample cp32_systimer_before;
PRIVATE struct cp32_systimer_sample cp32_systimer_after;
PRIVATE uint64_t cp32_systimer_deadline;
PRIVATE int cp32_systimer_sample_ready;

CP32_IRAM_EXT PRIVATE int cp32_systimer_trace_due(void)
{
  return cp32_timer_irq_ticks <= 2 || (cp32_timer_irq_ticks % CP32_TIMER_TRACE_INTERVAL) == 0;
}

CP32_IRAM_EXT PRIVATE void cp32_systimer_capture(struct cp32_systimer_sample *s)
{
  s->counter = systimer_unit0_read();
  s->target = systimer_target0_read();
  s->conf = REG_READ(SYSTIMER_CONF_REG);
  s->raw = REG_READ(SYSTIMER_INT_RAW_REG);
  s->status = REG_READ(SYSTIMER_INT_ST_REG);
}

CP32_IRAM_EXT PRIVATE void cp32_systimer_print_ticks(uint64_t ticks)
{
  usbj_print_hex32((uint32_t)(ticks >> 32));
  usbj_print(":");
  usbj_print_hex32((uint32_t)ticks);
}

CP32_IRAM_EXT PRIVATE void cp32_systimer_print_sample(
    const char *phase, const struct cp32_systimer_sample *s)
{
  usbj_print("[SYSTIMER V44 n="); usbj_print_u32(cp32_timer_irq_ticks);
  usbj_print(phase);
  usbj_print(" now="); cp32_systimer_print_ticks(s->counter);
  usbj_print(" target="); cp32_systimer_print_ticks(s->target);
  usbj_print(" conf="); usbj_print_hex32(s->conf);
  usbj_print(" raw="); usbj_print_hex32(s->raw);
  usbj_print(" st="); usbj_print_hex32(s->status);
  usbj_print("]\r\n");
}
#endif

CP32_IRAM_EXT PRIVATE void cp32_systimer_report_return(void)
{
#if CP32_VERBOSE_DIAGNOSTICS
  uint32_t intenable, pending, ps;
  struct proc *rp;
  if (!cp32_systimer_sample_ready) return;
  cp32_systimer_sample_ready = 0;
  __asm__ volatile("rsr %0, intenable" : "=a"(intenable));
  __asm__ volatile("rsr %0, interrupt" : "=a"(pending));
  __asm__ volatile("rsr %0, ps" : "=a"(ps));
  rp = (struct proc *)(cp32_context_handoff_gate ?
      cp32_irq_return_proc : cp32_irq_saved_owner);

  cp32_systimer_print_sample(" before", &cp32_systimer_before);
  cp32_systimer_print_sample(" after", &cp32_systimer_after);
  usbj_print("[SYSTIMER V44 return deadline=");
  cp32_systimer_print_ticks(cp32_systimer_deadline);
  usbj_print(" ena="); usbj_print_hex32(REG_READ(SYSTIMER_INT_ENA_REG));
  usbj_print(" ien="); usbj_print_hex32(intenable);
  usbj_print(" pending="); usbj_print_hex32(pending);
  usbj_print(" ps="); usbj_print_hex32(ps);
  usbj_print(" pc="); usbj_print_hex32(rp == NIL_PROC ? 0 : rp->p_reg.pc);
  usbj_print(" sp="); usbj_print_hex32(rp == NIL_PROC ? 0 : rp->p_reg.sp);
  /* RFE clears EXCM; show the status the selected context will run with. */
  usbj_print(" psout=");
  usbj_print_hex32(rp == NIL_PROC ? 0 : (rp->p_reg.psw & ~0x10u));
  usbj_print(" frame="); usbj_print_u32(cp32_irq_return_frame_check());
  usbj_print("]\r\n");
#endif
}

/* Removable trace of initial FS entry and its first scheduled resumption. */
CP32_IRAM_EXT PRIVATE void cp32_trace_fs_return(void)
{
#if CP32_VERBOSE_DIAGNOSTICS
  static unsigned reports;
  struct proc *rp = (struct proc *)cp32_irq_return_proc;
  if (!cp32_context_handoff_gate || rp == NIL_PROC ||
      rp->p_nr != FS_PROC_NR || reports >= 2) return;
  reports++;
  usbj_print("[CTX V44 FS-RETURN n="); usbj_print_u32(reports);
  usbj_print(" tick="); usbj_print_u32(cp32_timer_irq_ticks);
  usbj_print(" pc="); usbj_print_hex32(rp->p_reg.pc);
  usbj_print(" sp="); usbj_print_hex32(rp->p_reg.sp);
  usbj_print(" a0="); usbj_print_hex32(rp->p_reg.a[0]);
  usbj_print(" a15="); usbj_print_hex32(rp->p_reg.a[15]);
  usbj_print(" sar="); usbj_print_hex32(rp->p_reg.sar);
  usbj_print(" lcount="); usbj_print_hex32(rp->p_reg.lcount);
  usbj_print(" frame="); usbj_print_u32(cp32_irq_return_frame_check());
  usbj_print("]\r\n");
#endif
}

/* Removable trace after a real receive returns to CLOCK's task stack. */
CP32_IRAM_EXT PRIVATE void cp32_trace_clock_receive(void)
{
  static unsigned received;
  int saved_ps;
  if (++received > 2 && received % 5000 != 0) return;
  saved_ps = lock_save();
  usbj_print("[CLOCK V44 received="); usbj_print_u32(received);
  usbj_print(" type="); usbj_print_u32((uint32_t)mc.m_type);
  usbj_print(" source="); usbj_print_u32((uint32_t)mc.m_source);
  usbj_print(" tick="); usbj_print_u32(cp32_timer_irq_ticks);
  usbj_print(" owner="); usbj_print_u32((uint32_t)proc_ptr->p_nr);
  usbj_print(" resumed=");
  usbj_print_u32((uint32_t)(proc_ptr == proc_addr(CLOCK) &&
      current_proc == proc_ptr && proc_ptr->p_flags == 0 &&
      !proc_ptr->p_blocked_frame_valid && k_reenter == 0));
  usbj_print("]\r\n");
  restore_lock(saved_ps);
}

/*===========================================================================*
 *                              clock_task                                    *
 *===========================================================================*/
CP32_IRAM_EXT PUBLIC void clock_task()
{
  static unsigned clock_task_reports;
/* Main program of clock task.  It corrects realtime by adding pending
 * ticks seen only by the interrupt handler, then dispatches based on
 * the message type.
 */
  int opcode;

  #if CP32_VERBOSE_DIAGNOSTICS
  if (++clock_task_reports == 1 || (clock_task_reports % 50) == 0)
    usbj_print("[CLOCK_TASK]\r\n");
  #endif

  /* Boot already initialized and routed SYSTIMER; retain accumulated ticks. */

  while (TRUE) {
    if (receive(ANY, &mc) != OK)
      panic("CLOCK receive failed", NO_NUM);
    opcode = mc.m_type;
    if (opcode == HARD_INT && mc.m_source != HARDWARE)
      panic("CLOCK interrupt source", mc.m_source);
    cp32_trace_clock_receive();
    if (cp32_clock_task_dispatch(opcode) && send(mc.m_source, &mc) != OK)
      panic("CLOCK reply failed", NO_NUM);
  }
}

/* Dispatch one already-received CLOCK message.  Keeping this separate makes
 * the task-context behavior testable before its blocking loop is enabled. */
CP32_IRAM_EXT PUBLIC int cp32_clock_task_dispatch(int opcode)
{
  int saved_ps = lock_save();
  cp32_clock_dispatch_count++;
  realtime += pending_ticks;
  pending_ticks = 0;
  restore_lock(saved_ps);

  switch (opcode) {
    case HARD_INT:    do_clocktick();      break;
    case GET_UPTIME:  do_getuptime();      break;
    case GET_TIME:    do_get_time();       break;
    case SET_TIME:    do_set_time(&mc);    break;
    case SET_ALARM:   do_setalarm(&mc);    break;
    case SET_SYNC_AL: do_setsyn_alrm(&mc); break;
    default: panic("clock task got bad message", mc.m_type);
  }
  mc.m_type = OK;
  return opcode != HARD_INT;
}


/*===========================================================================*
 *                              do_clocktick                                  *
 *===========================================================================*/
CP32_IRAM_EXT PRIVATE void do_clocktick()
{
/* Called on clock ticks when significant work is needed (alarm expired,
 * or quantum used up).  Not called on every tick.
 */
  register struct proc *rp;
  register int proc_nr;

  if (next_alarm <= realtime) {
    /* An alarm may have gone off; the process may have exited, so check. */
    next_alarm = LONG_MAX;
    for (rp = BEG_PROC_ADDR; rp < END_PROC_ADDR; rp++) {
      if (rp->p_alarm != 0) {
        if (rp->p_alarm <= realtime) {
          /* Timer expired: signal user process or call task watchdog. */
          proc_nr = proc_number(rp);
          if (watch_dog[proc_nr + NR_TASKS]) {
            watchdog_proc = proc_nr;
            (*watch_dog[proc_nr + NR_TASKS])();
          } else {
            cause_sig(proc_nr, SIGALRM);
          }
          cp32_clock_alarm_expiries++;
          rp->p_alarm = 0;
        }
        /* Track the nearest future alarm. */
        if (rp->p_alarm != 0 && rp->p_alarm < next_alarm)
          next_alarm = rp->p_alarm;
      }
    }
  }

  /* If a user process has been running too long, pick another one. */
  /* The ISR owns the quantum countdown.  At the boundary it routes here;
   * reset the counter once, avoiding the historical double decrement. */
  {
    int saved_ps = lock_save();
    if (sched_ticks == 1) {
      /* The timer IRQ already schedules every tick using a captured frame.
       * A task-level sched() would change the owner without saving CLOCK's
       * live stack. Reset quantum state here; leave selection to IRQ/RFE. */
      sched_ticks = SCHED_RATE;
      prev_ptr = bill_ptr;
    }
    restore_lock(saved_ps);
  }

#if (SHADOWING == 1)
  if (rdy_head[SHADOW_Q]) unshadow(rdy_head[SHADOW_Q]);
#endif
}


/*===========================================================================*
 *                              do_getuptime                                  *
 *===========================================================================*/
CP32_IRAM_EXT PRIVATE void do_getuptime()
{
/* Return the current clock uptime in ticks. */
  mc.NEW_TIME = realtime;
}


/*===========================================================================*
 *                              get_uptime                                    *
 *===========================================================================*/
CP32_IRAM_EXT PUBLIC clock_t get_uptime()
{
/* Return uptime in ticks for callers outside the clock task.
 * Guards pending_ticks with lock/unlock to get a consistent snapshot.
 */
  clock_t uptime;
  int saved_ps = lock_save();
  uptime = realtime + pending_ticks;
  restore_lock(saved_ps);
  return uptime;
}


/*===========================================================================*
 *                              do_get_time                                   *
 *===========================================================================*/
CP32_IRAM_EXT PRIVATE void do_get_time()
{
/* Return the current wall-clock time in seconds. */
  mc.NEW_TIME = boot_time + realtime / HZ;
}


/*===========================================================================*
 *                              do_set_time                                   *
 *===========================================================================*/
CP32_IRAM_EXT PRIVATE void do_set_time(m_ptr)
message *m_ptr;
{
/* Set the real time clock.  Only the superuser can use this call. */
  boot_time = m_ptr->NEW_TIME - realtime / HZ;
}


/*===========================================================================*
 *                              do_setalarm                                   *
 *===========================================================================*/
CP32_IRAM_EXT PRIVATE void do_setalarm(m_ptr)
message *m_ptr;
{
/* A process wants an alarm signal or a task wants a watchdog function
 * called after a specified interval.
 */
  register struct proc *rp;
  int        proc_nr;       /* which process wants the alarm    */
  long       delta_ticks;   /* how many ticks until alarm fires */
  watchdog_t function;      /* function to call (tasks only)    */

  proc_nr     = m_ptr->CLOCK_PROC_NR;
  delta_ticks = m_ptr->DELTA_TICKS;
  function    = (watchdog_t) m_ptr->FUNC_TO_CALL;

  rp = proc_addr(proc_nr);
  mc.SECONDS_LEFT = (rp->p_alarm == 0 ? 0 : (rp->p_alarm - realtime) / HZ);
  if (!istaskp(rp)) function = 0;    /* user processes get signaled, not called */
  common_setalarm(proc_nr, delta_ticks, function);
}


/*===========================================================================*
 *                              do_setsyn_alrm                                *
 *===========================================================================*/
CP32_IRAM_EXT PRIVATE void do_setsyn_alrm(m_ptr)
message *m_ptr;
{
/* A process wants a synchronous alarm. */
  register struct proc *rp;
  int  proc_nr;
  long delta_ticks;

  proc_nr     = m_ptr->CLOCK_PROC_NR;
  delta_ticks = m_ptr->DELTA_TICKS;

  rp = proc_addr(proc_nr);
  mc.SECONDS_LEFT = (rp->p_alarm == 0 ? 0 : (rp->p_alarm - realtime) / HZ);
  common_setalarm(proc_nr, delta_ticks, cause_alarm);
}


/*===========================================================================*
 *                              common_setalarm                               *
 *===========================================================================*/
CP32_IRAM_EXT PRIVATE void common_setalarm(proc_nr, delta_ticks, function)
int        proc_nr;
long       delta_ticks;
watchdog_t function;
{
/* Record an alarm request and recompute next_alarm. */
  register struct proc *rp;

  rp = proc_addr(proc_nr);
  rp->p_alarm = (delta_ticks == 0 ? 0 : realtime + delta_ticks);
  watch_dog[proc_nr + NR_TASKS] = function;

  /* Recompute which alarm fires next. */
  next_alarm = LONG_MAX;
  for (rp = BEG_PROC_ADDR; rp < END_PROC_ADDR; rp++)
    if (rp->p_alarm != 0 && rp->p_alarm < next_alarm)
      next_alarm = rp->p_alarm;
}

/* Bounded bring-up hook: arm a task watchdog without entering the clock task
 * service loop.  The normal clock ISR/do_clocktick path performs the expiry. */
CP32_IRAM_EXT PRIVATE void cause_alarm()
{
/* Called when a synchronous alarm fires.  Notify the syn_alrm_task.
 * watchdog_proc holds the proc_nr of the target (set just before call).
 */
  message mess;

  syn_table[watchdog_proc + NR_TASKS] = TRUE;
  if (!syn_al_alive) send(SYN_ALRM_TASK, &mess);
}


/*===========================================================================*
 *                              syn_alrm_task                                 *
 *===========================================================================*/
CP32_IRAM_EXT PUBLIC void syn_alrm_task()
{
/* Main program of the synchronous alarm task.
 * Receives wake-ups from cause_alarm() (clock task ISR context) and
 * forwards a CLOCK_INT message to each process that registered a
 * synchronous alarm.  Synchronous alarms are received by a process
 * at a known point in its code (when it is blocked in receive()), unlike
 * signals or watchdog callbacks which can arrive asynchronously.
 */
  message mess;
  int  work_done;
  int *al_ptr;
  int  i;

  syn_al_alive = TRUE;
  for (i = 0, al_ptr = syn_table; i < NR_TASKS + NR_PROCS; i++, al_ptr++)
    *al_ptr = FALSE;

  while (TRUE) {
    work_done = TRUE;
    for (i = 0, al_ptr = syn_table; i < NR_TASKS + NR_PROCS; i++, al_ptr++) {
      if (*al_ptr) {
        *al_ptr       = FALSE;
        mess.m_type   = CLOCK_INT;
        send(i - NR_TASKS, &mess);
        work_done = FALSE;
      }
    }
    if (work_done) {
      syn_al_alive = FALSE;
      receive(CLOCK, &mess);
      syn_al_alive = TRUE;
    }
  }
}


/*===========================================================================*
 *                              clock_handler                                 *
 *===========================================================================*/
/* MINIX clock.c charges the interrupted process and bills task time to the
 * current user. CP32 irq.S increments from zero to one on first entry, unlike
 * MINIX's outer-entry zero convention. Capture ownership before any wakeup. */
CP32_IRAM_EXT static void cp32_clock_charge(unsigned ticks)
{
  struct proc *owner=k_reenter>1 ? proc_addr(HARDWARE):
    k_reenter==1 ? (struct proc *)cp32_irq_saved_owner:proc_ptr;
  struct proc *billed=bill_ptr;
  if(owner==NIL_PROC)owner=proc_addr(HARDWARE);
  /* Charge only the interrupted application's ticks against its slice.
   * Kernel work between two user returns must not rotate the next sibling
   * into the physical window. Account a batched tick crossing a boundary. */
  cp32_partial_slice = k_reenter == 1 && owner->p_nr > LOW_USER &&
      ticks < SCHED_RATE - ((unsigned)owner->user_time % SCHED_RATE)
      ? owner : NIL_PROC;
  cp32_clock_accounted_ticks+=ticks;
  owner->user_time+=ticks;
  if(billed!=NIL_PROC && owner!=billed && owner!=proc_addr(IDLE))
    billed->sys_time+=ticks;
}

PRIVATE int clock_handler(irq)
int irq;
{
/* ISR: called on every SYSTIMER TARGET0 alarm (i.e., every Minix clock tick).
 * Kept deliberately short — heavy work is deferred to do_clocktick() which
 * runs in the clock task context via interrupt(CLOCK).
 *
 * Variable safety:
 *   k_reenter      — read-only here; safe without lock.
 *   proc_ptr, bill_ptr — pointers always valid; worst case wrong process
 *                        gets billed for one tick.
 *   pending_ticks  — protected by lock/unlock in clock_task().
 *   lost_ticks     — protected by lock/unlock in system.c.
 *   sched_ticks, prev_ptr — benign races; do_clocktick() corrects them.
 *   next_alarm, rdy_head  — tested, not modified; rare race only delays
 *                            do_clocktick() by one tick.
 */
  register unsigned ticks;
  clock_t now;

  /* The registered device handler owns acknowledgement: clearing the level
   * source before assembly reads INTERRUPT can hide it from dispatch. */
#if CP32_VERBOSE_DIAGNOSTICS
  if (cp32_systimer_trace_due()) cp32_systimer_capture(&cp32_systimer_before);
#endif
  {
    uint64_t deadline = systimer_target0_rearm();
#if CP32_VERBOSE_DIAGNOSTICS
    if (cp32_systimer_trace_due()) {
      cp32_systimer_deadline = deadline;
      cp32_systimer_capture(&cp32_systimer_after);
      cp32_systimer_sample_ready = 1;
    }
#endif
  }

  ticks=lost_ticks+1;
  lost_ticks=0;
  cp32_clock_charge(ticks);

  /* Wakeups can select another process; account the interrupted owner first. */
  cp32_tty_poll_tick();
  /* MM wakes for a parked read or an expired application alarm. */
  if(cp32_runtime_needs_tick())interrupt(MM_PROC_NR);

  /* Step 4: Accumulate ticks; compute virtual 'now' for alarm/TTY checks. */
  pending_ticks += ticks;
  now = realtime + pending_ticks;

  /* Step 5: Wake TTY if its timeout has expired. */
  if (tty_timeout != 0 && tty_timeout <= now) tty_wakeup(now);

  /* Step 6: Switch to do_clocktick() if:
 *   (a) an alarm has expired, OR
 *   (b) the scheduling quantum is up AND the current bill_ptr has not
 *       changed since last tick AND a user process is waiting to run.
 * Occasional false positives are harmless (do_clocktick is idempotent).
 */
  if (next_alarm <= now ||
      (sched_ticks == 1 &&
       (rdy_head[TASK_Q] != NIL_PROC ||
        rdy_head[SERVER_Q] != NIL_PROC ||
        rdy_head[USER_Q] != NIL_PROC))) {
    interrupt(CLOCK);
    return 1;       /* re-enable interrupts */
  }

  /* Step 7: Count down the scheduling quantum. */
  if (--sched_ticks == 0) {
    sched_ticks = SCHED_RATE;   /* reset quantum        */
    prev_ptr    = bill_ptr;     /* new previous process */
  }

  return 1;   /* re-enable clock interrupt */
}

/* Called from the level-1 handler; disabled until scheduler handoff is safe. */
/* Keep the periodic IRQ entry with the low-IRAM dispatcher. */
PUBLIC void cp32_timer_irq_dispatch(cp32_irq_frame_t *frame)
{
  static unsigned rfe_trace_count;
  cp32_clock_irq_bridge_calls++;
  if (frame == 0)
    return;
  cp32_timer_irq_ticks++;
  cp32_trace_launch_tick();
  if ((((uintptr_t) frame) & 0x0Fu) == 0)
    cp32_clock_irq_frame_aligned_calls++;
  if ((uintptr_t) frame >= (uintptr_t) _stack_bottom &&
      (uintptr_t) frame + sizeof(*frame) <= (uintptr_t) _stack_top)
    cp32_clock_irq_frame_stack_calls++;

  /* Run the MINIX clock path first; the separate handoff gate below controls
   * whether the selected process frame is handed back to the IRQ return path. */
  if (cp32_clock_irq_bridge_enabled)
    clock_handler(0);
  unhold();

  /* The clock path may schedule while outside the IRQ-owned return contract.
   * Reconcile once here, while publication is explicitly owned by this IRQ. */
  /* Quantum expiry must never bypass the validated IRQ handoff gate. */
  if (cp32_context_handoff_gate && k_reenter <= 1 &&
      (rdy_head[TASK_Q] != NIL_PROC || rdy_head[SERVER_Q] != NIL_PROC ||
       rdy_head[USER_Q] != NIL_PROC)) {
    cp32_irq_dispatch_active = 1;
    sched();
    /* sched()/pick_proc() has now produced the authoritative selection.
     * Capture it immediately; later clock bookkeeping may change the global
     * selection pointer before the assembly return contract is finalized. */
    if (proc_ptr != NIL_PROC && proc_ptr->p_nr == FS_PROC_NR &&
        proc_ptr->p_flags == 0) {
      cp32_irq_return_proc = proc_ptr;
      current_proc = proc_ptr;
    }
  }

  /* The process handoff is deliberately a second gate.  This keeps the
   * validated clock/IRQ bridge testable without selecting another process. */
  extern volatile int cp32_context_handoff_gate;
  extern struct proc *current_proc;
  extern volatile struct proc *cp32_last_selected_fs;
  extern volatile uint32_t cp32_sched_sequence;
  static unsigned fs_publish_reported;
  static unsigned return_owner_reported;
  /* During the CP32 handoff probe, any runnable queue is eligible. The
   * previous TASK_Q-only gate starved synthetic user-range stress entries
   * after scheduler queue classification was corrected. */
  if (cp32_context_handoff_gate &&
      (current_proc == NIL_PROC || proc_ptr == NIL_PROC ||
       current_proc != proc_ptr))
    cp32_handoff_owner_mismatch_count++;
  if (cp32_context_handoff_gate && current_proc != NIL_PROC &&
      proc_ptr != NIL_PROC && current_proc == proc_ptr &&
      proc_ptr->p_flags != 0)
    cp32_handoff_blocked_target_count++;
  /* The queue-selection pass above already performed the scheduling step.
   * Do not schedule a second time here: that would consume a newly selected
   * FS/user frame before the IRQ return path can publish it. */

  /* Preserve a runnable FS selection across the legacy clock/unhold path.
   * This is the bridge until the full assembly context switch replaces the
   * bring-up scheduler. */
  if (cp32_last_selected_fs != NIL_PROC &&
      cp32_last_selected_fs->p_flags == 0 &&
      (proc_ptr == NIL_PROC || proc_ptr->p_nr == IDLE ||
       proc_ptr->p_nr == FS_PROC_NR)) {
    proc_ptr = (struct proc *)cp32_last_selected_fs;
    current_proc = (struct proc *)cp32_last_selected_fs;
    cp32_irq_return_proc = cp32_last_selected_fs;
    if (!fs_publish_reported) {
      fs_publish_reported = 1;
      usbj_print("[SCHED fs-publish flags=");
      usbj_print_u32((uint32_t)cp32_last_selected_fs->p_flags);
      usbj_print(" pc=");
      usbj_print_hex32((uint32_t)cp32_last_selected_fs->p_reg.pc);
      usbj_print(" sp=");
      usbj_print_hex32((uint32_t)cp32_last_selected_fs->p_reg.sp);
      usbj_print(" owner=");
      usbj_print_u32((uint32_t)cp32_irq_return_proc->p_nr);
      usbj_print("]\r\n");
    }
  }
  if (!return_owner_reported) {
    return_owner_reported = 1;
    usbj_print("[SCHED return-state owner=");
    usbj_print_u32(cp32_irq_return_proc == NIL_PROC ? 0xFFFFFFFFu :
                   (uint32_t)cp32_irq_return_proc->p_nr);
    usbj_print(" flags=");
    usbj_print_u32(cp32_irq_return_proc == NIL_PROC ? 0xFFFFFFFFu :
                   (uint32_t)cp32_irq_return_proc->p_flags);
    usbj_print(" selected=");
    usbj_print_u32(proc_ptr == NIL_PROC ? 0xFFFFFFFFu :
                   (uint32_t)proc_ptr->p_nr);
    usbj_print(" fs=");
    usbj_print_u32(cp32_last_selected_fs == NIL_PROC ? 0xFFFFFFFFu :
                   (uint32_t)cp32_last_selected_fs->p_nr);
    usbj_print("]\r\n");
  }
  cp32_irq_dispatch_active = 0;
  cp32_partial_slice = NIL_PROC;
  /* The low-level IRQ return address for IDLE is an internal assembly loop.
   * Returning there bypasses kernel_idle_loop(), so future FS wakeups can
   * never be observed. Restore the C idle entry whenever IDLE is returned. */
  if (cp32_irq_return_proc != NIL_PROC &&
      cp32_irq_return_proc->p_nr == IDLE) {
    cp32_irq_return_proc->p_reg.pc = (reg_t)kernel_idle_loop;
    cp32_irq_return_proc->p_reg.psw = 0x100;
  }
  if (cp32_irq_return_proc == NIL_PROC ||
      cp32_irq_return_proc->p_flags != 0) {
    #if CP32_VERBOSE_DIAGNOSTICS
    static unsigned rfe_overwrite_reports;
    if (cp32_irq_return_proc != NIL_PROC &&
        cp32_irq_return_proc->p_nr == FS_PROC_NR &&
        (rfe_overwrite_reports++ == 0 ||
         (rfe_overwrite_reports % 1000) == 0)) {
      usbj_print("[RFE overwrite fs-flags=");
      usbj_print_u32((uint32_t)cp32_irq_return_proc->p_flags);
      usbj_print(" new=");
      usbj_print_u32((uint32_t)proc_ptr->p_nr);
      usbj_print("]\r\n");
    }
    #endif
    cp32_irq_return_proc = proc_ptr;
  }
  if (cp32_irq_return_proc != NIL_PROC &&
      cp32_irq_return_proc->p_nr == FS_PROC_NR &&
      cp32_irq_return_frame_check()) {
    static unsigned frame_check_reported;
    if (!frame_check_reported) {
      frame_check_reported = 1;
      usbj_print("[IRQ return-frame=1 owner=");
      usbj_print_u32((uint32_t)cp32_irq_return_proc->p_nr);
      usbj_print("]\r\n");
    }
  }
  #if CP32_VERBOSE_DIAGNOSTICS
  if (rfe_trace_count == 0) {
    usbj_print("[RFE publish target=");
    usbj_print_u32((uint32_t)cp32_irq_return_proc->p_nr);
    usbj_print(" current=");
    usbj_print_u32((uint32_t)current_proc->p_nr);
    usbj_print(" seq=");
    usbj_print_u32(cp32_sched_sequence);
    usbj_print("]\r\n");
  }
  /* This is intentionally adjacent to the scheduler call: it records the
   * frame selected for the assembly rfi path, without tracing every IRQ. */
  if (cp32_irq_return_proc != NIL_PROC &&
      (rfe_trace_count++ == 0 || (rfe_trace_count % CP32_TIMER_TRACE_INTERVAL) == 0)) {
    usbj_print("[RFE target=");
    usbj_print_u32((uint32_t)cp32_irq_return_proc->p_nr);
    usbj_print(" current=");
    usbj_print_u32(current_proc == NIL_PROC ? 0xFFFFFFFFu :
                   (uint32_t)current_proc->p_nr);
    usbj_print(" seq=");
    usbj_print_u32(cp32_sched_sequence);
    usbj_print(" pc=");
    usbj_print_hex32((uint32_t)cp32_irq_return_proc->p_reg.pc);
    usbj_print(" ps=");
    usbj_print_hex32((uint32_t)cp32_irq_return_proc->p_reg.psw);
    usbj_print("]\r\n");
  }
  #endif

  cp32_trace_fs_return();
  cp32_systimer_report_return();
  /* Stable bring-up status: first IRQ, then every CP32_TIMER_TRACE_INTERVAL IRQs. */
  if (cp32_irq_status_reports == 0 || (cp32_timer_irq_ticks % CP32_TIMER_TRACE_INTERVAL) == 0)
    cp32_print_irq_status();
}

/* Start the bare-metal clock source and its registered level-1 IRQ route. */
PUBLIC void systimer_irq_start()
{
  /* Initialize clock state once, before IRQs and scheduled tasks start.
   * CLOCK must not reset pending ticks or reprogram a live deadline. */
  realtime = 0;
  pending_ticks = 0;
  next_alarm = LONG_MAX;
  sched_ticks = SCHED_RATE;
  prev_ptr = NIL_PROC;

  /* Route SYSTIMER TARGET0 to CPU interrupt 2.  Enabling INTENABLE alone is
   * insufficient: the ESP32-S3 interrupt matrix defaults this source to no
   * CPU line, which otherwise leaves the kernel idle with ticks at zero. */
  /* The map register is source-specific; its value is the destination CPU
   * interrupt number, not the SYSTIMER source ID. */
  REG_WRITE(INTERRUPT_CORE0_SYSTIMER_TARGET0_INT_MAP_REG,
            CP32_SYSTIMER_CPU_INT);
  cp32_irq_register(CP32_SYSTIMER_CPU_INT, cp32_timer_irq_dispatch);
  /* The early probe previously programmed TARGET0 without starting the
   * SYSTIMER clock or UNIT0, so its counter never advanced and no alarm could
   * become pending. */
  REG_SET_BIT(SYSTIMER_CONF_REG, SYSTIMER_CLK_EN |
              SYSTIMER_TIMER_UNIT0_WORK_EN);
  /* The ISR explicitly arms the next deadline after each acknowledge, so
   * use one-shot alarm mode instead of mixing periodic and one-shot control. */
  REG_CLR_BIT(SYSTIMER_CONF_REG, SYSTIMER_TARGET0_WORK_EN);
  systimer_enable_target0_alarm();
  systimer_target0_rearm();
  usbj_print("[BOOT SYSTIMER V44 conf=");
  usbj_print_hex32(REG_READ(SYSTIMER_CONF_REG));
  usbj_print(" target=");
  usbj_print_hex32(REG_READ(SYSTIMER_TARGET0_CONF_REG));
  usbj_print(" ena=");
  usbj_print_hex32(REG_READ(SYSTIMER_INT_ENA_REG));
  usbj_print(" raw=");
  usbj_print_hex32(REG_READ(SYSTIMER_INT_RAW_REG));
  usbj_print("]\r\n");
  enable_irq(CP32_SYSTIMER_CPU_INT);
  /* Startup may leave PS.INTLEVEL raised while boot diagnostics run.
   * enable_irq() preserves that state; explicitly open the CPU gate before
   * entering the idle loop so the mapped level-1 IRQ can be taken. */
}


/*===========================================================================*
 *                              clock_stop                                    *
 *===========================================================================*/
CP32_IRAM_EXT PUBLIC void clock_stop()
{
/* Shut down the clock interrupt.  Called during system reboot to prevent
 * spurious ticks while the kernel is tearing down.
 */

  /* Mask TARGET0 inside SYSTIMER so no new alarms fire. */
  REG_CLR_BIT(SYSTIMER_INT_ENA_REG, SYSTIMER_TARGET0_INT_BIT);

  /* Clear any already-pending TARGET0 flag. */
  REG_WRITE(SYSTIMER_INT_CLR_REG, SYSTIMER_TARGET0_INT_BIT);

  /* Stop the UNIT0 counter. */
  REG_CLR_BIT(SYSTIMER_CONF_REG, SYSTIMER_TIMER_UNIT0_WORK_EN);

  /* Disable the CPU-side interrupt line. */
  disable_irq(CP32_SYSTIMER_CPU_INT);
}

/*===========================================================================*
 *                              milli_start                                   *
 *===========================================================================*/
CP32_IRAM_EXT PUBLIC void milli_start(msp)
struct milli_state *msp;
{
/* Snapshot the SYSTIMER UNIT0 counter as the start reference for
 * subsequent calls to milli_elapsed().
 */
  msp->start_count = systimer_unit0_read();
}

/*===========================================================================*
 *                              milli_elapsed                                 *
 *===========================================================================*/
CP32_IRAM_EXT PRIVATE uint64_t cp32_u64_div_u32(uint64_t value, uint32_t divisor)
{
  uint64_t quotient = 0;
  uint64_t remainder = 0;
  int bit;

  if (divisor == 0) return 0;
  for (bit = 63; bit >= 0; bit--) {
    remainder = (remainder << 1) | ((value >> bit) & 1u);
    if (remainder >= divisor) {
      remainder -= divisor;
      quotient |= ((uint64_t)1 << bit);
    }
  }
  return quotient;
}

CP32_IRAM_EXT PUBLIC unsigned milli_elapsed(msp)
struct milli_state *msp;
{
/* Return milliseconds elapsed since milli_start().
 *
 * SYSTIMER UNIT0 is a 52-bit counter at 16 MHz (SYSTIMER_CLK_HZ = 16000000).
 *   elapsed_ms = delta_ticks / (SYSTIMER_CLK_HZ / 1000)
 *              = delta_ticks / 16000
 *
 * The subtraction wraps correctly even if UNIT0 overflows its 52-bit range
 * (overflow period ≈ 281474976710656 / 16000000 ≈ 17592186 seconds ≈ 203 days).
 * No accumulation loop is needed unlike the 8253 latch approach, because
 * SYSTIMER is a true free-running 64-bit (hardware-extended) counter.
 */
  uint64_t now   = systimer_unit0_read();
  uint64_t delta = now - msp->start_count;
  return (unsigned)cp32_u64_div_u32(delta, SYSTIMER_CLK_HZ / 1000);
}

/*===========================================================================*
 *                              milli_delay                                   *
 *===========================================================================*/
CP32_IRAM_EXT PUBLIC void milli_delay(millisec)
unsigned millisec;
{
/* Busy-wait for at least 'millisec' milliseconds.
 * Used during early boot and driver init before the clock task is running.
 * Safe to call from any context; does not rely on interrupts or the
 * Minix scheduler.
 */
  struct milli_state ms;
  milli_start(&ms);
  while (milli_elapsed(&ms) < millisec) {}
}
