/* MINIX FS services files while MM owns process creation, execution and exit.
 * Trusted call0 applications use a fixed execution window with private backing. */
#include "kernel.h"
#include "proc.h"
#include "application.h"
#include "app_process.h"
#include "launch_trace.h"
#include <minix/com.h>
#include <minix/callnr.h>
#include <termios.h>
#include <sys/ioctl.h>
static int app_busy;
static volatile unsigned application_io_pins;
static struct proc *application_io_owner;
extern struct proc *current_proc;
extern volatile struct proc *cp32_irq_return_proc;
extern int _sendrec(int,message *);
CP32_IRAM_EXT unsigned cp32_application_window_busy(void){return application_io_pins;}
CP32_IRAM_EXT struct proc *cp32_application_window_owner(void){return application_io_owner;}
/* Select and pin atomically: an intervening timer must not substitute another
 * process between selecting a buffer and dereferencing it in FS. */
CP32_IRAM_EXT static int application_pin(struct proc *p)
{
  int saved=lock_save(),r;
  if(application_io_pins){restore_lock(saved);return -16;}
  r=cp32_runtime_activate(p);
  if(!r){application_io_owner=p;application_io_pins=1;}
  restore_lock(saved);
  if(!r)cp32_runtime_select_fs(p);
  return r;
}
CP32_IRAM_EXT static void application_unpin(void)
{
  int saved=lock_save();application_io_pins=0;application_io_owner=NIL_PROC;restore_lock(saved);
}
CP32_IRAM_EXT static int application_getpid(void)
{
  message m;if(!cp32_runtime_is_app(current_proc))return -1;
  memset(&m,0,sizeof(m));m.m_type=APP_GETPID;
  return _sendrec(MM_PROC_NR,&m)==OK && m.m_source==MM_PROC_NR ? m.m_type:-1;
}
CP32_IRAM_EXT static int application_getppid(void)
{
  message m;if(!cp32_runtime_is_app(current_proc))return -1;
  memset(&m,0,sizeof(m));m.m_type=APP_GETPPID;
  return _sendrec(MM_PROC_NR,&m)==OK && m.m_source==MM_PROC_NR ? m.m_type:-1;
}
CP32_IRAM_EXT static void *application_sbrk(int increment)
{
  message m;if(!cp32_runtime_is_app(current_proc))return (void *)-1;
  memset(&m,0,sizeof(m));m.m_type=APP_SBRK;m.m1_i1=increment;
  if(_sendrec(MM_PROC_NR,&m)!=OK || m.m_source!=MM_PROC_NR || m.m_type!=OK)return (void *)-1;
  return m.m1_p1;
}
CP32_IRAM_EXT static int application_write(const char *buffer,unsigned count)
{
  message m;if(!cp32_runtime_is_app(current_proc) || count>256)return -1;
  memset(&m,0,sizeof(m));m.m_type=APP_WRITE;m.m1_p1=(char *)buffer;m.m1_i1=count;
  return _sendrec(FS_PROC_NR,&m)==OK && m.m_source==FS_PROC_NR ? m.m_type:-5;
}
CP32_IRAM_EXT static int application_read_fd(int fd,char *buffer,unsigned count)
{
  message m;if(!cp32_runtime_is_app(current_proc) || count>64)return -1;
  memset(&m,0,sizeof(m));m.m_type=APP_READ;m.m1_p1=buffer;m.m1_i1=count;m.m1_i2=fd;
  return _sendrec(MM_PROC_NR,&m)==OK && m.m_source==MM_PROC_NR ? m.m_type:-5;
}
CP32_IRAM_EXT static int application_read(char *buffer,unsigned count)
{ return application_read_fd(0,buffer,count); }
CP32_IRAM_EXT static int application_file(unsigned op,int fd,void *buffer,unsigned arg)
{
  message m;int server;
  if(!cp32_runtime_is_app(current_proc))return -9;
  if(op==CP32_APP_READ && cp32_fproc_handle(current_proc->p_files,fd)==CP32_TTY_INPUT) {
    if(arg>64)return -22;
    return application_read_fd(fd,buffer,arg);
  }
  server=op==CP32_APP_EXEC || (op>=CP32_APP_FORK && op!=CP32_APP_ACCESS &&
         op!=CP32_APP_CHOWN && op!=CP32_APP_CHROOT && op!=CP32_APP_IOCTL && op!=CP32_APP_REBOOT) ? MM_PROC_NR:FS_PROC_NR;
  memset(&m,0,sizeof(m));m.m_type=APP_FILE;m.m1_i1=op;m.m1_i2=fd;m.m1_i3=arg;m.m1_p1=buffer;
  return _sendrec(server,&m)==OK && m.m_source==server ? m.m_type:-5;
}
CP32_IRAM_EXT static int application_span(const void *buffer,unsigned n)
{
  uintptr_t p=(uintptr_t)buffer;
  return p>=CP32_APP_DATA && p<=CP32_APP_TOP && n<=CP32_APP_TOP-p;
}
/* Only immediate requests reach the driver. FS maps its own aligned record
 * and copies query results into the pinned caller only after a valid reply. */
