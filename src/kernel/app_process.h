#ifndef APP_PROCESS_H
#define APP_PROCESS_H
/* MM-owned application runtime. Include kernel.h/proc.h before this header. */
#include <esp32s3/app_layout.h>
#include "../fs/fproc.h"
#include "../apps/hello/abi.h"
#define APP_IMAGE_BYTES 32768U
#define APP_IMAGE_BASE (APP_TEXT-0x6f0000U)
#define APP_WRITE 2001
#define APP_EXIT 2002
#define APP_GETPID 2003
#define APP_GETPPID 2004
#define APP_SBRK 2005
#define APP_READ 2006
#define APP_FILE 2007
#define MM_LAUNCH 2100
#define MM_FS_EXEC 2101
#define MM_FS_READ 2102
#define MM_JOB_DONE 2103
#define MM_FS_CLONE 2104
#define MM_FS_EXIT 2105
#define RUNTIME_WAIT 1U
#define RUNTIME_READ 2U
struct cp32_runtime_launch {
  unsigned entry,sp,heap,services;
  char name[16];
};
struct cp32_runtime_exec {
  struct proc *caller;
  struct cp32_app_exec_request request;
  unsigned backing,entry,sp,heap;
  char name[16];
};
/* Kept behind fproc.lifecycle to preserve the assembly-visible proc layout. */
struct cp32_fork_state {
  struct proc *owner;
  unsigned backing;
  unsigned waiting;
  message request;
  unsigned handlers[16];
  struct stackframe_s signal_frame;
  unsigned signal_mask,signal_active;
};
IRAM_EXT struct cp32_fork_state *runtime_state(struct proc *);
IRAM_EXT int runtime_is_app(const struct proc *);
IRAM_EXT int runtime_activate(struct proc *);
IRAM_EXT int runtime_can_run(struct proc *);
IRAM_EXT int runtime_needs_tick(void);
IRAM_EXT int runtime_read_pending(void);
/* MM dispatch returns1 if it handled the request, including deferred replies. */
IRAM_EXT int runtime_dispatch(message *);
IRAM_EXT void runtime_tick(void);
IRAM_EXT void runtime_interrupt(struct proc *);
IRAM_EXT void runtime_reply(struct proc *,int);
IRAM_EXT void init_task(void);
/* Implemented by the application/FS bridge. */
IRAM_EXT int shell_clone_launch(struct cp32_fproc *,unsigned);
IRAM_EXT void runtime_select_fs(struct proc *);
IRAM_EXT struct proc *application_window_owner(void);
IRAM_EXT unsigned application_window_busy(void);
/* Signal module: MM requests and final user return preparation. */
IRAM_EXT int runtime_signal_request(struct proc *,message *,int *);
IRAM_EXT void runtime_signal_return(struct proc *);
IRAM_EXT void runtime_signal_exec(struct proc *);
IRAM_EXT void runtime_signal_fork(struct proc *,struct proc *);
#endif
