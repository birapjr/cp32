#ifndef FORK_H
#define FORK_H
IRAM_EXT int fork_bind(struct proc *);
/* Scheduler lock held, kernel stack required; no FS/wait/queue side effects. */
IRAM_EXT int image_activate(struct proc *);
#define WAIT_LIVE (-1000)
IRAM_EXT int fork_disposition(int,unsigned);
IRAM_EXT int fork_sigmask(int,unsigned);
IRAM_EXT unsigned fork_sigpending(void);
IRAM_EXT int fork_signal_ready(int);
IRAM_EXT int fork_signal_target(struct proc *,int,unsigned);
IRAM_EXT int fork_live(void);
IRAM_EXT void fork_request(message *);
IRAM_EXT int fork_handoff(struct proc **,const message *);
/* Resource-bounded nested forks with cooperative exchange at any depth.
 * Exited children retain their process slots until wait collects them.
 * Parent image is backed by MM until child exit. */
IRAM_EXT int fork_start(struct proc **active,int pid);
IRAM_EXT int fork_active(void);
IRAM_EXT int fork_pid_used(int pid);
/* signal0 encodes normal exit; fatal signals occupy the low wait-status bits. */
IRAM_EXT int fork_finish(struct proc **active,int status,unsigned signal);
IRAM_EXT int fork_wait(int pid,void *status,unsigned options);
IRAM_EXT void fork_reset(void);
IRAM_EXT int process_group(int pid,int create);
#endif
