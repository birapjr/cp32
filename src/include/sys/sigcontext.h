#ifndef _SIGCONTEXT_H
#define _SIGCONTEXT_H

/* The sigcontext structure is used by the sigreturn(2) system call.
 * sigreturn() is seldom called by user programs, but it is used internally
 * by the signal catching mechanism.
 */

#ifndef _ANSI_H
#include <ansi.h>
#endif

#ifndef _CONFIG_H
#include <minix/config.h>
#endif

#if !defined(CHIP)
#include "error, configuration is not known"
#endif

/* The following structure should match the stackframe_s structure used
 * by the kernel's context switching code.  Floating point registers should
 * be added in a different struct.
 */
#if (CHIP == ESP32_S3)
/* ESP32-S3 / Xtensa port: keep the signal register image aligned with the
 * minimal kernel frame in proc.h. Expand this as the trap handlers start to
 * save more architectural state.
 */
struct sigregs {
  reg_t sr_a0;
  reg_t sr_retreg;
  reg_t sr_fp;
  reg_t sr_pc;
  reg_t sr_sp;
  reg_t sr_psw;
};

struct sigframe {
  _PROTOTYPE( void (*sf_retadr), (void) );
  int sf_signo;
  int sf_code;
  struct sigcontext *sf_scp;
  int sf_fp;
  _PROTOTYPE( void (*sf_retadr2), (void) );
  struct sigcontext *sf_scpcopy;
};
#endif

struct sigcontext {
  int sc_flags;			/* sigstack state to restore */
  long sc_mask;			/* signal mask to restore */
  struct sigregs sc_regs;	/* register set to restore */
};

#define sc_a0 sc_regs.sr_a0
#define sc_retreg sc_regs.sr_retreg
#define sc_fp sc_regs.sr_fp
#define sc_pc sc_regs.sr_pc
#define sc_sp sc_regs.sr_sp
#define sc_psw sc_regs.sr_psw

/* Values for sc_flags.  Must agree with <minix/jmp_buf.h>. */
#define SC_SIGCONTEXT	2	/* nonzero when signal context is included */
#define SC_NOREGLOCALS	4	/* nonzero when registers are not to be
					saved and restored */

_PROTOTYPE( int sigreturn, (struct sigcontext *_scp)			);

#endif /* _SIGCONTEXT_H */
