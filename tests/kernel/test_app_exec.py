"""Exercise production replacement with real FS/ELF/stack code; model IPC/hardware."""
from pathlib import Path
import subprocess, sys, tempfile, struct
sys.dont_write_bytecode=True
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'tests'))
from test_idle_handoff import extract_function
sys.path.insert(0,str(root/'tools'))
from make_minix_demo import build_image
shell=root/'src/kernel/cp32-shell.c'
code='\n'.join(extract_function(shell,n).replace('_sendrec(', 'clock_sendrec(') if n=='cp32_shell_clock' else extract_function(shell,n) for n in ('cp32_shell_clock','cp32_shell_app_files_reset','cp32_shell_app_files_exec','cp32_shell_exec_open','cp32_shell_exec_close','cp32_shell_app_file','cp32_shell_app_read'))
replace=extract_function(root/'tests/mm/application_legacy.c','application_replace')
# Only physical-address accesses and instruction synchronization are modeled.
replace=replace.replace('memcpy(&copy,request->m1_p1,sizeof(copy));','memcpy(&copy,live_data+(p-CP32_APP_DATA),sizeof(copy));')
replace=replace.replace('stage=(unsigned char *)(uintptr_t)(base<<CLICK_SHIFT);','stage=staging;')
replace=replace.replace('(void *)APP_TEXT_DATA','live_text').replace('(void *)CP32_APP_DATA','live_data')
replace=replace.replace('__asm__ volatile("memw\\n\\tisync" ::: "memory");','syncs++;')
pre=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fs.h"
#include "io.h"
#include "image.h"
#define OK 0
#define EINVAL -22
#define NO_NUM 0
#define ANY -1
#define NIL_PROC ((struct proc *)0)
#define RECEIVING 8
#define FS_PROC_NR 1
#define MM_PROC_NR 0
#define CP32_MM_ALLOCATE 3001
#define CP32_MM_RELEASE 3002
#define CLICK_SHIFT 12
typedef uintptr_t reg_t;
typedef struct {unsigned NEW_TIME;int m_type,m_source,m1_i1,m1_i3;char *m1_p1;} message;
struct proc {
 unsigned short p_app_group,p_app_sigmask,p_app_pending,p_app_ignore;
 unsigned short p_parent_pid,p_exitstatus;union {struct {uint32_t p_heap_floor,p_heap_break;};struct {uint32_t p_fault_pc,p_fault_cause;};};
 struct {reg_t a[16],pc,psw,sp,sar,lbeg,lend,lcount;} p_reg;
 int p_pid,p_flags,p_getfrom,p_sendto;
 struct proc *p_callerq,*p_sendlink;
 int p_blocked_frame_valid,p_blocked_frame_result;
 reg_t p_blocked_frame_pc,p_blocked_frame_psw,p_blocked_frame_sp;
 message *p_messbuf;
 char p_name[16];
};
static unsigned char disk[65536],live_text[16384],live_data[16384],staging[32768];
static unsigned char old_text[16384],old_data[16384];
#include "fproc.h"
static struct cp32_fs_shell_paths cp32_shell_paths={.cwd="/"};
static struct cp32_fproc cp32_shell_state={.pid=1,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1};
static struct cp32_fproc cp32_app_state={.pid=123,.fds=CP32_STANDARD_FDS,.root_inode=1,.mask=0022,.cwd_inode=1};


#define CP32_DEV_SYNC 11
#ifndef OK
#define OK 0
#endif
#define CLOCK -3
#define GET_TIME 3
#define SET_TIME 4
static unsigned clock_seconds;
static int clock_failure;
static int clock_sendrec(int endpoint,message *m) {
 assert(endpoint==CLOCK);
 if(clock_failure)return -5;
 if(m->m_type==SET_TIME)clock_seconds=m->NEW_TIME;
 else {assert(m->m_type==GET_TIME);m->NEW_TIME=clock_seconds;}
 m->m_source=CLOCK;m->m_type=OK;return OK;
}

