# CP32

**A bare-metal, Unix-like operating system for the M5Stack Cardputer Adv.**

CP32 adapts MINIX 2.0 architecture to the ESP32-S3 (Xtensa LX7), running directly
on the hardware without ESP-IDF or Arduino. It provides a keyboard/LCD shell,
persistent microSD storage, kernel services and separately compiled applications.
The port is usable for development and experimentation, but is not a complete
MINIX or POSIX system.

[Build and flash](#build-and-flash) · [Start the shell](#start-the-shell) ·
[Commands](#shell-commands) · [Application API](#application-api) ·
[Debugging and validation](#debugging-and-validation)

## Current status

| Area | Implemented |
| --- | --- |
| Kernel | Standalone boot, exception vectors, task scheduling, timer interrupts, blocking message passing, memory allocation and system/device services through IPC. |
| Console | Cardputer keyboard, LCD text output, line input, backspace, scrolling and a blinking block cursor. USB Serial/JTAG accepts terminal input and streams diagnostics in development mode. |
| Storage | Persistent MINIX V2 root filesystem on microSD over hardware SPI2, with a GPIO-SPI alternative and a separate RAM recovery build. |
| Filesystem | File/directory reads, growing directories, metadata, seeking, creation, writes, sparse extension, truncation, hard links, unlink, empty-directory removal, file replacement and directory moves, numeric permission changes and free-space reporting. |
| File lifetime | Shared open descriptions, independent opens, descriptor duplication, close-on-exec, and continued access after unlink until final close reclaims storage. |
| Applications | Six ELF programs loaded from SD: `hello`, `echo`, `cat`, `wc`, `ls` and `exec`; arguments, initial environment, PID/parent queries, exit status and heap allocation. |
| Process filesystem state | Application-owned cwd, umask, descriptor namespace and flags, inherited on launch and preserved across successful exec as appropriate. Exit releases owned references. |
| Fork/wait | Private application images, shared inherited file offsets, distinct PIDs, resource-bounded fork nesting. Exited children retain real process slots until collected; there is no separate eight-result limit. Selective, any-child and process-group waits, including live-child WNOHANG. |
| Process lifecycle | MM owns launch, fork, staged exec, exit and wait. Each live process retains private image storage, filesystem state, parent/group identity and signal state. PID 1 INIT adopts and collects orphans. |
| Process accounting | `cp32_times()` reports caller and accumulated child user/system ticks plus uptime at 60 Hz; `ps` exposes task/process accounting. |
| Process groups | `cp32_getpgrp()`, `cp32_setsid()` and group-selecting waits; group identity survives fork/exec. |
| Application faults | Default termination for supported faults in active application text, with parent wait status and resource cleanup. |
| Concurrent execution | The timer rotates runnable applications after six CPU ticks each. Image swaps run on the kernel exception stack. IPC translates saved buffers and FS pins borrowed buffers during I/O. |
| Signals and blocking | Signals 1–15, PID/group selection with credential checks, handlers, pending masks and exact signal return. Terminal reads and live-child waits sleep independently and return `EINTR` when interrupted. SIGKILL cannot be blocked or ignored. |
| Exec | Replace the foreground application's image while retaining PID and non-CLOEXEC files. Invalid paths/images and failed staging return an error without destroying the running program. |
| Time and persistence | Explicit time APIs, automatic data/directory/permission-change timestamps, synchronous verified SD writes and `sync`/`fsync`. File contents and timestamps survive restart. |
| Maintenance | Optional firmware updates applications directly on SD. Host tools generate configurable SD images and check offline filesystem consistency without modifying media. |

Current source identifies as **SYS-REBOOT 222** and keeps application service ABI
**37**. The Cardputer has passed per-process credential queries, signal masks
and actions, pause, alarm delivery, absolute brk, caller-supplied exec
environments and real-ID access checks. USB input also passed a direct
power-on process-suite run. The operator confirmed its five LCD dots and
blinking cursor.
[Cold boot](docs/hardware/usb-tty-v208-power-on.log) ·
[Signal actions](docs/hardware/sigaction-v212-normal.log) ·
[Exec environments](docs/hardware/exec-env-v213-normal.log) ·
[Access checks](docs/hardware/fs-access-v214-normal.log).

The 100 MiB filesystem and data timestamps passed a
[two-boot persistence check](docs/hardware/fs-data-time-v166-pass.log);
[directory and metadata timestamps](docs/hardware/fs-meta-time-v167-pass.log)
also survived restart. Detailed acceptance history and remaining work live in
[plan.md](plan.md), [issues.md](issues.md) and the
[cumulative hardware checklist](docs/hardware/pending-tests.md).

### Current boundaries

- The shell, FS and MM are kernel-linked services. The shell starts one foreground
  job at a time; its independently scheduled children can fork and exec other
  programs. The shell resumes when the root and its adopted descendants finish.
  A separate user-space shell, background jobs and full libc remain later work.
- Each process has a private 32 KiB image plus about 2 KiB of lifecycle/filesystem
  metadata. A single physical execution window holds the selected image:
  16 KiB text, 12 KiB data/heap and 4 KiB stack. Timer switches copy images in
  internal SRAM; this is single-core preemption, without memory protection.
  Available heap and process slots bound concurrency; failed fork/exec returns
  an error while preserving the caller.
- `cp32_sigaction` queries and installs a handler, signal mask and flags.
  `CP32_SA_RESETHAND` restores default disposition before entry. Following
  MINIX 2, `CP32_SA_NODEFER` removes the delivered signal from the handler
  mask after applying the action mask. Other flag bits return `EINVAL`,
  including ONSTACK, RESTART, SIGINFO, NOCLDWAIT and NOCLDSTOP.
  `cp32_signal` handlers defer other catches until return or `sigsuspend`.
  MM saves up to 16 nested register contexts. Additional catches stay pending
  until a frame is available. SIGKILL and default termination remain eligible.
  Signals interrupt terminal reads and waits. Bounded synchronous disk transfers
  finish before delivery. Supported hardware faults terminate the affected process.
  Kernel and callback faults and nested exceptions remain terminal.
- Each application has seven local descriptor slots (0–6). Stdin, stdout and
  stderr start on the console unless redirected. Applications may close,
  duplicate or redirect all seven. Duplicates share offsets and status flags.
  The backend holds eight inode handles. The shell supports input redirection;
  output redirection syntax and pipelines remain future shell work.
- The filesystem is single-mount. Names are at most **14 bytes**, paths at most
  **255 bytes**. Directories grow through direct and single-indirect blocks
  (up to 263 KiB with 1 KiB zones), reusing deleted slots.
  Symbolic links, recursive deletion, mounts and hot removal/remount are unsupported.
  Replacement of open/current working directories remains protected.
- Application hard links, unlink, rename, mkdir and rmdir check effective IDs.
  Each supplied path component needs directory search permission. Changing a
  name requires write and search in its parent. Rename checks both parents.
  `hello --ns` exercises these paths on the shipped volume without changing it.
- Writes/reclamation support **1 KiB zones and direct/single-indirect mappings
  through 263 KiB**, bounded by volume space and the superblock maximum.
  Read support also includes double-indirect files. The generated SD volume
  is **100 MiB with 4,096 inodes**; RAM recovery keeps its 64 KiB fixture.
  Use `df` to check available space.
- The FS checks effective IDs for path search during open, directory reads,
  stat, chdir and exec. New files and directories inherit the effective owner
  and group. Existing descriptors retain their open-time access. Namespace
  updates require write and search on the affected parent directories. Root
  or the inode owner can change mode.
- Wall time starts at the Unix epoch after each boot until explicitly set.
  There is no persistent RTC or network time synchronization. Stored inode
  timestamps persist, but a later read can move access time backwards when
  the clock has reset.
- SD writes are synchronous and verified by readback. There is no journaling,
  automatic repair, rollback or power-loss atomicity. Failed writes can leave
  partial changes, leaked allocations or excess links; further device writes
  are disabled until reboot. Deletion does not securely erase data.

## Build and flash

Install `make`, Python 3, the `xtensa-esp32s3-elf-gcc` toolchain/binutils and
`esptool` on your PATH. Host tests also need a host C compiler (`cc`).
Run Makefile commands from `src/`:

```sh
cd src
make clean
make
make tests
make flash
```

The flash target uses `/dev/cu.usbmodem2101` on macOS. Adjust the device path in
[src/Makefile](src/Makefile) for your computer. If necessary, hold **Go (G0)**
while connecting the USB data cable to enter ROM download mode.

| Build | Command | Output directory |
| --- | --- | --- |
| SD root, hardware SPI2 (default) | `make` | `build/` |
| SD root, GPIO SPI | `make SD_SPI=soft` | `build-sd-soft/` |
| Read-only RAM recovery | `make STORAGE=ram` | `build-ram/` |
| SD application updater | `make updater` | `build-updater/` |
| GPIO-SPI updater | `make SD_SPI=soft UPDATE_APPS=1` | `build-sd-soft-updater/` |

Use the same configuration variables with `clean` and `flash`. RAM recovery
recreates its embedded filesystem at boot; its application mutation APIs return
read-only errors. Updater builds require SD storage.

The default outputs include:

- `build/cp32.elf`, `build/cp32.bin` and `build/cp32.map`.
- `build/{hello,echo,cat,wc,ls,exec}.elf` and individual linker maps.
- `build/minix-demo.img` (64 KiB recovery/test fixture) and `build/sdcard.img`
  (101 MiB whole-card image containing a 100 MiB filesystem).

`make hello`, `make echo`, `make cat`, `make wc`, `make ls` and `make exec`
build applications individually. Applications, filesystem C, MM allocation/image
helpers, shell, memory/storage, CLOCK and system-task C, and selected
application service routines use `-Os`. Startup, assembly entry paths and the
remaining kernel generally use `-O0`. Command handlers keep
separate stack frames so their temporary buffers do not inflate the shell’s
exec call chain. The host suite checks compiler stack-usage reports. The build
remains freestanding with the Xtensa call0 ABI and internal-SRAM placement checks.

The combined shell/filesystem server owns an 8 KiB stack allocated from the MM
heap at boot. This leaves 184 KiB of the normal SD heap, 152 KiB in the updater,
and 120 KiB in RAM recovery before other allocations. The stack remains reserved
for the entire boot. Compiled stack checks include exec and nested rename paths.

### Prepare storage

The default root is a MINIX V2 partition on the microSD card. The generated
`build/sdcard.img` contains an MBR and a 100 MiB MINIX V2 filesystem with
4,096 inodes and all six programs. The partition starts at sector 2048; the
remaining space on a larger card is unpartitioned. The image occupies 101 MiB
including that initial 1 MiB gap. This does not increase kernel RAM usage.
`make sdimage` builds it; `make sdimage SD_SIZE_MIB=200 SD_INODES=8192` selects
a different size. Supported generator bounds are 1–1024 MiB and up to 65,535
inodes, subject to metadata fitting. `make fsck` verifies the generated image.
Copying that image as a file onto FAT/exFAT does not create a bootable CP32 root.
Follow [SD preparation](docs/sd-root.md) when preparing a new card.

Writing a whole-card image replaces existing partitions and files; back up
anything needed first. This is a fresh image, not an in-place expansion.
The `apps` command updates executables but does not expand a filesystem.
Existing CP32 cards can keep their files and receive application updates using the updater below.
Build targets generate host files; they do not write a physical SD device.
Insert the card before boot. Without usable media the console remains available,
but filesystem operations fail. SD storage does not provide extra executable RAM
or swap.

### Update applications without removing the card

From `src/`:

```sh
make updater
make flash-updater
```

On the Cardputer, run `apps` and wait for `Apps update OK`. Matching executables
are skipped; changed files are written and verified. The update is not atomic:
if it fails, retain the log and inspect the error. After an I/O failure, reboot
before retrying; after a space error, free space first. `df` reports available
filesystem space. Do not reformat the card merely to update applications.

The optional `apps` updater also recreates a missing `/readme`. It preserves an
existing regular file, including custom contents, and reports it as unchanged.

Then restore normal firmware:

```sh
make
make flash
```

The SD applications remain updated. The normal build contains neither `apps`
nor the embedded updater payload. The normal SD heap reservation is 192 KiB;
the updater uses 160 KiB to accommodate its payload. RAM recovery uses 128 KiB.

## Start the shell

### Standalone

1. Disconnect USB and turn on the Cardputer.
2. **After power-on**, press and release **Go (G0)** at the top right.
3. Wait for `CP32 OS` and the `$` prompt, then use the Cardputer keyboard.

The kernel waits at startup for G0 or a USB serial reader. G0 selects standalone
operation and disables USB diagnostics for that boot. Holding G0 during power-on
selects download mode instead. G0 is not a general reset button for a running shell.

A filled square blinks every half-second at the current input position, follows
typing/backspace and disappears when input completes. It is a display overlay,
not part of the command text.

### USB console

For a power-on capture, start the project reader while USB is disconnected,
then connect the Cardputer. It preserves queued bytes and leaves DTR/RTS
alone. The log file must be new.

```sh
python3 tools/cardputer_console.py --wait --log cold-boot.log
```

Use `--follow --log resets.log` to keep one capture through multiple USB
disconnects and reconnects. Console status goes to stderr, and the log
contains only bytes received from the board. Ctrl+C ends the capture.

For an interactive session you can also use `screen`.

```sh
screen /dev/cu.usbmodem2101 115200
```

Opening the port starts the waiting kernel with diagnostics enabled. From image
208 onward, type shell commands and application input through either the USB
terminal or the Cardputer keyboard. Send a single LF or CR for Enter. The LCD
shows the prompt and local echo. USB reports accepted shell lines, application
output and diagnostics.

From a running standalone session, connecting USB and opening a serial reader
requests a full reset and reload. Some host drivers request data immediately
on connection; a power-only connection does not. Reopen the serial reader if
the device re-enumerates. Hardware reset and ROM flashing remain available.

## Shell commands

Paths are absolute or relative to the shell cwd. Bare `ls`, `cat` and `wc` are
builtins; use `run /boot/ls`, `run /boot/cat` and `run /boot/wc` for their standalone
applications. External bare names resolve under `/boot`; explicit paths are
used directly. Builtins take priority.

| Command | Description |
| --- | --- |
| `ls [path]` | List a directory; defaults to the current directory. |
| `pwd` | Show the current directory. |
| `cd [path]` | Change directory; no path selects `/`, and `cd -` returns to the previous directory. |
| `cat file` | Display one file as text. |
| `head [-N or -n N] file` | Show the first N lines; defaults to 10. N must be positive. |
| `tail [-n N or -c N] file` | Show the last N lines or bytes; defaults to 10 lines. |
| `wc [-lwc] file` | Count lines, words and bytes; flags select columns in that order. |
| `cmp file1 file2` | Report whether two files are identical. |
| `df` | Show free/total filesystem data space in KiB and free/total inodes. |
| `apps` | Updater firmware only: install/update six applications and restore a missing `/readme` on SD. |
| `stat path` | Show inode, size, links, owner IDs and access/modification/change times. |
| `rmdir path` | SD only: remove an empty directory and reclaim its inode/zones. Root, dot entries, the current directory and open handles are protected. |
| `mkdir path` | SD only: create a mode-0755 directory with `.`/`..`; parent must exist. No `-p`; remove empty directories with `rmdir`. |
| `create path [text]` | SD only: create a file in an existing directory, using an absolute or current-directory-relative path; final name 1–14 bytes, optional initial text 0–64 bytes. Existing names are rejected. |
| `cp source destination` | SD only: independent regular-file copy to a new path, using a 64-byte buffer; no overwrite. |
| `patch path offset text` | SD only: overwrite 1–64 bytes in an existing non-executable file, within current EOF, including sector/block boundaries. |
| `append path text` | SD only: append 1–64 bytes to a non-executable file, allocating zones as needed. |
| `truncate path length` | SD only: shrink a non-executable file to a decimal byte count, releasing unused zones. Zero empties the file. |
| `link existing newpath` | SD only: create a hard link in an existing parent directory sharing the source inode/data; the destination must be new. |
| `chmod mode path` | On writable SD, set rwx and optional set-user-ID or set-group-ID bits on a file or directory. |
| `mv oldpath newpath` or `rename oldpath newpath` | SD only: move files/directories to an explicit destination path; replace a file or an empty directory of the same type. Open replaced files remain usable until close. |
| `rm path` or `unlink path` | SD only: remove one regular-file name; the last link releases its inode and supported data/indirect zones. Open regular files survive until their last descriptor closes; directories are rejected. |
| `run path [arguments]` | Load an executable by absolute or current-directory-relative path; no PATH search. |
| `echo [arguments]` | Run `/boot/echo` through external-command lookup. Bare external names use `/boot`; names containing `/` use their explicit path. Builtins take priority. |
| `hello --t` | Run concurrent process, signal, orphan, I/O/exec and MM checks; USB details, five LCD progress dots and a final result. |
| `hello --fs-owner` | Check private cwd/umask, inherited descriptor offsets, child close and slot reuse. Included in `--t`. |
| `hello --line` | Read and echo a console line. |
| `hello --execenv` | Replace the running program with an explicit environment, then with an empty environment. |
| `hello --alarm`, `hello --brk` | Check timer-driven signal delivery and absolute heap growth, rollback and process isolation. |
| `hello --pause`, `hello --suspend` | Check signal-driven wakeup and nested temporary-mask restoration. |
| `hello --ids` | Print the real and effective user and group IDs of the running program (image 209 applications). |
| `hello --pid`, `hello --ppid`, `hello --env`, `hello --exit N` | Display identity/environment or exit with a supplied status. |
| `hello [arguments]` | Load `/boot/hello`, pass arguments and report its exit status. |
| `run /boot/ls [-ald] [path ...]` | Standalone listing: `-a` includes hidden entries, `-l` shows mode/links/UID/GID/bytes, `-d` shows directories themselves. Defaults to current directory. |
| `run /boot/wc [-lwc] < readme` | Run the standalone counter on redirected input. Without options prints lines, words, bytes. Accepts filenames too; multiple files include a total. |
| `run /boot/wc -c readme boot/readme` | Count both files and print their total. |
| `run /boot/cat readme boot/readme` | Copy file operands sequentially; `-` reads standard input. |
| `run /boot/cat < readme` | Feed a read-only file to application standard input. One trailing `< path` is supported; paths may be quoted. |
| `run /boot/cat` | Copy console input to output until Ctrl-D on an empty line. Use `run /boot/cat file ...` for file operands; `cat filename` remains the builtin. |
| `fsinfo` | Inspect the MINIX superblock and filesystem geometry. |
| `storage` or `ramdisk` | Show the selected storage backend and filesystem capacity. |
| `date [seconds]` | Read or set seconds since the Unix epoch (0–2147483647). |
| `touch path` | Create an empty file or update existing inode timestamps without truncation. |
| `sync` | Wait for root-device completion and check SD status; reports errors. |
| `disk` | SD: validate the superblock through read IPC without writing media. RAM recovery: exercise read/write and restore the tested sector. |
| `mm` | Check allocation/release through the memory service. |
| `ps` | List occupied task/process endpoints, PIDs, states, CPU tick counters and names. |
| `sys` | Query saved stack pointer and uptime through the system task. |
| `ipc` | Check TTY attributes through an IPC ioctl request. |
| `write` | Send a sample message through TTY output IPC. |
| `font` | Display sample letters and punctuation on the LCD. |

### Parsing and utility behavior

The shell accepts up to **63 characters per command** and eight application
arguments after the executable name. `hello`, `run` and direct external commands
support single/double quotes, empty quoted arguments and backslash escapes.
One trailing `< path` redirects application stdin; that path may be quoted.
Other builtins use their own parsing; filesystem mutation paths are whitespace
delimited. Variable expansion and multiline commands are unsupported.

```text
hello "one two" ""
echo one two
run /boot/ls -al /boot
run /boot/cat < readme
run /boot/wc -c readme boot/readme
```

- `echo` prints literal arguments with a newline; it has no `-n` option.
- `head`, `tail` and builtin `wc` operate on one regular file and accept `--`
  before a filename beginning with `-`. Tail has no follow mode; `+N` starts at
  line/byte N (one-based), while unsigned/negative counts select from the end.
- Standalone `cat`/`wc` accept multiple files and `-` for stdin. `wc` counts
  newlines, ASCII-whitespace-separated words and bytes, with totals for multiple
  operands. Standalone `ls` lists disk order, one entry per line, without sorting,
  recursion, date formatting or owner-name lookup.
- `create`, `append` and `patch` store literal text without an added newline.
  Their text limits are also constrained by the shell's command-line length.
- `mv` requires an explicit destination filename. Replacement requires matching types and an empty destination directory.
  Renaming to the same inode is a no-op; moving a directory into itself is rejected.
  Working directories follow successful moves.

## Application API

The application runtime in [src/apps/lib/io.h](src/apps/lib/io.h) exposes:

| Operations | Behavior |
| --- | --- |
| Open/create/read/write/seek/close | Read-only, write-only and read/write access; exclusive create, truncate and append flags; per-application errors and exit cleanup. |
| `pread`, `pwrite` | Explicit offsets without changing the shared position. CP32 pwrite uses its offset even with APPEND set. Reads may be short; pread transfers at most 64 bytes, and pwrite loops bounded chunks. |
| `ftruncate` | Shrink or extend with zero-filled sparse regions; preserve the descriptor offset. |
| `stat`, `fstat`, directory iteration | Inspect metadata and enumerate directories through owned handles. |
| `mkdir`, `rmdir`, `link`, `unlink` | Create directories/hard links and remove names. Empty-directory removal protects root, open directories and both clients' working directories. Unlinked regular files survive until final close. |
| `rename` | Replace files or empty directories, move directories across parents and preserve inode identity/cwd. Available through the current application ABI. |
| `rename_noreplace` | Rename/move regular files while retaining identity and open descriptors; no replacement of a different inode. |
| `chown` | Root may change owner and group. An owner may select their own effective group. Success clears both set-ID bits. |
| `reboot` | A process with effective UID zero may request a normal restart. FS synchronizes the volume and handles unlinked open files before the hardware reset. |
| Terminal `ioctl` | Read or immediately set termios, or read the console window size. The Cardputer reports 16 columns by 12 rows on its 240 × 135 display. Ordinary files return `ENOTTY`. |
| `chroot`, `chdir`, `getcwd` | Root may change the process filesystem root. Absolute paths begin there. Existing descriptors and the working directory survive. An outside working directory has no reportable absolute path. |
| `access(path, mode)` | Uses the caller’s real UID and GID for ancestor search and the final permission check. Root needs an execute bit on regular files. A write check on RAM recovery or write-locked SD returns `EROFS` after permissions pass. |
| `chmod`, `fchmod` | Root or the owner may set rwx and set-ID bits independently of umask. Descriptor changes also work after unlink and through read-only handles on writable media. |
| `dup`, `dup2`, `fcntl(F_DUPFD)` | Share open descriptions; choose an exact target or the lowest free slot above a minimum. File slots only; 0–2 remain reserved. |
| `fcntl` flags | Independent CLOEXEC flags and shared access/status flags. Duplication clears new CLOEXEC; dup2 to itself is a no-op. |
| `chdir`, `getcwd`, `umask` | Process-local state inherited from the shell. Application changes do not change shell state. |
| `fsinfo` | Allocation counts for the mounted filesystem without consuming a descriptor. `df` formats those counts. |
| `sync`, `fsync` | Check root-device completion/status; fsync accepts owned file/directory handles, including open-unlinked files. |
| `time`, `stime`, `utime` | Read/set wall time and set explicit or current inode times; clock changes require root, and explicit inode times require owner/root. |
| `getpgrp`, `setsid` | Read the inherited process group or create a group led by the caller; an existing group leader gets EPERM. Bootstrap launches inherit shell group1. No controlling-terminal management is provided. |
| `fork`, `wait`, `waitpid`, `yield` | MM-owned private-image fork, independently scheduled children, selective/group waits, WNOHANG and encoded exit/signal status. Exits retain zombie slots until wait; INIT adopts orphans. |
| `times` | Caller and child user/system CPU ticks and uptime at 60 Hz. |
| `kill` | PID, caller-group, negative-group and all-application selectors, with real/effective UID permission checks. Signal 0 probes live applications and retained exits. Kernel/services are excluded. |
| `getuid`, `geteuid`, `getgid`, `getegid` | Query the calling process’s real and effective credentials. |
| `setuid`, `setgid` | Set both real and effective IDs. Root can choose any 16-bit ID. An unprivileged process can select its current real user or group ID. |
| `alarm`, `brk` | Set or cancel a per-process SIGALRM deadline and set the absolute heap break. |
| `pause`, `sigsuspend` | Sleep until signal delivery, with optional atomic mask replacement and restoration. |
| `signal`, `signal_handler`, `sigprocmask`, `sigpending` | Default/ignore/function dispositions and blocked/pending sets for signals 1–15. Fork inherits handlers and masks, with no pending signals. Exec resets caught handlers and preserves ignored dispositions, masks and pending signals. |
| `execv`, `execve` | Stage and replace the current application, preserving PID, cwd, umask and non-CLOEXEC handles. Execve supplies the replacement environment. A successful exec applies the executable’s set-ID bits to effective credentials. Both calls preserve the original application on failure. |

Applications can use `cp32_sigemptyset`, `cp32_sigfillset`, `cp32_sigaddset`,
`cp32_sigdelset` and `cp32_sigismember` with a `cp32_sigset_t`. These functions
accept signal numbers 1–15. A full set includes SIGKILL, which the kernel
excludes when applying a process mask. These helpers remain covered by host regression tests.

`cp32_wait(&status)` blocks until any direct child can be collected and returns its PID. Pass a null pointer to discard the status. With no children it returns -1 and sets `cp32_errno` to ECHILD.

The current service ABI is **37**. Rebuild/update applications when the required ABI changes. Runtime names use the `cp32_` prefix;
failures are reported through application-local `cp32_errno`.

The runtime also provides console I/O, line reads, PID/parent queries, initial
environment access, exit, heap growth and malloc/free/calloc/realloc/trim.
Applications are fixed-layout Xtensa ELF programs, not arbitrary host binaries.
See [application execution and ABI](docs/application-execution.md) for contracts,
limits and implementation details.

## Filesystem behavior

### Filesystem synchronization

`sync` checks completion/status through the serialized storage task. Applications
use `cp32_sync()` and `cp32_fsync(fd)`; both return 0 or -1 with
`cp32_errno`. `fsync` accepts owned regular-file or directory descriptors,
including read-only, duplicated and unlinked-open files. It preserves offsets
and flags. Because all writes already complete synchronously, synchronization
checks the whole root device; there are no dirty FS cache blocks to flush.
A missing device or SD error is reported, and an earlier uncertain write remains
an error until reboot. RAM recovery has only an in-memory completion boundary.
This does not provide journaling, multi-write atomicity or guaranteed survival
of power loss inside the card.

### Time and file timestamps

`date [seconds]` reads or sets seconds since the Unix epoch (0–2147483647).
The application runtime exposes `cp32_time(&seconds)`, `cp32_stime(seconds)` and
`cp32_utime(path, times)`, returning 0 on success or -1 with `cp32_errno`.
A null `times` sets access/modification time to now; `struct cp32_utimbuf`
supplies explicit `actime` and `modtime`. Change time is always now. Root or
the inode owner may set explicit times; another user needs write permission
for current-time updates. Hard links share timestamps.

Creation initializes all three times. Regular-file reads, including nonzero
EOF requests, update `atime`. Writes, appends, patches and resizing update
`mtime`/`ctime` while preserving `atime`. Zero-byte reads/writes leave times
unchanged. These rules apply to shell operations and application descriptors,
including positional I/O and open-but-unlinked files. Loading executable data
also counts as reading. Times have one-second resolution; unchanged read times
avoid redundant SD writes. Directory enumeration also updates `atime`, including
EOF; pathname lookup and `stat` do not. Adding/removing/renaming names updates
the parent directories' `mtime`/`ctime`. Link-count changes, rename and
`chmod`/`fchmod` update the affected inode's `ctime`, including files still open
after unlink. Moving a directory across parents also updates its `mtime` because
its `..` entry changes. A same-inode rename remains a timestamp-preserving no-op.
RAM recovery does not write timestamps.

Timestamp I/O errors are reported. Failed file or directory read timestamp updates do not publish
staged output or advance the offset; mutation errors can follow partial disk
changes. Timestamp updates are synchronous, without journaling or rollback.
The clock setting is volatile, even though inode timestamps persist on SD.

## Debugging and validation

From `src/`:

```sh
make tests      # Host regression suite
make fsck       # Read-only check of the generated SD image
make size       # Section sizes
make headers    # Section addresses and flags
make segments   # ELF load segments
make sections   # Detailed section table
make nm         # Symbols sorted by address
make map        # Symbols sorted by size
make disasm     # Source-interleaved disassembly
```

Watch USB `[FEATURE …]` and `[TEST …]` markers to identify the flashed firmware.
Startup checks cover initialized memory, vectors and stack alignment; `[CORE …]`
markers report kernel consistency checks. IRQ diagnostics can interleave with
other serial text. Linker maps are under the selected build directory.

Host tests cover filesystem byte orders, bitmap limits, descriptor/process
lifetimes, IPC bounds and injected I/O failures. They do not replace hardware
validation. Keep the serial log and distinguish a successful build from a
successful on-device test.

### Check an offline filesystem image

`make fsck` in `src/` checks the generated SD image. Use
`make fsck FSCK_IMAGE=/absolute/path/card-copy.img` for an existing offline copy.
The read-only checker detects allocation, inode, directory and link-count
inconsistencies; it never repairs or modifies media. It supports CP32 MINIX V2,
both byte orders and direct/single/double-indirect mappings. This is a host tool;
no firmware flash is needed. See [checker usage and limits](docs/fsck.md).

### Current hardware acceptance

Image 207's updater completed two process-suite runs. Image 208 enabled direct
USB input and passed two consecutive runs on both updater and normal SD
firmware. Each run ended with `[TEST ALL PASS]` and `Hello exit=0`. After
each pair, `ps` showed INIT waiting and all application slots released. The
MM and disk requests returned 0 and `hello --line` echoed an edited line.
[Updater capture](docs/hardware/usb-tty-v208-updater.log) ·
[Normal capture](docs/hardware/usb-tty-v208-normal.log).

To repeat the checks, open the USB terminal, wait for `[TTY user-entry]`,
and send one command at a time. On the updater run `apps` and `sync` first.
Run `hello --t` twice, then `ps`, `mm`, `disk` and `hello --line`. For
the line test, send `abc`, Backspace, `d` and Enter. The USB output should
contain `abd` and exit 0. Check the LCD for five progress dots during the
suite and a blinking cursor while waiting for input. For cold acceptance,
power the board completely off, restart and run the suite as the first app.
[Hardware checklist](docs/hardware/pending-tests.md).

### Timestamp and restart check

Use an unused filename:

```text
date 1000
create u hi
stat u
date 2000
cat u
stat u
date 3000
append u x
stat u
sync
```

Creation sets all three times to at least 1000. Reading advances only `atime`
to at least 2000. Appending leaves `atime` unchanged, advances `mtime`/`ctime`
to at least 3000 and sets size to 3. Restart and run `stat u` **before** `cat u`:
timestamps should persist and contents should be `hix`. Reading after reboot
updates `atime` using the reset clock. Clean up with `rm u`, then `sync`.
This sequence passed on the 100 MiB volume in the linked hardware capture.

### Directory and metadata timestamp check

Use the current firmware and an unused directory name:

```text
date 1000
mkdir m
create m/a hi
date 2000
link m/a m/b
stat m
stat m/a
date 3000
chmod 600 m/a
stat m/a
date 4000
ls m
stat m
sync
```

After linking, the directory modification/change times and file change time
should be at least 2000; file access/modification times remain near creation.
After chmod, only the file change time advances to at least 3000. Listing the
directory advances its access time to at least 4000 without changing its
modification time. Restart and inspect `stat m` and `stat m/a` before listing
or reading: the stored values should persist. `cat m/b` should print `hi`.
Clean up with `rm m/a`, `rm m/b`, `rmdir m`, then `sync`.

Host tests additionally cover same/cross-directory rename, replacement of open
files, directory moves, rmdir, descriptor chmod after unlink, failed directory
reads with unchanged output/offset, and both disk byte orders. Hardware
coverage beyond the linked shell sequence remains pending.

### Reading process diagnostics

`ps` prints `EP PID ST U/S NAME`. Negative endpoints are kernel tasks; PID 0
identifies boot/kernel roles without a user PID. States include `RUN`, `RDY`,
IPC-blocked `SND`/`RCV`/`SR`, unmapped `MAP`, stopped `STP` and other blocked
`BLK`. Rows are copied individually under the scheduler lock, so they need not
represent one instant. Reserved boot placeholders may appear.

U/S counters are sampled CPU ticks at 60 Hz, not elapsed seconds or percentages.
Task time may also be billed as system time to a process; a short program can
finish between samples and record zero. `children U/S` retains accumulated
child/descendant usage. Application rows should disappear after foreground exit.
The shell cannot run `ps` concurrently with its foreground application.

## Source and further documentation

| Path | Contents |
| --- | --- |
| `src/kernel/` | Boot, scheduling, IPC, services, shell, keyboard, display and storage drivers. |
| `src/fs/`, `src/mm/` | Filesystem and memory/image-loading services. |
| `src/apps/`, `src/lib/`, `src/include/` | Applications, runtime support and compatibility headers. |
| `src/Makefile` | Cross-build, images, tests, flashing and ELF inspection. |
| `tests/`, `tools/` | Host tests, filesystem/image generation and layout checks. |
| `minix-2.0.0/` | Reference source for the port. |
| `docs/` | Architecture notes, storage/application details and hardware captures. |

- [Development plan](plan.md) and [issues / bring-up history](issues.md).
- [MINIX comparison review](minix.port-status.md) — a dated review, not the live feature list.
- [SD filesystem guide](docs/sd-root.md).
- [Application execution and ABI](docs/application-execution.md).
- [Hardware logs](docs/hardware/).
