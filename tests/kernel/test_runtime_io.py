"""ABI37 standard streams preserve interrupted-I/O errno and short progress."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
source=r'''
#include <assert.h>
#include "io.h"
static int result=-EINTR,partial,writes;
static int read_cb(char *p,unsigned n){(void)p;(void)n;return result;}
static int write_cb(const char *p,unsigned n){(void)p;(void)n;writes++;return partial && writes==1 ? 2:result;}
int main(void){
 struct cp32_app_services s={.version=37,.read=read_cb,.write=write_cb};char data[8]={0};
 assert(!io_init(&s));
 assert(read(0,data,1)==-1 && cp32_errno==EINTR);
 assert(write(1,data,1)==-1 && cp32_errno==EINTR);
 writes=0;partial=1;assert(write(2,data,4)==2 && writes==2 && cp32_errno==EINTR);
 partial=0;s.version=36;
 assert(read(0,data,1)==-1 && cp32_errno==EIO);
 assert(write(1,data,1)==-1 && cp32_errno==EIO);
 s.version=37;result=-EFAULT;
 assert(read(0,data,1)==-1 && cp32_errno==EFAULT);
 result=2;assert(read(0,data,1)==-1 && cp32_errno==EIO);
 assert(write(1,data,1)==-1 && cp32_errno==EIO);
 result=0;assert(!read(0,data,1) && !write(1,data,1));
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(source)
 subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-fsanitize=undefined',
  '-I'+str(root/'src/apps/lib'),str(p/'test.c'),str(root/'src/apps/lib/io.c'),
  '-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('runtime I/O: EINTR/error propagation, partial write progress and legacy compatibility PASS')
