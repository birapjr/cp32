"""Run hello's private-file set-ID test with the real FS, using fork to isolate its app state."""
from pathlib import Path
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[2]
sys.dont_write_bytecode=True
sys.path[:0]=[str(root/'tools'),str(root/'tests')]
from make_minix_demo import build_image
from test_idle_handoff import extract_function

program=r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "fproc.h"
#include "io.h"
#include "hello.c"
static unsigned char media[65536],snapshot[65536];
static struct cp32_fproc client={.pid=2,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1};
static unsigned capacity=sizeof(media);
static int readonly,in_child,printed,fail_fork;
static int rd(unsigned o,char *b,int n){
 assert(o<=capacity && (unsigned)n<=capacity-o);memcpy(b,media+o,n);return n;
}
static int wr(unsigned o,const char *b,int n){
 assert(!readonly && o<=capacity && (unsigned)n<=capacity-o);memcpy(media+o,b,n);return n;
}
'''
program+=extract_function(root/'src/mm/process.c','exec_set_ids')
program+=r'''
static void check_copy(int copied){
 int original=cp32_fd_open(rd,capacity,"/boot/exec");assert(original>=0);
 char a[64],b[64];int n;
 do{
  n=cp32_fd_read(original,a,sizeof(a));assert(n>=0 && cp32_fd_read(copied,b,sizeof(b))==n);
  assert(!memcmp(a,b,n));
 }while(n);
 assert(!cp32_fd_close(original));
}
static int host_file(unsigned op,int value,void *buffer,unsigned arg){
 if(op==CP32_APP_FORK){
  if(fail_fork)return -11;
  int child=fork();assert(child>=0);in_child=!child;return child;
 }
 if(op==CP32_APP_WAITPID)return waitpid(value,buffer,0);
 if(op==CP32_APP_GETUID)return value ? client.euid:client.uid;
 if(op==CP32_APP_GETGID)return value ? client.egid:client.gid;
 if(op==CP32_APP_SETGID){assert(!client.euid && value==41);client.gid=client.egid=value;return 0;}
 if(op==CP32_APP_SETUID){assert(!client.euid && value==42);client.uid=client.euid=value;return 0;}
 if(op==CP32_APP_EXEC){
  const struct cp32_app_exec_request *q=buffer;struct cp32_exec_file file;
  assert(in_child && q->argc==3 && !strcmp(q->path,"/.cp32setexec") && !strcmp(q->args,"exec"));
  const char *target=q->args+strlen(q->args)+1;
  assert(!strcmp(target,"/boot/hello") && !strcmp(target+strlen(target)+1,"--setexec-child"));
  int fd=cp32_fproc_exec_open(&client,rd,capacity,q->path,&file);
  assert(fd>=0 && file.uid==123 && file.gid==456 && file.mode==0106111);
  check_copy(fd);assert(!cp32_fd_close(fd));exec_set_ids(&client,&file);
  fd=cp32_fproc_exec_open(&client,rd,capacity,target,&file);
  assert(fd>=0 && !(file.mode&06000U) && !cp32_fd_close(fd));exec_set_ids(&client,&file);
  _exit(setexec_child());
 }
 return cp32_fproc_file(&client,rd,readonly ? 0:wr,capacity,op,value,buffer,arg);
}
static int output(const char *text,unsigned n){
 const char *expected=readonly ? "Set-ID exec read-only\n":"Set-ID exec OK\n";
 assert(!in_child && strlen(expected)==n && !memcmp(text,expected,n));printed++;return (int)n;
}
static void terminate(int status){_exit(status);}
static int input(char *p,unsigned n){(void)p;(void)n;return -1;}
int main(int argc,char **argv){
 assert(argc==3);FILE *f=fopen(argv[1],"rb");assert(f && fread(media,1,capacity,f)==capacity);fclose(f);
 int collision=!strcmp(argv[2],"collision");
 readonly=!strcmp(argv[2],"ram");fail_fork=!strcmp(argv[2],"fail");
 if(collision)assert(cp32_minix_create(rd,wr,capacity,"/.cp32setexec","mine",4)==4);
 memcpy(snapshot,media,capacity);
 struct cp32_app_services s={.version=37,.read=input,.write=output,.file=host_file,.exit=terminate};
 char *args[]={"hello","--setexec",0};int r=app_main(2,args,0,&s);
 if(in_child)_exit(r);
 assert(r==(collision ? 1:fail_fork ? 7:0));
 assert(printed==(!collision && !fail_fork) && !client.euid && !client.egid);
 if(collision || readonly)assert(!memcmp(snapshot,media,capacity));
 if(!collision){struct cp32_app_stat st;assert(cp32_stat("/.cp32setexec",&st)==-1 && cp32_errno==CP32_ENOENT);}
 for(int i=3;i<CP32_FPROC_FDS;++i)assert(!client.fds[i]);
 return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    work=Path(tmp)
    (work/'test.c').write_text(program)
    payload=root/'src/build/exec.elf'
    (work/'disk').write_bytes(build_image(True,hello=b'ordinary image',
        execute=payload.read_bytes() if payload.exists() else bytes(range(256))*6))
    subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-fsanitize=undefined',
        '-I'+str(root/'src/fs'),'-I'+str(root/'src/apps/hello'),'-I'+str(root/'src/apps/lib'),
        str(work/'test.c'),str(root/'src/apps/lib/io.c'),*[str(p) for p in (root/'src/fs').glob('*.c')],
        '-o',str(work/'test')],check=True)
    for mode in ('sd','ram','collision','fail'):
        subprocess.run([str(work/'test'),str(work/'disk'),mode],check=True)
