"""Run hello --stdfd through the real descriptor tables and image-commit close."""
from pathlib import Path
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'tools'))
from make_minix_demo import build_image

program=r'''
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "fproc.h"
#include "io.h"
#include "hello.c"

static unsigned char media[65536],original[65536];
static struct cp32_fproc parent={.pid=101,.root_inode=1,.cwd_inode=1,.fds=CP32_STANDARD_FDS};
static struct cp32_fproc child,*active=&parent;
static jmp_buf exec_return;
static int line_test,alias_input;
static const char alias_line[]="alias\n";
static int collision,readonly,fail_fork,fail_exec,status,waits,execs,prints;

static int rd(unsigned o,char *b,int n){
 assert(o<=sizeof(media) && (unsigned)n<=sizeof(media)-o);
 memcpy(b,media+o,n);return n;
}
static int wr(unsigned o,const char *b,int n){
 assert(!readonly && o<=sizeof(media) && (unsigned)n<=sizeof(media)-o);
 memcpy(media+o,b,n);return n;
}
static int output(const char *p,unsigned n){
 assert(active==&parent);
 if(line_test) {
  const char *expected=prints ? "Alias read OK\n":"fd 6 ready\n";
  assert(n==strlen(expected) && !memcmp(p,expected,n));
 }else assert(n==10 && !memcmp(p,"Std fd OK\n",n));
 prints++;return n;
}
static void terminate(int status){(void)status;assert(!"unexpected application exit");}
static int input(char *p,unsigned n){(void)p;(void)n;assert(!"unexpected terminal read");return -9;}
static int host_file(unsigned op,int value,void *buffer,unsigned arg){
 if(op==CP32_APP_FD_CAPS){assert(!value && !buffer && !arg);return CP32_CAP_STDFD;}
 if(op==CP32_APP_FORK){
  assert(active==&parent && !child.pid);
  if(fail_fork)return -11;
  assert(!cp32_fproc_clone(&child,&parent,102));active=&child;
  if(!setjmp(exec_return))status=stdfd_child(3,!readonly);
  cp32_fproc_exit(&child);active=&parent;return 102;
 }
 if(op==CP32_APP_EXEC){
  struct cp32_exec_file image;const struct cp32_app_exec_request *q=buffer;
  assert(active==&child && q->argc==2 && !strcmp(q->path,"/boot/hello") &&
         !strcmp(q->args,"hello") && !strcmp(q->args+6,"--stdfd-child"));
  if(fail_exec)return -8;
  int fd=cp32_fproc_exec_open(active,rd,sizeof(media),q->path,&image);
  assert(fd>=0 && !cp32_fd_close(fd));
  cp32_fproc_exec(active);execs++;
  status=stdfd_after_exec();longjmp(exec_return,1);
 }
 if(op==CP32_APP_WAITPID){
  assert(active==&parent && value==102 && !arg);
  if(!waits++)return -4;
  *(int *)buffer=status<<8;return value;
 }
 if(op==CP32_APP_IOCTL){
  int r=cp32_fproc_tty(active,value);
  assert(arg==CP32_TIOCGWINSZ);
  if(!r)*(struct cp32_winsize *)buffer=(struct cp32_winsize){12,16,240,135};
  return r;
 }
 if(op==CP32_APP_READ && !cp32_fproc_tty(active,value)){
  assert(line_test && value==6 && !active->fds[0] && arg==1 && alias_input<6);
  *(char *)buffer=alias_line[alias_input++];return 1;
 }
 if(op==CP32_APP_WRITE && !cp32_fproc_tty(active,value)){
  int h=cp32_fproc_handle(active,value);
  assert(h==CP32_TTY_OUTPUT || h==CP32_TTY_ERROR);return output(buffer,arg);
 }
 return cp32_fproc_file(active,rd,readonly?0:wr,sizeof(media),op,value,buffer,arg);
}
int main(int argc,char **argv){
 assert(argc==3);
 FILE *f=fopen(argv[1],"rb");assert(f && fread(media,1,sizeof(media),f)==sizeof(media));fclose(f);
 readonly=!strcmp(argv[2],"ram");collision=!strcmp(argv[2],"collision");
 fail_exec=!strcmp(argv[2],"exec-fail");fail_fork=!strcmp(argv[2],"fork-fail");
 if(collision)assert(cp32_minix_create(rd,wr,sizeof(media),"/.cp32stdfd","mine",4)==4);
 memcpy(original,media,sizeof(media));
 struct cp32_app_services s={.version=37,.read=input,.write=output,.exit=terminate,.file=host_file};
 if(!strcmp(argv[2],"tty-alias") || !strcmp(argv[2],"file-alias")){
  line_test=1;
  if(!strcmp(argv[2],"file-alias")){
   int f=cp32_fd_open(rd,sizeof(media),"/readme");assert(f>=0);parent.fds[0]=f+1;
  }
  char *args[]={"hello","--dup-line",0};
  assert(!app_main(2,args,0,&s) && prints==2 && !parent.fds[0] && !parent.fds[6]);
  assert(alias_input==(!strcmp(argv[2],"tty-alias")?6:0));cp32_fproc_exit(&parent);return 0;
 }
 char *args[]={"hello","--stdfd",0};int r=app_main(2,args,0,&s);
 int expected=collision?2:fail_fork?5:fail_exec?19:0;
 if(r!=expected)fprintf(stderr,"%s: stdfd status %d, expected %d, errno %d\n",argv[2],r,expected,cp32_errno);
 assert(r==expected);
 assert(prints==(!r) && execs==(!r) && (waits==2)==(!collision && !fail_fork));
 if(readonly || collision)assert(!memcmp(media,original,sizeof(media)));
 struct cp32_app_stat st;
 if(!collision)assert(cp32_stat("/.cp32stdfd",&st)==-1 && cp32_errno==CP32_ENOENT);
 assert(parent.fds[0]==CP32_TTY_INPUT && parent.fds[1]==CP32_TTY_OUTPUT && parent.fds[2]==CP32_TTY_ERROR);
 for(int i=3;i<CP32_FPROC_FDS;i++)assert(!parent.fds[i]);
 for(int i=0;i<CP32_FPROC_FDS;i++)assert(!child.fds[i]);
 cp32_fproc_exit(&parent);
 int handles[CP32_OPEN_MAX];
 for(int i=0;i<CP32_OPEN_MAX;i++){handles[i]=cp32_fd_open(rd,sizeof(media),"/readme");assert(handles[i]>=0);}
 for(int i=0;i<CP32_OPEN_MAX;i++)assert(!cp32_fd_close(handles[i]));
 return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    source=p/'standard.c'
    source.write_text(program)
    (p/'disk').write_bytes(build_image(True,hello=b'hello'))
    subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-fsanitize=undefined',
                    '-I'+str(root/'src/fs'),'-I'+str(root/'src/apps/hello'),'-I'+str(root/'src/apps/lib'),
                    str(source),str(root/'src/apps/lib/io.c'),*[str(s) for s in (root/'src/fs').glob('*.c')],
                    '-o',str(p/'standard')],check=True)
    for mode in ('sd','ram','collision','fork-fail','exec-fail','tty-alias','file-alias'):
        subprocess.run([str(p/'standard'),str(p/'disk'),mode],check=True)
print('Standard descriptors across fork, redirected reads/writes, exec, and cleanup passed')