_Static_assert(CP32_TCGETS==TCGETS && CP32_TCSETS==TCSETS && CP32_TIOCGWINSZ==TIOCGWINSZ,
               "application terminal requests must match the CP32 driver");
_Static_assert(sizeof(struct cp32_termios)==sizeof(struct termios) &&
               sizeof(struct cp32_winsize)==sizeof(struct winsize),"terminal record layout");
CP32_IRAM_EXT static int application_ioctl(int fd,unsigned request,void *buffer)
{
  union {struct termios attributes;struct winsize window;} record;
  message m;
  unsigned size;
  int r=cp32_fproc_tty(cp32_shell_app_files_current(),fd);
  if(r)return r;
  switch(request) {
    case CP32_TCGETS:
    case CP32_TCSETS: size=sizeof(record.attributes);break;
    case CP32_TIOCGWINSZ: size=sizeof(record.window);break;
    default: return ENOTTY;
  }
  if(!application_span(buffer,size))return EFAULT;
  if(request==CP32_TCSETS)memcpy(&record,buffer,size);
  memset(&m,0,sizeof(m));
  m.m_type=DEV_IOCTL;m.TTY_LINE=0;m.PROC_NR=FS_PROC_NR;
  m.TTY_REQUEST=request;m.ADDRESS=(char *)&record;
  if(_sendrec(TTY_PROC_NR,&m)!=OK || m.m_source!=TTY_PROC_NR || m.m_type!=TASK_REPLY ||
     m.REP_PROC_NR!=FS_PROC_NR || m.REP_STATUS==SUSPEND || m.REP_STATUS>0)return EIO;
  if(m.REP_STATUS==OK && request!=CP32_TCSETS)memcpy(buffer,&record,size);
  return m.REP_STATUS;
}
/* Borrowed live-window span is pinned by the caller before validation. */
CP32_IRAM_EXT static int application_file_request(message *m)
{
  if(m->m1_i1==CP32_APP_REBOOT)return cp32_shell_reboot(m->m1_i2,m->m1_p1,(unsigned)m->m1_i3);
  if(m->m1_i1==CP32_APP_IOCTL)return application_ioctl(m->m1_i2,(unsigned)m->m1_i3,m->m1_p1);
  if(m->m1_i1==CP32_APP_CHROOT && m->m1_i2)return -22;
  if(m->m1_i1==CP32_APP_CHOWN && (unsigned)m->m1_i2>65535)return -22;
  if(m->m1_i1==CP32_APP_ACCESS && (unsigned)m->m1_i2>7)return -22;
  int r=cp32_fproc_validate(m->m1_i1,m->m1_p1,(unsigned)m->m1_i3,CP32_APP_DATA,CP32_APP_TOP);
  return r ? r:cp32_shell_app_file(m->m1_i1,m->m1_i2,m->m1_p1,(unsigned)m->m1_i3);
}
/* Legacy write callbacks address stdout and accept up to 256 bytes. For a
 * redirected inode, preserve progress across the 64-byte FS transfer window. */
