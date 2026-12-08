from pathlib import Path
import sys,tempfile,subprocess
sys.dont_write_bytecode=True
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'tests'))
from test_idle_handoff import extract_function
code='\n'.join(extract_function(root/'src/kernel/cp32-shell.c',n) for n in ('cp32_shell_app_input','cp32_shell_words','cp32_shell_redirect','cp32_shell_test_progress','cp32_shell_app_tests','cp32_shell_launch','cp32_shell_hello'))
pre=r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#define CP32_MINIX_PATH_MAX 255
#define DEV_READ 3
#define DEV_WRITE 4
#define NO_NUM 0
static void panic(const char *s,int n){(void)s;(void)n;assert(0);}
#define CP32_HELLO_TEST_REQUEST 203
#define CP32_IRAM_EXT
struct cp32_exec_file {unsigned size;unsigned short mode,uid,gid;};
static char cp32_shell_cwd[256]="/";
static const char *expected_path="/boot/hello", *expected_name="hello";
static int denied,missing,statfail,exitcode,suite_mode,suite_step,fail_step;
static int opens,closes,runs,expected,fail;
static char printed[4096],displayed[8192];
static int cp32_shell_usb_only;
static void cp32_shell_display(const char *s){if(!cp32_shell_usb_only)strcat(displayed,s);}
static int cp32_shell_input_fd=-1,redirected;
#define CP32_TTY_INPUT (-1)
struct cp32_fproc {int fds[7];};
static struct cp32_fproc cp32_app_state={.fds={CP32_TTY_INPUT}};
static int cp32_fproc_handle(struct cp32_fproc *p,int fd){return p->fds[fd];}
static int cp32_fd_read(int fd,char *b,unsigned n){assert(fd==3 && n==64);memcpy(b,"file",4);return 4;}
static int service_fail,ps_calls,mm_calls,disk_calls;
static void cp32_shell_ps(void){ps_calls++;}
static int cp32_shell_mm_exchange(void){mm_calls++;return service_fail==1;}