static int sync_result,sync_calls;
static int cp32_shell_disk_io(int op,unsigned offset,char *buffer,int count) {
 assert(op==CP32_DEV_SYNC && !offset && !buffer && !count);sync_calls++;return sync_result;
}
static int cp32_root_writable(void){return 1;}
static unsigned cp32_root_capacity(void) {return sizeof(disk);}
static int read_count,fail_read;
static int cp32_shell_disk_write(unsigned off,const char *p,int n) {
 if(off>sizeof(disk) || (unsigned)n>sizeof(disk)-off)return -1;
 memcpy(disk+off,p,n);return n;
}
static int cp32_shell_disk_read(unsigned off,char *out,int count) {
 if(++read_count==fail_read)return -1;
 if(off>sizeof(disk) || (unsigned)count>sizeof(disk)-off)return -1;
 memcpy(out,disk+off,count);return count;
}
static int disk_write(unsigned off,const char *data,int n) {
 assert(n>0 && off+(unsigned)n<=sizeof(disk));memcpy(disk+off,data,n);return n;
}
static struct proc child;
#define floor_value child.p_heap_floor
#define break_value child.p_heap_break
static int services,syncs,publishes,allocated,alloc_fail,allocs,releases;
static void panic(const char *s,int n) {(void)n;fprintf(stderr,"panic %s\n",s);assert(0);}
static int lock_save(void) {return 7;}
static void restore_lock(int n) {assert(n==7);}
static void lock_ready(struct proc *p) {
 assert(p==&child && !p->p_flags && p->p_pid==123);
 assert(!p->p_blocked_frame_valid && !p->p_messbuf && p->p_getfrom==ANY);
 assert(p->p_reg.pc==CP32_APP_TEXT && !(p->p_reg.sp&15));
 assert(p->p_reg.a[1]==p->p_reg.sp && p->p_reg.a[15]==p->p_reg.sp);
 assert(p->p_reg.a[2]==(reg_t)&services && p->p_reg.psw==0x100);
 assert(!strcmp(p->p_name,"hello"));publishes++;
}
static int _sendrec(int nr,message *m) {
 assert(nr==MM_PROC_NR);m->m_source=nr;
 if(m->m_type==CP32_MM_ALLOCATE) {
  assert(!allocated && m->m1_i1==8);allocs++;
  m->m_type=alloc_fail ? -12:0;m->m1_i1=alloc_fail ? 0:0x1000;allocated=!alloc_fail;
 } else {assert(m->m_type==CP32_MM_RELEASE && allocated && m->m1_i1==0x1000);allocated=0;releases++;m->m_type=0;}
 return 0;
}
'''
test=r'''
static void setup(void) {
 memset(&child,0,sizeof(child));child.p_pid=123;child.p_parent_pid=77;child.p_app_group=123;child.p_app_sigmask=4;child.p_app_pending=4;child.p_app_ignore=8;child.p_flags=RECEIVING;child.p_getfrom=FS_PROC_NR;
 child.p_blocked_frame_valid=1;child.p_blocked_frame_pc=99;child.p_messbuf=(message *)1234;
 memset(live_text,0xa5,sizeof(live_text));memset(live_data,0x5a,sizeof(live_data));
 floor_value=CP32_APP_DATA+64;break_value=floor_value+128;syncs=publishes=read_count=0;
}
static int attempt(struct cp32_app_exec_request *q,int expected) {
 memcpy(live_data,q,sizeof(*q));memcpy(old_data,live_data,sizeof(old_data));memcpy(old_text,live_text,sizeof(old_text));
 struct proc old=child;uint32_t f=floor_value,b=break_value;
 message m={.m1_i3=sizeof(*q),.m1_p1=(char *)CP32_APP_DATA};
 int r=application_replace(&child,&m,&floor_value,&break_value);
 if(expected!=999)assert(r==expected);
 assert(!allocated);
 if(r) {
  assert(!memcmp(&child,&old,sizeof(child)) && !memcmp(live_text,old_text,sizeof(live_text)) && !memcmp(live_data,old_data,sizeof(live_data)));
  assert(f==floor_value && b==break_value && !syncs && !publishes);
 } else {
  assert(syncs==1 && publishes==1 && floor_value==break_value && child.p_parent_pid==77);
  assert(child.p_app_group==123 && child.p_app_sigmask==4 && child.p_app_pending==4 && child.p_app_ignore==8);
  assert(live_text[0]==0x11 && live_data[0]==0x22);
  for(unsigned i=4;i<12288;i++)assert(!live_data[i]);
  uint32_t *sp=(uint32_t *)(live_data+(child.p_reg.sp-CP32_APP_DATA));
  assert(sp[0]==2 && !strcmp((char *)live_data+(sp[1]-CP32_APP_DATA),"alias"));
  assert(!strcmp((char *)live_data+(sp[2]-CP32_APP_DATA),"argument"));
  assert(!sp[3] && !sp[7]);
 }
 return r;
}
static int bridge(unsigned op,int fd,void *buffer,unsigned n) {
 if(op!=CP32_APP_EXEC)return cp32_shell_app_file(op,fd,buffer,n);
 assert(n==sizeof(struct cp32_app_exec_request));
 return attempt(buffer,-2);
}
static int put(const char *p,unsigned n) {(void)p;return n;}
static int get(char *p,unsigned n) {(void)p;(void)n;return 0;}
int main(int argc,char **argv) {
 assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);assert(fread(disk,1,sizeof(disk),f)==sizeof(disk));fclose(f);
 struct cp32_app_exec_request q={"/boot/hello","alias\0argument",2};
 setup();
 /* Full application handle table must still permit the loader's private fd. */
 for(int i=0;i<4;i++)assert(cp32_shell_app_file(CP32_APP_OPEN,0,"/readme",8)==i+3);
 char buf[8];assert(cp32_shell_app_file(CP32_APP_READ,3,buf,5)==5);
 strcpy(q.path,"/missing");attempt(&q,-2);
 strcpy(q.path,"/readme/no");attempt(&q,-20);
 strcpy(q.path,"/readme");attempt(&q,-13);
 strcpy(q.path,"/boot");attempt(&q,-13);
 strcpy(q.path,"/boot/echo");attempt(&q,-8); /* executable, invalid ELF */
 strcpy(q.path,"/boot/hello");
 assert(!cp32_minix_chmod(cp32_shell_disk_read,disk_write,sizeof(disk),q.path,0644));
 int before_allocs=allocs;attempt(&q,-13);assert(allocs==before_allocs);
 assert(!cp32_minix_chmod(cp32_shell_disk_read,disk_write,sizeof(disk),q.path,0555));
 alloc_fail=1;attempt(&q,-12);alloc_fail=0;
 q.argc=10;attempt(&q,-7);q.argc=2;
 memset(q.args,'x',sizeof(q.args));attempt(&q,-7);memset(q.args,0,sizeof(q.args));memcpy(q.args,"alias\0argument",15);
 q.path[255]='x';attempt(&q,-36);q.path[255]=0;
 message m={.m1_i3=sizeof(q),.m1_p1=(char *)(CP32_APP_TOP-1)};
 assert(application_replace(&child,&m,&floor_value,&break_value)==-14);
 m.m1_i3--;assert(application_replace(&child,&m,&floor_value,&break_value)==-22);
 /* Inject every disk read failure including reads after partial payload load. */
 setup();attempt(&q,0);int reads=read_count,failed=0;
 for(int i=1;i<=reads;i++) {
  setup();fail_read=i;
  assert(!cp32_shell_app_file(CP32_APP_SETFD,6,0,CP32_FD_CLOEXEC));
  int r=attempt(&q,999);fail_read=0;
  if(r) {failed++;assert(cp32_shell_app_file(CP32_APP_GETFD,6,0,0)==1);}
  else {
    assert(cp32_shell_app_file(CP32_APP_GETFD,6,0,0)==-9);
    assert(cp32_shell_app_file(CP32_APP_OPEN,0,"/readme",8)==6);
  }
  assert(cp32_shell_app_file(CP32_APP_SEEK_CUR,3,0,0)==5);
 }
 assert(failed>5);assert(!cp32_shell_app_file(CP32_APP_SETFD,6,0,0));
 for(int i=0;i<40;i++) {setup();attempt(&q,0);assert(cp32_shell_app_file(CP32_APP_SEEK_CUR,3,0,0)==5);}
 assert(allocs==releases+1);
 setup();struct cp32_app_services api={8,put,0,0,0,0,get,bridge};assert(!cp32_io_init(&api));
 const char *args[]={"alias","argument",0};
 assert(cp32_execv("/missing",args)==-1 && cp32_errno==CP32_ENOENT);
 assert(cp32_execv(0,args)==-1 && cp32_errno==CP32_EFAULT);
 const char *empty[]={0};assert(cp32_execv("/boot/hello",empty)==-1 && cp32_errno==CP32_E2BIG);
 const char *many[]={"a","b","c","d","e","f","g","h","i","j",0};
 assert(cp32_execv("/boot/hello",many)==-1 && cp32_errno==CP32_E2BIG);
 char big[257];memset(big,'a',256);big[256]=0;const char *large[]={big,0};
 assert(cp32_execv("/boot/hello",large)==-1 && cp32_errno==CP32_E2BIG);
 assert(cp32_execv(big,args)==-1 && cp32_errno==CP32_ENAMETOOLONG);
 cp32_shell_app_files_reset();cp32_app_state=(struct cp32_fproc){.pid=123,.root_inode=1,.cwd_inode=1,.mask=0022,.fds=CP32_STANDARD_FDS};
 struct cp32_app_open_request w={"/wexec",CP32_O_RDWR|CP32_O_CREAT|CP32_O_EXCL,0600};
 assert(cp32_shell_app_file(CP32_APP_OPEN_MODE,0,&w,sizeof(w))==3);
 assert(cp32_shell_app_file(CP32_APP_WRITE,3,"before",6)==6);
 assert(cp32_shell_app_file(CP32_APP_DUP,3,0,0)==4);
 assert(cp32_shell_app_file(CP32_APP_DUP,3,0,0)==5);
 assert(!cp32_shell_app_file(CP32_APP_SETFD,5,0,CP32_FD_CLOEXEC));
 assert(!cp32_shell_app_file(CP32_APP_CHDIR,0,"/boot",6));
 assert(cp32_shell_app_file(CP32_APP_UMASK,0,0,0077)==0022);
 strcpy(q.path,"/missing");setup();attempt(&q,-2);
 assert(cp32_shell_app_file(CP32_APP_GETFD,5,0,0)==1);
 strcpy(q.path,"hello");setup();attempt(&q,0);
 assert(cp32_shell_app_file(CP32_APP_GETFD,5,0,0)==-9);
 assert(cp32_app_state.pid==123 && cp32_app_state.mask==0077 && cp32_app_state.cwd_inode==2);
 assert(cp32_shell_app_file(CP32_APP_WRITE,4,"after",5)==5);
 assert(cp32_shell_app_file(CP32_APP_SEEK_CUR,3,0,0)==11);
 assert(cp32_shell_app_file(CP32_APP_SEEK_SET,3,0,0)==0);
 char written[12]={0};assert(cp32_shell_app_file(CP32_APP_READ,4,written,11)==11);
 assert(!strcmp(written,"beforeafter"));
 cp32_shell_app_files_reset();cp32_app_state.pid=123;puts("exec: rollback on disk/MM/image/request failures; PID/frame/argv/BSS and full fd-table preservation pass");
}
'''
# Valid two-segment fixture with multiple payload reads and BSS.
elf=bytearray(384)
elf[:16]=b'\x7fELF\x01\x01\x01'+bytes(9)
struct.pack_into('<HHIIIIIHHHHHH',elf,16,2,94,1,0x403d8000,52,0,0,52,32,2,0,0,0)
struct.pack_into('<8I',elf,52,1,128,0x403d8000,0x403d8000,252,256,5,4)
struct.pack_into('<8I',elf,84,1,380,0x3fcec000,0x3fcec000,4,32,6,4)
elf[128:380]=bytes([0x11])*252
elf[380:]=bytes([0x22])*4
with tempfile.TemporaryDirectory() as folder:
 p=Path(folder);(p/'disk').write_bytes(build_image(True,hello=elf,echo=b'bad ELF'))
 (p/'test.c').write_text(pre+code+extract_function(root/'src/kernel/context.c','cp32_exec_frame')+replace+test)
 subprocess.run(['cc','-DCP32_ROOT_RAM=0','-std=c99','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all','-I'+str(root/'src/fs'),'-I'+str(root/'src/mm'),'-I'+str(root/'src/apps/lib'),str(p/'test.c'),str(root/'src/mm/image.c'),str(root/'src/mm/exec.c'),str(root/'src/apps/lib/io.c'),*[str(f) for f in (root/'src/fs').glob('*.c')],'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test'),str(p/'disk')],check=True)