CP32_IRAM_EXT static int application_output(int fd,char *buffer,unsigned count,unsigned limit,cp32_app_output output)
{
  unsigned done=0;
  int handle=cp32_fproc_handle(cp32_shell_app_files_current(),fd);
  if(!handle || handle==CP32_TTY_INPUT)return -9;
  if(count>limit)return -22;
  if(count && !application_span(buffer,count))return -14;
  if(handle<0){if(count)output(buffer,count);return (int)count;}
  do {
    unsigned chunk=count-done;
    if(chunk>64)chunk=64;
    int r=cp32_shell_app_file(CP32_APP_WRITE,fd,done ? buffer+done:buffer,chunk);
    if(r<0 || (unsigned)r>chunk)return done ? (int)done:r<0 ? r:-5;
    done+=(unsigned)r;
    if((unsigned)r<chunk)break;
  }while(done<count);
  return (int)done;
}
CP32_IRAM_EXT static void application_exit(int status)
{
  message m;memset(&m,0,sizeof(m));m.m_type=APP_EXIT;m.m1_i1=status;
  m.m1_i2=current_proc->p_exitstatus;
  _sendrec(MM_PROC_NR,&m);panic("app exit",NO_NUM);for(;;){}
}
CP32_IRAM_EXT struct proc *cp32_application_fault(unsigned cause,unsigned pc,unsigned ps)
{
  struct proc *owner=current_proc;unsigned signal;
  if(!cp32_runtime_is_app(owner) || pc<CP32_APP_TEXT || pc>=CP32_APP_TEXT_END ||
     k_reenter || (ps&15U) || !(ps&16U) || owner!=proc_ptr || owner->p_flags || owner->p_exitstatus)return NIL_PROC;
  switch(cause){case 0:signal=CP32_SIGILL;break;case 6:signal=CP32_SIGFPE;break;
    case 9:signal=CP32_SIGBUS;break;case 28:case 29:signal=CP32_SIGSEGV;break;default:return NIL_PROC;}
  if(cp32_exec_frame(owner,(reg_t)application_exit,CP32_APP_TOP-16,0)!=OK)return NIL_PROC;
  owner->p_fault_pc=pc;owner->p_fault_cause=cause;owner->p_exitstatus=signal;
  cp32_irq_return_proc=owner;return owner;
}
static const struct cp32_app_services services={37,application_write,application_exit,application_getpid,application_getppid,application_sbrk,application_read,application_file};
/* Resolve vectors only within MM's private request copy. An entry must
 * terminate before the packed buffer ends, including the last entry. */
CP32_IRAM_EXT static int exec_vector(const char *bytes,unsigned capacity,unsigned count,const char **vector)
{
  unsigned i,offset=0;
  for(i=0;i<count;i++) {
    vector[i]=bytes+offset;
    while(offset<capacity && bytes[offset])offset++;
    if(offset==capacity)return -7;
    offset++;
  }
  return 0;
}
/* FS stages a complete executable into MM's allocation. It does not allocate
 * through MM (which is awaiting this reply), change a frame, or publish a task. */
