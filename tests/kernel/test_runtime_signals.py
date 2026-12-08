"""Production MM signal delivery and private-context sigreturn contract."""
from pathlib import Path
import tempfile,subprocess,sys
root=Path(__file__).resolve().parents[2]
sys.dont_write_bytecode=True
sys.path.insert(0,str(root/'tests'))
from test_idle_handoff import extract_function
setter=extract_function(root/'src/mm/process.c','process_setid')
source=setter+'\n'+'\n'.join(x for x in (root/'src/mm/signal.c').read_text().splitlines() if not x.startswith('#include'))
pre=r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "abi.h"
#include "launch_trace.h"
#define CP32_IRAM_EXT
#define CP32_APP_TEXT 0x403d8000U
#define CP32_APP_TEXT_END 0x403dc000U
#define CP32_APP_STACK 0x3fcef000U
#define CP32_APP_TOP 0x3fcf0000U
#define CP32_APP_DATA 0x3fcec000U
#define APP_FILE 2007
#define APP_EXIT 2002
#define MM_PROC_NR 0
#define LOW_USER 2
#define NR_PROCS 8
#define P_SLOT_FREE 1
#define P_ZOMBIE 0200
#define RECEIVING 010
#define ANY 132
#define NO_NUM 0
#define OK 0
typedef uintptr_t reg_t;
typedef struct {int m_type,m1_i1,m1_i2,m1_i3;char *m1_p1;} message;
struct stackframe_s {reg_t a[16],pc,psw,sp,sar,lbeg,lend,lcount;};
struct cp32_fproc {unsigned short uid,euid,gid,egid;};
struct proc {
 struct stackframe_s p_reg;
 int p_nr,p_pid,p_flags,p_app_group,p_getfrom,p_sendto;
 unsigned p_app_pending,p_app_sigmask,p_app_ignore,p_exitstatus;
 int p_blocked_frame_valid,p_blocked_frame_result;
 unsigned p_blocked_frame_pc,p_blocked_frame_psw,p_blocked_frame_sp;
 message *p_messbuf;
 struct cp32_fproc *p_files;
 unsigned p_zombie_uid,p_zombie_euid;
};
#define CP32_SIGNAL_FRAMES 16
struct cp32_signal_context {struct stackframe_s registers;unsigned short mask,allow_nested;};
struct cp32_action_policy {unsigned short mask,flags;};
struct cp32_fork_state {struct proc *owner;unsigned handlers[16];struct cp32_action_policy actions[16];struct cp32_signal_context frames[16];unsigned signal_depth,suspended,suspend_mask;};
static struct proc procs[NR_PROCS];static struct cp32_fork_state states[NR_PROCS];
static struct cp32_fproc files[NR_PROCS];
static unsigned wakes[NR_PROCS],ready,locked;
static unsigned caught_signal,restored_pc;
void cp32_trace_launch(enum cp32_launch_step step,unsigned value){
 if(step==LAUNCH_SIGNAL)caught_signal=value;
 else{assert(step==LAUNCH_SIGRETURN && locked);restored_pc=value;}
}
#define proc_addr(n) (procs+(n))
static struct cp32_fork_state *cp32_runtime_state(struct proc *p){return p && p->p_nr>LOW_USER && p->p_nr<NR_PROCS && states[p->p_nr].owner==p ? states+p->p_nr:0;}
static int cp32_runtime_is_app(struct proc *p){return cp32_runtime_state(p)!=0 && !(p->p_flags&(P_SLOT_FREE|P_ZOMBIE));}
static void cp32_runtime_interrupt(struct proc *p){assert(!locked);wakes[p->p_nr]++;}
static int lock_save(void){locked++;return 0;}
static void restore_lock(int v){assert(!v && locked);locked--;}
static void lock_ready(struct proc *p){assert(locked && !p->p_flags);ready++;}
static void panic(const char *m,int n){(void)m;(void)n;assert(0);}
typedef uintptr_t phys_bytes,vir_bytes;
static struct cp32_sigaction user_actions[2];
static phys_bytes numap(int nr,vir_bytes address,unsigned size){
 assert(locked && nr>=3 && nr<=4 && size==sizeof(user_actions[0]));
 return address==CP32_APP_DATA ? (uintptr_t)user_actions:
        address==CP32_APP_DATA+32 ? (uintptr_t)(user_actions+1):0;
}
static int cp32_exec_frame(struct proc *p,reg_t pc,reg_t sp,reg_t arg){
 if(!pc || !sp || (sp&15))return -22;
 memset(&p->p_reg,0,sizeof(p->p_reg));p->p_reg.pc=pc;p->p_reg.sp=sp;p->p_reg.psw=0x100;
 p->p_reg.a[1]=p->p_reg.a[15]=sp;p->p_reg.a[2]=arg;return 0;
}
int _sendrec(int n,message *m){(void)n;(void)m;assert(0);return 0;}
void cp32_ipc_trap(void){}
'''
test=r'''
static void setup(void){memset(procs,0,sizeof(procs));memset(states,0,sizeof(states));memset(files,0,sizeof(files));memset(wakes,0,sizeof(wakes));ready=locked=0;
 for(int n=0;n<NR_PROCS;n++){procs[n].p_nr=n;procs[n].p_flags=P_SLOT_FREE;}
 for(int n=3;n<=4;n++){procs[n].p_flags=0;procs[n].p_pid=100+n;procs[n].p_app_group=103;states[n].owner=procs+n;procs[n].p_files=files+n;}
 procs[5].p_flags=P_ZOMBIE;procs[5].p_pid=105;procs[5].p_app_group=103;
}
static int request(struct proc *p,unsigned op,int selector,unsigned arg){message m={APP_FILE,(int)op,selector,(int)arg,0};int r=999;assert(cp32_runtime_signal_request(p,&m,&r)==1);return r;}
static int action_request(struct proc *p,int sig,unsigned input,unsigned output){
 message m={APP_FILE,CP32_APP_SIGACTION,sig,(int)output,(char *)(uintptr_t)input};
 int r=999;assert(cp32_runtime_signal_request(p,&m,&r)==1);return r;
}
static void check_actions(void){
 setup();struct proc *p=procs+3,*c=procs+4;struct cp32_fork_state *s=states+3;
 unsigned sig=CP32_SIGUSR1,bit=CP32_SIGSET(sig),arg=CP32_APP_DATA,out=arg+32;
 cp32_sighandler_t fn=(cp32_sighandler_t)(uintptr_t)(CP32_APP_TEXT+16);
 struct cp32_sigaction act={fn,bit|CP32_SIGTERM_MASK|CP32_SIGKILL_MASK,CP32_SA_NODEFER};
 assert(!action_request(p,CP32_SIGKILL,0,out) && !user_actions[1].handler);
 assert(action_request(p,CP32_SIGKILL,arg,0)==-22 && action_request(p,0,0,0)==-22);
 assert(!action_request(p,sig,0,0));
 user_actions[0]=act;user_actions[1]=act;
 assert(action_request(p,sig,1,out)==-14 && user_actions[1].handler==fn);
 assert(action_request(p,sig,arg,1)==-14 && !s->handlers[sig]);
 for(unsigned bad=0;bad<7;bad++){
  user_actions[0]=act;
  if(bad==0)user_actions[0].handler=(cp32_sighandler_t)(uintptr_t)CP32_APP_TEXT_END;
  else if(bad==1)user_actions[0].mask=0x8000;
  else user_actions[0].flags=(unsigned[]){1,8,16,32,64}[bad-2];
  assert(action_request(p,sig,arg,out)==-22 && !s->handlers[sig] && user_actions[1].handler==fn);
 }
 user_actions[0]=act;assert(!action_request(p,sig,arg,arg) && !user_actions[0].handler);
 assert(!action_request(p,sig,0,out) && user_actions[1].handler==fn && user_actions[1].flags==act.flags && user_actions[1].mask==(act.mask&~CP32_SIGKILL_MASK));
 p->p_reg.pc=CP32_APP_TEXT;p->p_reg.sp=CP32_APP_TOP-64;p->p_app_sigmask=CP32_SIGSET(2);
 p->p_app_pending=bit;struct stackframe_s initial=p->p_reg;cp32_runtime_signal_return(p);
 assert(s->signal_depth==1 && s->frames[0].allow_nested && p->p_app_sigmask==(CP32_SIGSET(2)|CP32_SIGTERM_MASK));
 p->p_reg.pc=CP32_APP_TEXT+32;struct stackframe_s nested=p->p_reg;
 p->p_app_pending=bit;cp32_runtime_signal_return(p);assert(s->signal_depth==2);
 cp32_runtime_signal_fork(c,p);assert(states[4].signal_depth==2 && !c->p_app_pending);
 assert(!action_request(c,sig,0,out) && user_actions[1].flags==CP32_SA_NODEFER);
 message ret={APP_FILE,CP32_APP_SIGRETURN,0,0,0};int r;
 assert(cp32_runtime_signal_request(p,&ret,&r)==2 && !memcmp(&p->p_reg,&nested,sizeof(nested)));
 assert(cp32_runtime_signal_request(p,&ret,&r)==2 && !memcmp(&p->p_reg,&initial,sizeof(initial)) && p->p_app_sigmask==CP32_SIGSET(2));
 act.flags=CP32_SA_RESETHAND;act.mask=0;user_actions[0]=act;
 assert(!action_request(p,sig,arg,0));p->p_app_pending=bit;cp32_runtime_signal_return(p);
 assert(!action_request(p,sig,0,out) && !user_actions[1].handler && (p->p_app_sigmask&bit));
 p->p_app_pending=bit;assert(cp32_runtime_signal_request(p,&ret,&r)==2);cp32_runtime_signal_return(p);
 assert(p->p_exitstatus==sig && p->p_reg.pc==(reg_t)signal_exit);
 p->p_app_pending=bit;user_actions[0]=(struct cp32_sigaction){(cp32_sighandler_t)1,0,0};
 assert(!action_request(p,sig,arg,0) && !p->p_app_pending && p->p_app_ignore==bit);
 assert(request(p,CP32_APP_SIGNAL,sig,CP32_APP_TEXT+16)==1 && !p->p_app_ignore && !s->actions[sig].flags);
 s->signal_depth=CP32_SIGNAL_FRAMES;s->frames[CP32_SIGNAL_FRAMES-1].allow_nested=1;
 p->p_app_pending=bit;assert(!cp32_runtime_next_signal(p,s));
 p->p_app_pending|=CP32_SIGTERM_MASK;assert(cp32_runtime_next_signal(p,s)==CP32_SIGTERM);
 p->p_app_pending|=CP32_SIGKILL_MASK;assert(cp32_runtime_next_signal(p,s)==CP32_SIGKILL);
 cp32_runtime_signal_exec(c);assert(!action_request(c,sig,0,out) && !user_actions[1].handler && !user_actions[1].flags && !user_actions[1].mask);
}
int main(void){check_actions();setup();struct proc *p=procs+3,*c=procs+4;struct cp32_fork_state *s=states+3,*cs=states+4;
 unsigned bit=CP32_SIGSET(CP32_SIGUSR1);
 assert(request(p,CP32_APP_SIGNAL,9,1)==-22);
 assert(request(p,CP32_APP_SIGNAL,10,CP32_APP_TEXT-1)==-22);
 assert(request(p,CP32_APP_SIGNAL,10,CP32_APP_TEXT_END)==-22);
 assert(request(p,CP32_APP_SIGNAL,10,CP32_APP_TEXT+16)==0);
 p->p_app_pending=bit;assert(request(p,CP32_APP_SIGNAL,10,1)==(int)CP32_APP_TEXT+16 && !p->p_app_pending);
 assert(!request(p,CP32_APP_KILL,p->p_pid,10) && !p->p_app_pending && !wakes[3]);
 assert(request(p,CP32_APP_SIGNAL,10,CP32_APP_TEXT+16)==1);
 assert(!request(p,CP32_APP_SIGMASK,0,bit|CP32_SIGKILL_MASK) && p->p_app_sigmask==bit);
 assert(!request(p,CP32_APP_KILL,p->p_pid,10) && !request(p,CP32_APP_KILL,p->p_pid,10));
 assert(p->p_app_pending==bit && !wakes[3]);assert(request(p,CP32_APP_SIGPENDING,0,0)==(int)bit);
 assert(request(p,CP32_APP_SIGMASK,1,bit)==(int)bit && !p->p_app_sigmask);
 assert(request(p,CP32_APP_KILL,(-2147483647-1),0)==-22);
 assert(request(p,CP32_APP_KILL,105,0)==0 && request(p,CP32_APP_KILL,1,0)==-3);
 assert(!request(p,CP32_APP_KILL,-103,15) && wakes[3]==1 && wakes[4]==1);
 /* A member that drops privilege immediately loses access to a root-only group. */
 message setuid={0};setuid.m1_i1=CP32_APP_SETUID;setuid.m1_i2=411;
 assert(!process_setid(p->p_files,&setuid));
 c->p_app_group=104;assert(request(p,CP32_APP_KILL,-104,0)==-1);
 assert(!process_setid(c->p_files,&setuid) && !request(p,CP32_APP_KILL,-104,0));
 c->p_app_group=103;
 /* Signal and existence probes honor MINIX real/effective UID identities. */
 files[3].uid=100;files[3].euid=101;files[4].uid=200;files[4].euid=201;
 assert(request(p,CP32_APP_KILL,104,0)==-1 && request(p,CP32_APP_KILL,104,15)==-1);
 assert(request(p,CP32_APP_KILL,999,0)==-3);
 assert(!request(p,CP32_APP_KILL,0,0)); /* own permitted member wins over denied peer */
 c->p_app_group=104;assert(request(p,CP32_APP_KILL,-104,0)==-1);c->p_app_group=103;
 for(unsigned a=0;a<2;a++)for(unsigned b=0;b<2;b++) {
  files[4].uid=200;files[4].euid=201;
  if(b)files[4].euid=a ? 101:100;else files[4].uid=a ? 101:100;
  assert(!request(p,CP32_APP_KILL,104,0));
 }
 procs[5].p_zombie_uid=200;procs[5].p_zombie_euid=201;
 assert(request(p,CP32_APP_KILL,105,0)==-1 && request(p,CP32_APP_KILL,105,15)==-3);
 procs[5].p_zombie_euid=100;assert(!request(p,CP32_APP_KILL,105,0));
 files[3].euid=0;files[4].uid=200;files[4].euid=201;
 assert(!request(p,CP32_APP_KILL,104,0));
 p->p_app_pending=bit;p->p_app_sigmask=CP32_SIGSET(12);
 for(unsigned i=0;i<16;i++)p->p_reg.a[i]=0x10203040+i;
 p->p_reg.pc=CP32_APP_TEXT+32;p->p_reg.psw=0x110;p->p_reg.sp=CP32_APP_TOP-64;
 p->p_reg.sar=7;p->p_reg.lbeg=8;p->p_reg.lend=9;p->p_reg.lcount=10;
 struct stackframe_s original=p->p_reg;
 cp32_runtime_signal_return(p);
 assert(caught_signal==10);
 assert(s->signal_depth && !memcmp(&s->frames[0].registers,&original,sizeof(original)));
 assert(p->p_reg.pc==(reg_t)signal_trampoline && p->p_reg.a[2]==CP32_APP_TEXT+16 && p->p_reg.a[3]==10);
 assert(p->p_app_sigmask==(CP32_SIGSET(12)|bit) && !p->p_app_pending);
 /* Fork from within a handler must retain the pending sigreturn context. */
 c->p_app_pending=1;cp32_runtime_signal_fork(c,p);
 assert(cs->signal_depth && cs->frames[0].mask==CP32_SIGSET(12) && !c->p_app_pending);
 assert(!memcmp(&cs->frames[0].registers,&original,sizeof(original)) && cs->handlers[10]==s->handlers[10]);
 message m={APP_FILE,CP32_APP_SIGRETURN,0,0,0};int r;
 p->p_flags=RECEIVING;p->p_blocked_frame_valid=1;p->p_messbuf=&m;
 assert(cp32_runtime_signal_request(p,&m,&r)==2 && r==0 && ready==1 && !locked);
 assert(restored_pc==original.pc);
 assert(!memcmp(&p->p_reg,&original,sizeof(original)) && p->p_app_sigmask==CP32_SIGSET(12));
 assert(!p->p_flags && !p->p_messbuf && !p->p_blocked_frame_valid && !s->signal_depth);
 assert(cp32_runtime_signal_request(p,&m,&r)==1 && r==-22);
 c->p_flags=RECEIVING;assert(cp32_runtime_signal_request(c,&m,&r)==2 && !cs->signal_depth);
 assert(!memcmp(&c->p_reg,&original,sizeof(original)));
 /* Defer arbitrary kernel callback PCs, deliver at the completed-IPC gate. */
 p->p_app_pending=bit;p->p_reg.pc=1;cp32_runtime_signal_return(p);assert(!s->signal_depth && p->p_app_pending==bit);
 p->p_reg.pc=(reg_t)cp32_ipc_trap+3;cp32_runtime_signal_return(p);assert(s->signal_depth);
 p->p_reg.pc=CP32_APP_TEXT;p->p_app_pending=CP32_SIGKILL_MASK;
 cp32_runtime_signal_return(p);assert(p->p_exitstatus==9 && p->p_reg.pc==(reg_t)signal_exit);
 /* Insufficient handler stack fails terminally instead of writing below it. */
 s->signal_depth=0;p->p_exitstatus=0;p->p_app_pending=bit;p->p_app_sigmask=0;
 p->p_reg.pc=CP32_APP_TEXT;p->p_reg.sp=CP32_APP_STACK+16;
 cp32_runtime_signal_return(p);assert(p->p_exitstatus==11 && p->p_reg.pc==(reg_t)signal_exit);
 s->handlers[12]=1;s->signal_depth=1;cp32_runtime_signal_exec(p);
 assert(!s->signal_depth && !s->handlers[10] && s->handlers[12]==1);
 /* Save separate contexts for an explicitly suspended outer handler. */
 setup();s->handlers[10]=CP32_APP_TEXT+16;s->handlers[12]=CP32_APP_TEXT+32;
 p->p_reg=original;
 unsigned prior=bit|CP32_SIGTERM_MASK,temporary=CP32_SIGSET(12);
 p->p_app_pending=bit;s->suspended=1;s->suspend_mask=prior;p->p_app_sigmask=temporary;
 cp32_runtime_signal_return(p);
 assert(s->signal_depth==1 && !s->suspended && s->frames[0].mask==prior);
 assert(p->p_app_sigmask==(temporary|bit));
 struct stackframe_s interrupted=p->p_reg;
 interrupted.pc=(reg_t)cp32_ipc_trap+3;interrupted.sp-=256;
 p->p_reg=interrupted;p->p_app_pending=temporary;s->suspended=1;
 s->suspend_mask=p->p_app_sigmask;p->p_app_sigmask=CP32_SIGSET(1);
 cp32_runtime_signal_return(p);
 assert(s->signal_depth==2 && !s->suspended && p->p_app_sigmask==(CP32_SIGSET(1)|temporary));
 assert(!memcmp(&s->frames[1].registers,&interrupted,sizeof(interrupted)));
 cp32_runtime_signal_fork(c,p);
 for(int n=3;n<=4;n++){
  struct proc *owner=procs+n;owner->p_flags=RECEIVING;
  assert(cp32_runtime_signal_request(owner,&m,&r)==2 && states[n].signal_depth==1);
  assert(!memcmp(&owner->p_reg,&interrupted,sizeof(interrupted)) && owner->p_app_sigmask==(temporary|bit));
  owner->p_flags=RECEIVING;assert(cp32_runtime_signal_request(owner,&m,&r)==2 && !states[n].signal_depth);
  assert(!memcmp(&owner->p_reg,&original,sizeof(original)) && owner->p_app_sigmask==prior);
 }
 s->suspended=1;s->suspend_mask=bit;p->p_app_sigmask=0;p->p_app_pending=CP32_SIGTERM_MASK;
 cp32_runtime_signal_return(p);
 assert(p->p_exitstatus==CP32_SIGTERM && p->p_reg.pc==(reg_t)signal_exit && !s->signal_depth);
 puts("runtime signals: credential permissions, masks/selectors, async frame injection, exact sigreturn, handler-fork inheritance and stack failure PASS");
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(pre+source+test)
 subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all','-I'+str(root/'src/apps/hello'),'-iquote',str(root/'src/kernel'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
