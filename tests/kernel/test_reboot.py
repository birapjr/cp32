"""Exercise the production FS service and both commands with an isolated reset target."""
from pathlib import Path
import subprocess,sys,tempfile
root=Path(__file__).resolve().parents[2]
sys.path[:0]=[str(root/'tests'),str(root/'tools')]
from test_idle_handoff import extract_function
from make_minix_demo import build_image
service=extract_function(root/'src/kernel/cp32-shell.c','cp32_shell_reboot')
with tempfile.TemporaryDirectory() as work:
    work=Path(work)
    (work/'volume').write_bytes(build_image(True))
    (work/'service.c').write_text('''#include "fproc.h"
#include "abi.h"
#define CP32_IRAM_EXT
#define CP32_DEV_SYNC 11
#define OK 0
extern struct cp32_fproc caller;
#define cp32_app_state caller
int cp32_shell_disk_io(int,unsigned,char *,int);
void cp32_hardware_reset(void);
'''+service)
    for ram in (0,1):
        sources=[str(p) for p in (root/'src/fs').glob('*.c') if not (ram and p.name=='create.c')]
        subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-fsanitize=undefined',
            '-fno-sanitize-recover=all','-DCP32_ROOT_RAM='+str(ram),'-I'+str(root/'src/fs'),
            '-I'+str(root/'src/apps/hello'),'-I'+str(root/'src/apps/lib'),str(work/'service.c'),
            str(root/'tests/fs/test_reboot.c'),str(root/'src/apps/lib/io.c'),str(root/'src/apps/hello/hello.c'),
            *sources,'-o',str(work/'test')],check=True)
        cases=[(name,0) for name in ('normal','interrupt','args','--reboot-check','--reboot-now','--reboot-orphan')]
        if not ram:
            cases.extend((name,0) for name in ('first','prewrite','final','success','mixed','linked','lastclose',
                'orphan-collision','orphan-write-error','orphan-unlink-error','orphan-sync-error'))
            cases.extend((name,step) for name in ('partial','committed') for step in (1,2,3))
        for name,step in cases:subprocess.run([str(work/'test'),str(work/'volume'),name,str(step)],check=True)
print('reboot: privilege, malformed requests, media sync, pending inodes, interrupted cleanup, reuse, retry and explicit reset pass')