CP32_IRAM_EXT static int application_stage(struct cp32_runtime_exec *q)
{
  struct cp32_image image;
  const char *argv[9],*env[CP32_APP_EXEC_ENVC_MAX]={"HOME=/","PATH=/boot","USER=root"};
  struct cp32_app_exec_request *copy=&q->request.program;
  uint32_t sp;unsigned i,envc=3;int fd,r;const char *name,*scan;
  unsigned char *stage=(unsigned char *)(uintptr_t)(q->backing<<CLICK_SHIFT);
  if(copy->path[255])return -36;
  if(!copy->argc || copy->argc>9)return -7;
  if(exec_vector(copy->args,sizeof(copy->args),copy->argc,argv))return -7;
  if(q->caller_env) {
    envc=q->request.envc;
    if(envc>CP32_APP_EXEC_ENVC_MAX || exec_vector(q->request.env,sizeof(q->request.env),envc,env))return -7;
  }
  fd=cp32_shell_exec_open(copy->path,&q->file);if(fd<0)return fd;
  r=cp32_image_load(cp32_shell_app_read,&fd,q->file.size,stage,stage+16384,&image);
  cp32_shell_exec_close(fd);
  if(r)return r==-1 ? -8:-5;
  memset(stage+28672,0,4096);
  if(cp32_exec_stack(stage+32768-512,512,CP32_APP_TOP-512,copy->argc,argv,envc,env,&sp))return -7;
  q->sp=sp;q->entry=image.entry;q->heap=(CP32_APP_DATA+image.data.memsz+15U)&~15U;
  name=copy->path;for(scan=name;*scan;scan++)if(*scan=='/')name=scan+1;
  for(i=0;name[i] && i<sizeof(q->name)-1;i++)q->name[i]=name[i];q->name[i]=0;
  cp32_shell_app_files_exec();return 0;
}
CP32_IRAM_EXT int cp32_application_run(cp32_image_reader read,void *context,
    const struct cp32_exec_file *file,unsigned argc,const char *const argv[],cp32_app_output output,int *status)
{
  static const char *const environment[]={"HOME=/","PATH=/boot","USER=root"};
  struct cp32_image image;struct cp32_runtime_launch launch;message m;
  uint32_t sp;unsigned i;int r,source;struct proc *caller;const char *name,*scan;
  if(!file || !argc || !argv || !output || !status || current_proc!=proc_addr(FS_PROC_NR) || app_busy)return -1;
  app_busy=1;
  r=cp32_image_load(read,context,file->size,(unsigned char *)CP32_APP_IMAGE_BASE,(unsigned char *)CP32_APP_DATA,&image);
  if(r)goto failed;
  memset((void *)CP32_APP_STACK,0,CP32_APP_TOP-CP32_APP_STACK);
  memset(&launch,0,sizeof(launch));
  r=cp32_exec_stack((unsigned char *)(CP32_APP_TOP-512),512,CP32_APP_TOP-512,argc,argv,3,environment,&sp);
  if(r)goto failed;
  launch.file=*file;launch.sp=sp;launch.entry=image.entry;launch.heap=(CP32_APP_DATA+image.data.memsz+15U)&~15U;launch.services=(unsigned)&services;
  name=argv[0];for(scan=name;*scan;scan++)if(*scan=='/')name=scan+1;
  for(i=0;name[i] && i<sizeof(launch.name)-1;i++)launch.name[i]=name[i];
  memset(&m,0,sizeof(m));m.m_type=CP32_MM_LAUNCH;m.m1_p1=(char *)&launch;
  cp32_trace_launch(LAUNCH_LOAD,launch.entry);
  r=_sendrec(MM_PROC_NR,&m);
  cp32_trace_launch(LAUNCH_FS_RESUME,r==OK ? m.m_type:r);
  if(r!=OK || m.m_source!=MM_PROC_NR){r=-5;goto failed;}
  if(m.m_type<0){r=m.m_type;goto failed;}
  for(;;){
    if(receive(ANY,&m)!=OK)panic("FS receive",NO_NUM);source=m.m_source;
    if(source==MM_PROC_NR && m.m_type==CP32_MM_JOB_DONE){
      cp32_trace_launch(LAUNCH_DONE,m.m1_i1);
      *status=m.m1_i1;app_busy=0;return 0;
    }
    if(source==MM_PROC_NR && m.m_type==CP32_MM_FS_CLONE){
      r=cp32_shell_clone_process(proc_addr(m.m1_i1),proc_addr(m.m1_i2));
    }else if(source==MM_PROC_NR && m.m_type==CP32_MM_FS_EXIT){
      cp32_shell_drop_process(proc_addr(m.m1_i1));r=0;
      cp32_trace_launch(LAUNCH_FS_DROP,m.m1_i1);
    }else{
      caller=source==MM_PROC_NR ? (m.m_type==CP32_MM_FS_EXEC ?
        ((struct cp32_runtime_exec *)m.m1_p1)->caller:proc_addr(m.m1_i1)):proc_addr(source);
      r=cp32_runtime_is_app(caller) ? application_pin(caller):-3;
      if(!r){
        if(source==MM_PROC_NR && m.m_type==CP32_MM_FS_EXEC)r=application_stage((struct cp32_runtime_exec *)m.m1_p1);
        else if(source==MM_PROC_NR && m.m_type==CP32_MM_FS_READ)
          r=m.m1_i2<0 || m.m1_i2>64 || (m.m1_i2 && !application_span(m.m1_p1,m.m1_i2)) ? -14:cp32_shell_app_poll(m.m1_i3,m.m1_p1,m.m1_i2);
        else if(source!=MM_PROC_NR && m.m_type==APP_FILE && m.m1_i1==CP32_APP_WRITE)
          r=application_output(m.m1_i2,m.m1_p1,(unsigned)m.m1_i3,64,output);
        else if(source!=MM_PROC_NR && m.m_type==APP_FILE)r=application_file_request(&m);
        else if(source!=MM_PROC_NR && m.m_type==APP_WRITE)
          r=application_output(1,m.m1_p1,(unsigned)m.m1_i1,256,output);
        else r=-22;
        application_unpin();
      }
    }
    m.m_type=r;if(send(source,&m)!=OK)panic("FS reply",NO_NUM);
  }
failed:
  app_busy=0;return r;
}
