/* Function prototypes. */

#ifndef PROTO_H
#define PROTO_H

/* Struct declarations. */
struct dpeth;
struct proc;
struct tty;
typedef struct cp32_irq_frame cp32_irq_frame_t;

/* main.c */
_PROTOTYPE( void main, (void)						);
_PROTOTYPE( void panic, (const char *s, int n)				);

/* hardware_init.c */
_PROTOTYPE( void cp32_hardware_reset, (void) );

/* misc.c */
_PROTOTYPE( void mem_init, (void)					);

/* klib32.S */
_PROTOTYPE( void phys_copy, (phys_bytes source, phys_bytes destination, phys_bytes bytecount)				);
_PROTOTYPE( void enable_irq, (unsigned irq)				);
_PROTOTYPE( int disable_irq, (unsigned irq)				);

/* mpx32.S */
_PROTOTYPE( void lock, (void)						);
_PROTOTYPE( void unlock, (void)						);
_PROTOTYPE( int lock_save, (void)					);
_PROTOTYPE( void restore_lock, (int saved_ps)			);

/* start.c */
_PROTOTYPE( char *k_getenv, (char *name)				);

/* printk.c */
_PROTOTYPE( void printk, (const char *fmt, ...)			);

/* context.c: no memory-map or runnable-state changes. */
_PROTOTYPE( int cp32_exec_frame, (struct proc *rp, reg_t pc, reg_t sp, reg_t argument) );

/* proc.c */
_PROTOTYPE( void interrupt, (int task)					);
_PROTOTYPE( int lock_mini_send, (struct proc *caller_ptr, int dest, message *m_ptr));
_PROTOTYPE( void lock_pick_proc, (void)					);
_PROTOTYPE( void lock_ready, (struct proc *rp)				);
_PROTOTYPE( void lock_sched, (void)					);
_PROTOTYPE( void lock_unready, (struct proc *rp)			);
_PROTOTYPE( int sys_call, (int function, int src_dest, message *m_ptr)	);
_PROTOTYPE( void unhold, (void)						);

/* system.c */
_PROTOTYPE( void cause_sig, (int proc_nr, int sig_nr)			);
_PROTOTYPE( void inform, (void)						);
_PROTOTYPE( void alloc_segments, (struct proc *rp)			);
_PROTOTYPE( phys_bytes numap, (int proc_nr, vir_bytes vir_addr, 
		vir_bytes bytes)					);
_PROTOTYPE( void sys_task, (void)					);
_PROTOTYPE( phys_bytes umap, (struct proc *rp, int seg, vir_bytes vir_addr,
		vir_bytes bytes)					);
_PROTOTYPE( phys_clicks cp32_mem_alloc, (phys_clicks clicks, int owner) );
_PROTOTYPE( int cp32_mem_free, (phys_clicks base, int owner) );
_PROTOTYPE( int cp32_mem_owned, (phys_clicks base, phys_clicks clicks, int owner) );
_PROTOTYPE( int cp32_mm_handle_request, (message *m) );

/* clock.c */
_PROTOTYPE( void clock_task, (void)					);
_PROTOTYPE( void clock_stop, (void)					);
_PROTOTYPE( clock_t get_uptime, (void)					);
_PROTOTYPE( void systimer_irq_start, (void)			);
_PROTOTYPE( void cp32_timer_irq_dispatch, (cp32_irq_frame_t *frame) );
_PROTOTYPE( void cp32_trace_exception_stack, (unsigned kind) );
_PROTOTYPE( void cp32_prepare_return, (struct proc *rp) );
_PROTOTYPE( void cp32_irq_dispatch, (cp32_irq_frame_t *frame, uint32_t pending) );
_PROTOTYPE( void syn_alrm_task, (void)					);

/* memory.c: MINIX /dev/ram task at MEM. */
_PROTOTYPE( void mem_task, (void) );

/* tty.c */
_PROTOTYPE( void handle_events, (struct tty *tp)                 );
_PROTOTYPE( void cp32_tty_poll_tick, (void)                     );
_PROTOTYPE( void tty_reply, (int code, int replyee, int proc_nr,
		int status)                                      );
_PROTOTYPE( void tty_wakeup, (clock_t now)				);

#endif /* PROTO_H */