static int flushed,input_result=5;
static void cp32_shell_flush(void) {flushed=1;}
static int cp32_shell_tty_io(int op,char *buffer,int count) {
 if(op==DEV_WRITE){strncat(displayed,buffer,count);return count;}
 assert(flushed && op==DEV_READ && count==64);
 if(input_result>0) memcpy(buffer,"test\n",5);
 return input_result;
}
static int cp32_shell_app_read,cp32_shell_app_output;
static int cp32_minix_abspath(const char *cwd,const char *p,char *out){
 if(p[0]=='/') strcpy(out,p); else snprintf(out,256,"%s/%s",cwd,p);
 return 0;
}
static int cp32_shell_open_file(const char *p){if(!strcmp(p,"/boot/readme")){opens++;return 3;}assert(!strcmp(p,expected_path));if(missing)return -1;opens++;return 2;}
static int cp32_shell_state,cp32_shell_disk_read;
static unsigned cp32_root_capacity(void){return 65536;}
static int cp32_fproc_exec_open(int *state,int read,unsigned capacity,const char *path,struct cp32_exec_file *file){
 (void)read;(void)capacity;assert(state==&cp32_shell_state && !strcmp(path,expected_path));
 if(denied)return -13;
 if(missing || statfail)return -2;
 file->size=100;file->mode=0106711;file->uid=23;file->gid=42;opens++;return 2;
}
static void cp32_fd_close(int fd){assert(fd==2 || fd==3);closes++;}
static void cp32_shell_print(const char *p){strcat(printed,p);cp32_shell_display(p);}
static void cp32_shell_print_u32(unsigned n){char b[16];snprintf(b,sizeof(b),"%u",n);strcat(printed,b);}
int cp32_shell_app_input(char *,unsigned);
static int cp32_application_run(int read,void *ctx,const struct cp32_exec_file *file,unsigned argc,
 const char *const argv[],int out,int *status) {
 (void)read;(void)out;assert(*(int *)ctx==2 && file->size==100 && file->mode==0106711 && file->uid==23 && file->gid==42 && argc==(unsigned)expected);
 if(suite_mode) {
  static const char *cases[]={"--process","--signals","--orphan","--io-exec"};
  runs++;*status=0;
  if(!suite_step++){assert(!strcmp(argv[1],"--t"));*status=suite_mode==2 ? 202:CP32_HELLO_TEST_REQUEST;return 0;}
  assert(suite_step<=5 && !strcmp(argv[1],cases[suite_step-2]));
  if(suite_step-2==fail_step){if(suite_mode==3)return -8;if(suite_mode==4)*status=77;}
  return 0;
 }
 assert(!strcmp(argv[0],expected_name));
 if(argc==3) assert(!strcmp(argv[1],"one") && !strcmp(argv[2],"two"));
 cp32_app_state.fds[0]=cp32_shell_input_fd>=0 ? cp32_shell_input_fd+1:CP32_TTY_INPUT;
 if(redirected) {char b[64];assert(cp32_shell_input_fd==3 && cp32_shell_app_input(b,64)==4 && !memcmp(b,"file",4));}
 runs++;*status=exitcode;return fail;
}
'''
tests=r'''
int main(void){
 char input[64];memset(input,0x5a,sizeof(input));
 assert(cp32_shell_app_input(input,64)==5 && !memcmp(input,"test\n",5));
 assert(input[5]==0x5a);flushed=0;input_result=-1;
 assert(cp32_shell_app_input(input,64)==-1 && input[5]==0x5a);
 assert(cp32_shell_app_input(input,65)==-1);

 char words[64]; const char *av[9]; unsigned ac=99;
 strcpy(words,"\"one two\" '' a\\ b x'yz' \"c\\qd\"");
 assert(!cp32_shell_words(words,av,9,&ac) && ac==5);
 assert(!strcmp(av[0],"one two") && !strcmp(av[1],"") && !strcmp(av[2],"a b"));
 assert(!strcmp(av[3],"xyz") && !strcmp(av[4],"c\\qd"));
 strcpy(words,"'unfinished");assert(cp32_shell_words(words,av,9,&ac)==-2);
 strcpy(words,"end\\");assert(cp32_shell_words(words,av,9,&ac)==-2);
 strcpy(words,"a b");assert(cp32_shell_words(words,av,1,&ac)==-1);
 cp32_shell_hello("'unfinished");
 assert(!strcmp(printed,"Invalid command quoting\r\n") && !opens && !runs);
 printed[0]=0;
 expected=1;cp32_shell_hello("");assert(!strcmp(printed,"Hello exit=0\r\n"));
 printed[0]=0;expected=3;cp32_shell_hello("  one\t two  ");assert(runs==2);
 printed[0]=0;cp32_shell_hello("1 2 3 4 5 6 7 8 9");assert(runs==2);
 assert(!strcmp(printed,"Usage: hello [up to 8 arguments]\r\n"));
 printed[0]=0;expected=9;cp32_shell_hello("1 2 3 4 5 6 7 8");assert(runs==3);
 char longarg[65];memset(longarg,'a',64);longarg[64]=0;
 printed[0]=0;cp32_shell_hello(longarg);assert(runs==3);
 printed[0]=0;expected=1;fail=-1;cp32_shell_hello("");
 assert(!strcmp(printed,"Hello load failed\r\n") && opens==closes);
 fail=0;expected_path="/boot/echo";expected_name="/boot/echo";expected=3;
 printed[0]=0;cp32_shell_launch("/boot/echo one two",0);
 assert(!strcmp(printed,"Application exit=0\r\n") && opens==closes);
 strcpy(cp32_shell_cwd,"/boot");expected_name="echo";
 printed[0]=0;cp32_shell_launch("echo one two",0);
 assert(!strcmp(printed,"Application exit=0\r\n"));
 for(int repeat=0;repeat<12;repeat++) {
   int before=runs;
   printed[0]=0;denied=1;cp32_shell_launch("echo",0);
   assert(!strcmp(printed,"File is not executable\r\n") && runs==before);
   denied=0;missing=1;printed[0]=0;cp32_shell_launch("echo",0);
   assert(!strcmp(printed,"Cannot open executable\r\n") && runs==before);
   missing=0;statfail=-1;printed[0]=0;cp32_shell_launch("echo",0);
   assert(!strcmp(printed,"Cannot open executable\r\n") && runs==before);
   statfail=0;fail=-1;expected=1;printed[0]=0;cp32_shell_launch("echo",0);
   assert(!strcmp(printed,"Application load failed\r\n"));fail=0;
   printed[0]=0;cp32_shell_launch("echo",0);
   assert(!strcmp(printed,"Application exit=0\r\n") && opens==closes);
 }
 printed[0]=0;cp32_shell_launch("",0);assert(strstr(printed,"Usage: run"));
 printed[0]=0;cp32_shell_launch("echo 1 2 3 4 5 6 7 8 9",0);assert(strstr(printed,"Usage: run"));
 /* Bare commands use /boot independently of cwd; slash bypasses lookup. */
 strcpy(cp32_shell_cwd,"/elsewhere");expected_path="/boot/echo";
 expected_name="echo";expected=3;printed[0]=0;
 cp32_shell_launch("echo one two",2);
 assert(!strcmp(printed,"Application exit=0\r\n") && opens==closes);
 expected_path="/elsewhere/./echo";expected_name="./echo";expected=1;
 printed[0]=0;cp32_shell_launch("./echo",2);
 assert(!strcmp(printed,"Application exit=0\r\n"));
 expected_path="/boot/echo";expected_name="/boot/echo";
 printed[0]=0;cp32_shell_launch("/boot/echo",2);
 assert(!strcmp(printed,"Application exit=0\r\n"));
 missing=1;printed[0]=0;cp32_shell_launch("/boot/echo",2);
 assert(!strcmp(printed,"Command not found\r\n"));missing=0;
 denied=1;printed[0]=0;cp32_shell_launch("/boot/echo",2);
 assert(!strcmp(printed,"File is not executable\r\n"));denied=0;
 strcpy(cp32_shell_cwd,"/boot");expected_name="echo";
 const char *path;
 strcpy(words,"echo '<' \\<");assert(!cp32_shell_redirect(words,&path) && !path);
 strcpy(words,"echo < 'readme'");assert(!cp32_shell_redirect(words,&path) && !strcmp(path,"readme"));
 strcpy(words,"echo << readme");assert(cp32_shell_redirect(words,&path)==-1);
 strcpy(words,"echo <");assert(cp32_shell_redirect(words,&path)==-1);
 strcpy(words,"echo < readme extra");assert(cp32_shell_redirect(words,&path)==-1);
 redirected=1;printed[0]=0;cp32_shell_launch("echo < readme",0);
 assert(!strcmp(printed,"Application exit=0\r\n") && cp32_shell_input_fd==-1 && opens==closes);
 fail=-1;printed[0]=0;cp32_shell_launch("echo < readme",0);
 assert(cp32_shell_input_fd==-1 && opens==closes);fail=0;redirected=0;
 printed[0]=0;exitcode=-7;cp32_shell_launch("echo",0);assert(!strcmp(printed,"Application exit=-7\r\n"));

 expected_path="/boot/hello";expected_name="hello";expected=2;exitcode=0;
 strcpy(cp32_shell_cwd,"/");suite_mode=1;fail_step=-1;suite_step=0;printed[0]=displayed[0]=0;
 cp32_shell_hello("--t");
 assert(!cp32_shell_usb_only && !strcmp(displayed,"\r\n.....\r\n[TEST ALL PASS]\r\n"));
 assert(suite_step==5 && ps_calls==1 && mm_calls==1 && disk_calls==0 && opens==closes);
 assert(strstr(printed,"[TEST ALL PASS]") && strstr(printed,"Hello exit=0"));
 for(int step=0;step<4;step++) {
  fail_step=step;suite_mode=4;suite_step=0;printed[0]=displayed[0]=0;
  cp32_shell_hello("--t");
  assert(!cp32_shell_usb_only && !strncmp(displayed,"\r\n",2));
  for(int dot=0;dot<step;dot++)assert(displayed[2+dot]=='.');
  assert(!strcmp(displayed+2+step,"\r\n[TEST FAIL]\r\n"));
  assert(suite_step==step+2 && opens==closes && ps_calls==1);
  assert(strstr(printed,"[TEST FAIL]") && strstr(printed,"Hello exit=77") && !strstr(printed,"ALL PASS"));
 }
 suite_mode=3;fail_step=0;suite_step=0;printed[0]=displayed[0]=0;cp32_shell_hello("--t");
 assert(suite_step==2 && opens==closes && strstr(printed,"Hello load failed") && !strstr(printed,"ALL PASS"));
 suite_mode=2;suite_step=0;printed[0]=displayed[0]=0;cp32_shell_hello("--t");
 assert(suite_step==1 && strstr(printed,"update hello") && !strstr(printed,"ALL PASS"));
 suite_mode=1;fail_step=-1;
 for(int failure=1;failure<=1;failure++) {
  service_fail=failure;suite_step=0;printed[0]=displayed[0]=0;cp32_shell_hello("--t");
  assert(suite_step==5 && opens==closes && strstr(printed,"[TEST FAIL]") && !strstr(printed,"ALL PASS"));
 }
 service_fail=0;suite_step=0;printed[0]=displayed[0]=0;cp32_shell_launch("/boot/hello --t",0);
 assert(suite_step==5 && opens==closes && strstr(printed,"ALL PASS"));
 suite_step=0;printed[0]=displayed[0]=0;cp32_shell_hello("--t < readme");
 assert(!suite_step && opens==closes && strstr(printed,"no redirection"));

}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(pre+code+tests)
 subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
