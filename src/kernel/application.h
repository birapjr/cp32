#ifndef APPLICATION_H
#define APPLICATION_H
#include "../mm/image.h"
struct cp32_fproc;
struct proc;
IRAM_EXT struct proc *application_window_owner(void);
IRAM_EXT int shell_app_poll(char *,unsigned);
IRAM_EXT int shell_clone_process(struct proc *,struct proc *);
IRAM_EXT void shell_drop_process(struct proc *);
/* Every live-window swap/restore must honor this synchronous I/O pin. */
IRAM_EXT unsigned application_window_busy(void);
IRAM_EXT struct proc *application_fault(unsigned cause,unsigned pc,unsigned ps);
IRAM_EXT struct cp32_fproc *shell_app_files_current(void);
int shell_app_files_fork(struct cp32_fproc *,unsigned);
void shell_app_files_exchange(struct cp32_fproc *);
void shell_app_files_restore(struct cp32_fproc *);
/* Launch an MM-owned foreground job; FS services every live process until
 * the root exits and all adopted descendants finish. Called only by FS. */
typedef void (*cp32_app_output)(const char *,unsigned);
IRAM_EXT int application_run(cp32_image_reader read,void *context,
    uint32_t size,unsigned argc,const char *const argv[],cp32_app_output output,int *status);
/* FS-owned foreground console bridge; returns byte count or error. */
IRAM_EXT int shell_app_input(char *buffer,unsigned count);
/* Foreground child owns a separate bounded fd namespace; FS context only. */
IRAM_EXT void shell_app_files_reset(void);
IRAM_EXT int shell_app_files_start(unsigned pid);
IRAM_EXT int shell_app_files_owner(unsigned pid);
IRAM_EXT void shell_app_files_exec(void);
IRAM_EXT int shell_app_file(unsigned op,int fd,void *buffer,unsigned arg);
IRAM_EXT int shell_exec_open(const char *path,unsigned *size);
IRAM_EXT void shell_exec_close(int fd);
IRAM_EXT int shell_app_read(void *context,uint32_t offset,unsigned char *buffer,unsigned count);
#endif
