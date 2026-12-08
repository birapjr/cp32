"""Production multi-client FS ownership and MM-staged exec, without hardware claims."""
from pathlib import Path
import subprocess,sys,tempfile
root=Path(__file__).resolve().parents[2];sys.path.insert(0,str(root/'tests'))
from test_idle_handoff import extract_function
shell=root/'src/kernel/cp32-shell.c'
functions='\n'.join(extract_function(shell,n) for n in ('clone_shell_files','cp32_shell_clone_launch','cp32_shell_clone_process','cp32_runtime_select_fs','cp32_shell_drop_process'))
functions+='\n'+'\n'.join(extract_function(root/'src/kernel/application.c',name) for name in ('exec_vector','application_stage'))
functions=functions.replace('cp32_exec_stack(', 'checked_stack(')
# Host backing addresses are wider than the Xtensa click field.
functions=functions.replace('(unsigned char *)(uintptr_t)(q->backing<<CLICK_SHIFT)','stage_memory')
pre=r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "abi.h"
#include "type.h"
#include "image.h"
#include "exec.h"
#define CP32_IRAM_EXT
#define NO_NUM 0
struct cp32_fork_state {unsigned tag;};
struct cp32_fproc {unsigned pid,mask;int fd,fds[7];struct cp32_fproc *suspended;struct cp32_fork_state *lifecycle;};
struct proc {int p_pid;struct cp32_fproc *p_files;};
struct cp32_runtime_exec {struct proc *caller;struct cp32_app_execve_request request;unsigned caller_env,backing,entry,sp,heap;char name[16];struct cp32_exec_file file;};
static struct cp32_fproc cp32_shell_state={.pid=2,.fds={-1,-2,-3}},cp32_root_files,*cp32_active_files=&cp32_root_files,*cp32_fproc_suspended;
static int cp32_shell_input_fd=4,clone_failure,clones,closes,closed_exec,open_error,read_error,stack_error,exec_cloexec;
static unsigned char stage_memory[32768];
static void panic(const char *s,int n){(void)s;(void)n;assert(0);}
static int cp32_fs_errno(int r){return r;}
static int cp32_fproc_clone(struct cp32_fproc *dst,const struct cp32_fproc *src,unsigned pid){
 assert(dst!=src);if(clone_failure)return -24;*dst=*src;dst->pid=pid;dst->lifecycle=0;dst->suspended=0;clones++;return 0;
}
static void cp32_fproc_exit(struct cp32_fproc *p){assert(p->pid);p->pid=0;p->fd=-1;closes++;}
static int cp32_shell_exec_open(const char *path,struct cp32_exec_file *file){assert(!strcmp(path,"/boot/hello"));file->size=99;file->mode=0106711;file->uid=88;file->gid=91;return open_error ? open_error:7;}
static void cp32_shell_exec_close(int fd){assert(fd==7);closed_exec++;}
static int cp32_shell_app_read(void *context,uint32_t off,unsigned char *dst,unsigned n){(void)context;(void)off;(void)dst;(void)n;return 0;}
int cp32_image_load(cp32_image_reader reader,void *context,uint32_t size,unsigned char *text,unsigned char *data,struct cp32_image *out){
 assert(reader==cp32_shell_app_read && *(int *)context==7 && size==99 && text==stage_memory && data==stage_memory+16384);
 if(read_error)return read_error;memset(text,0x4d,28672);out->entry=CP32_APP_TEXT+4;out->data.memsz=99;return 0;
}
static int checked_stack(unsigned char *buffer,unsigned cap,uint32_t base,unsigned argc,const char *const argv[],unsigned envc,const char *const envp[],uint32_t *sp){
 assert(buffer==stage_memory+32768-512 && cap==512 && base==CP32_APP_TOP-512);
 for(unsigned i=28672;i<32768;i++)assert(!stage_memory[i]);
 if(stack_error)return -1;return cp32_exec_stack(buffer,cap,base,argc,argv,envc,envp,sp);
}
static void cp32_shell_app_files_exec(void){exec_cloexec++;}
'''
test=r'''
static unsigned char *stack_at(uint32_t address){
 assert(address>=CP32_APP_TOP-512 && address<CP32_APP_TOP);
 return stage_memory+32768-(CP32_APP_TOP-address);
}
static uint32_t word(uint32_t sp,unsigned slot){
 unsigned char *p=stack_at(sp+4*slot);
 return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void check_string(uint32_t sp,unsigned slot,const char *expected){
 assert(!strcmp((char *)stack_at(word(sp,slot)),expected));
}
int main(void){
 struct cp32_fproc files[3]={0};struct cp32_fork_state states[3]={{1},{2},{3}};
 struct proc p[3]={{100,files},{101,files+1},{102,files+2}};
 assert(!cp32_shell_clone_launch(files,100) && files->fds[0]==5 && cp32_shell_state.fds[0]==-1);
 files->lifecycle=states;files[1].lifecycle=states+1;files[2].lifecycle=states+2;
 assert(!cp32_shell_clone_process(p,p+1) && files[1].lifecycle==states+1);
 assert(!cp32_shell_clone_process(p,p+2) && files[2].lifecycle==states+2);
 for(int n=0;n<30;n++){
  struct cp32_fproc *seen[3];int count=0;cp32_runtime_select_fs(p+n%3);
  assert(cp32_active_files==files+n%3 && !cp32_active_files->suspended);
  for(struct cp32_fproc *f=cp32_fproc_suspended;f;f=f->suspended){assert(count<2 && f!=cp32_active_files);seen[count++]=f;}
  assert(count==2 && seen[0]!=seen[1]);
 }
 cp32_shell_drop_process(p);cp32_shell_drop_process(p+2);cp32_shell_drop_process(p+1);
 assert(!cp32_fproc_suspended && cp32_active_files==&cp32_root_files && closes==3);
 clone_failure=1;files->pid=0;assert(cp32_shell_clone_launch(files,103)==-24 && !cp32_fproc_suspended && cp32_shell_state.fds[0]==-1);
 struct cp32_runtime_exec q={0};q.request.program.argc=2;strcpy(q.request.program.path,"/boot/hello");memcpy(q.request.program.args,"hello\0--child\0",14);
 open_error=-2;assert(application_stage(&q)==-2 && !closed_exec && !exec_cloexec);open_error=0;
 read_error=-1;assert(application_stage(&q)==-8 && closed_exec==1 && !exec_cloexec);read_error=-2;
 assert(application_stage(&q)==-5 && closed_exec==2 && !exec_cloexec);read_error=0;stack_error=1;
 assert(application_stage(&q)==-7 && closed_exec==3 && !exec_cloexec);stack_error=0;
 assert(!application_stage(&q) && closed_exec==4 && exec_cloexec==1 && q.sp==CP32_APP_TOP-80 && q.entry==CP32_APP_TEXT+4 && q.heap==CP32_APP_DATA+112 && !strcmp(q.name,"hello"));
 q.request.program.path[255]='x';assert(application_stage(&q)==-36 && exec_cloexec==1);q.request.program.path[255]=0;
 q.request.program.argc=10;assert(application_stage(&q)==-7);q.request.program.argc=2;memset(q.request.program.args,'x',sizeof(q.request.program.args));assert(application_stage(&q)==-7);
 /* The Xtensa startup code reads argc, argv[], NULL, envp[], NULL. */
 memcpy(q.request.program.args,"hello\0--child",14);
 assert(!application_stage(&q) && q.file.uid==88 && q.file.gid==91 && q.file.mode==0106711);uint32_t sp=q.sp;assert(!(sp&15));
 assert(word(sp,0)==2 && !word(sp,3) && !word(sp,7));
 check_string(sp,1,"hello");check_string(sp,2,"--child");check_string(sp,4,"HOME=/");
 check_string(sp,5,"PATH=/boot");check_string(sp,6,"USER=root");
 q.caller_env=1;q.request.envc=3;memcpy(q.request.env,"X=1\0\0X=2",9);
 assert(!application_stage(&q));sp=q.sp;
 check_string(sp,4,"X=1");check_string(sp,5,"");check_string(sp,6,"X=2");assert(!word(sp,7));
 q.request.envc=0;assert(!application_stage(&q) && !word(q.sp,4));
 /* Both independent byte limits fit simultaneously, including the final NULs. */
 memset(q.request.program.args,'a',256);q.request.program.argc=9;
 memset(q.request.program.args,0,8);q.request.program.args[255]=0;
 q.request.envc=8;memset(q.request.env,'e',128);memset(q.request.env,0,7);q.request.env[127]=0;
 assert(!application_stage(&q));sp=q.sp;assert(sp==CP32_APP_TOP-464 && word(sp,0)==9);
 assert(strlen((char *)stack_at(word(sp,9)))==247 && strlen((char *)stack_at(word(sp,18)))==120);
 assert(!word(sp,10) && !word(sp,19));
 int saved_closes=exec_cloexec,loads=closed_exec;
 q.request.envc=9;assert(application_stage(&q)==-7);q.request.envc=8;q.request.env[127]='x';
 assert(application_stage(&q)==-7 && exec_cloexec==saved_closes && closed_exec==loads && q.sp==sp);
 puts("Runtime FS: independent registry, selection, release and transactional MM exec staging PASS");
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(pre+functions+test)
 subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-fsanitize=undefined','-I'+str(root/'src/apps/hello'),'-I'+str(root/'src/mm'),'-I'+str(root/'src/fs'),str(p/'test.c'),str(root/'src/mm/exec.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
