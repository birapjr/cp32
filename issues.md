# SYSTIMER first-interrupt investigation

## Image 30 — 2026-09-17

Build identity: `[FEATURE SYSTIMER-IRQ 30]1`, `[TEST SYSTIMER-IRQ 30]`.
Hardware logs received on 2026-09-18 prove two consecutive timer deliveries
and successful rearming for image 30, followed by a crash after FS entry
(see image 31 below). Image 29's shell remained usable, but USB IRQ output
stopped after count 1. The local `ipc` result is a bring-up fallback, not proof
of TTY message delivery.

Build validation: all 11 host test scripts pass, including a stateful
SYSTIMER MMIO model and seven assembly register-flow scenarios. A clean
Xtensa build and image-layout check pass without compiler warnings. Section
and load-segment inspection confirms `_iram_end=0x40374264` is below the
low-IRAM limit `0x40378000`, `_iram_ext_end=0x4037FF14` is below `0x403E0000`,
and `_stack_top=0x3FCCCD50` is below `0x3FD00000`. These are build results,
not hardware results.

MINIX reference: `minix-2.0.0/src/kernel/clock.c:clock_handler()` acknowledges
the device, accounts ticks, and defers task work through `interrupt(CLOCK)`.
CP32 must preserve that division while replacing the PIT/PIC and x86 return
mechanism with SYSTIMER and Xtensa level-1 exception entry/return.

Corrections in this image:

- Read the CPU pending bitmap before a registered device handler clears its
  level source. Removed unconditional TARGET0 clear/accounting from generic
  level-1 assembly. Only the timer handler increments the timer IRQ counter.
- Restore every general register from the selected frame and write named PS
  before `rfe`. SR192 is DEPC, not an EPS1 register, and `rfi 1` is undefined.
  Keep EXCM set through the final restore so a fresh descriptor cannot allow
  an interrupt partway through its register loads.
- Clear stale UNIT0 VALUE_VALID when requesting UPDATE; use coherent
  low/high/low reads when task and ISR can both request snapshots. Share the
  one-shot rearm helper across boot, CLOCK init and IRQ handling. Correct the
  unused periodic-field mask to the documented 26 bits.

The existing TARGET0 offsets, work-enable bit 24, comparator-load strobe and
disable/load/enable ordering match the ESP32-S3 documentation. The previous
boot value `raw=0` was sampled before interrupts started; it did not establish
that no later raw event was generated.

Primary references:

- [ESP32-S3 technical reference manual](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf), System Timer register descriptions.
- [Espressif SYSTIMER registers](https://github.com/espressif/esp-idf/blob/v5.5.3/components/soc/esp32s3/register/soc/systimer_reg.h) and [counter/alarm implementation](https://github.com/espressif/esp-idf/blob/v5.5.3/components/hal/systimer_hal.c). These describe direct-register semantics; CP32 still uses its own bare-metal implementation.
- [Cadence Xtensa ISA reference](https://login.cadence.com/content/dam/cadence-www/global/en_US/documents/tools/silicon-solutions/compute-ip/isa-summary.pdf), RFE/RFI and special-register tables; [Espressif exception vectors](https://github.com/espressif/esp-idf/blob/v5.5.3/components/xtensa/xtensa_vectors.S).

Hardware acceptance:

1. Confirm both image-30 identity markers.
2. Observe `[SYSTIMER V30 n=1 before ...]`, `n=2`, `n=500`, `n=1000` and
   continued `[IRQ count=...]` output. Two IRQs alone do not prove sustained
   operation.
3. For each capture, compare the 52-bit `now` and actual `target` (high:low)
   before/after with the programmed `deadline`. The load crosses clock
   domains, so an immediate actual-target read may lag. CONF bit 24 must be
   enabled after rearm, peripheral `ena` bit 0 and CPU `ien` bit 2 enabled.
   RAW/ST should clear after acknowledgement; a later event may already be
   pending if serial output takes longer than a tick.
4. `ps` is the live handler status; EXCM there is expected. `psout` is the
   effective selected status after RFE: EXCM clear and INTLEVEL zero for the
   current task descriptors. `frame=1` checks frame/owner consistency.
5. Exercise `ls` and keyboard input while counts continue. Keep the existing
   `ipc` fallback separate from future real-IPC acceptance.

Remaining limitations: hardware timing and full task resumption are unproven;
the process frame does not yet preserve SAR/loop/coprocessor state, and nested
interrupt ownership needs separate validation. Do not activate real blocking
TTY/CLOCK/MM paths based only on a host-test pass.

## Image 31 — FS ownership repair, 2026-09-18

The user supplied two image-30 hardware logs. Both reach `[TTY user-entry]`
after successful timer samples 1 and 2, then halt:

```text
First log: EXCCAUSE=0x00000002 EXCVADDR=0x3FCD6D40 EPC1=0x3FCD6D40 PS=0x00000110
Next log:  EXCCAUSE=0x00000014 EXCVADDR=0x00000000 EPC1=0x00000001 PS=0x00000110
```

FS starts with SP `0x3FCD6D50`; the compiled console prologue subtracts 16,
making the first fault address its frame pointer. The differing invalid PCs
are consistent with corrupted execution state, but the log alone does not
identify the exact instruction that first corrupts it.

A concrete source defect was reproduced: `kernel_idle_loop()` is also the
entry for runnable LOW_USER, yet it directly restored a remembered FS frame
without changing `proc_ptr/current_proc`. The subsequent IRQ could save FS
registers under another task's identity. A second direct FS restore in C
`switch_to()` could abandon an uncaptured outgoing C frame.

Image 31 removes those two direct transfers. The idle loop stays on its
current stack and ordinary C scheduling only publishes selection; the
IRQ/syscall epilogue performs the physical restore. This follows MINIX
`mpx386.s:save/_restart`'s separation between capturing outgoing execution,
choosing a process, and restoring it at the return boundary. This change
does not complete the still-gated task-context IPC suspension contract.

`tests/test_idle_handoff.py` extracts and compiles the actual production C
function bodies with a modeled context-transfer boundary. The original code
fails for LOW_USER and IDLE (restore owner differs from FS) and for the C
selection path (unexpected direct restore). The fix passes five cases,
including FS suspended inside a nested call. All 12 host scripts and a clean
Xtensa build pass. ELF limits: low IRAM ends at `0x40374268`, extended IRAM at
`0x4037FFAC`, stack at `0x3FCCCE20`; image layout passes.

Identity: `[FEATURE SYSTIMER-IRQ 31]1`, `[TEST SYSTIMER-IRQ 31]`.
The first two FS IRQ returns emit `[CTX V31 FS-RETURN ...]` with PC, SP,
return register a0, frame pointer a15 and ownership validation. Timer
diagnostics retain their sample rate under the V31 label.

Hardware result: the user manually flashed image 31 and supplied
`docs/hardware/systimer-v31.log`. The reported crash does not recur in this
capture. Timer counts reach 500, 1000 and 1500; sampled rearming clears RAW/ST,
CPU INTENABLE remains `0x00000004`, and return checks report `frame=1`.
FS enters at tick 5 and resumes at tick 11 with PC `0x4037D285`, SP/a15
`0x3FCD6DF0`, and code return address a0 `0x4037D241`.

Keyboard characters form the `ipc` command while the timer continues. The
queued marker and result `0` appear, with an idle heartbeat interleaved inside
the result line. That result is still the local fallback, not real TTY IPC.
No `ls` run or extended stress result is present. This validates the bounded
crash-fix/timer acceptance run; special-register preservation and blocking
task IPC remain separate work. No automatic flashing was performed.

## Image 32 — integer special-register preservation

MINIX restores each selected process's execution state at restart. On Xtensa,
general registers alone omit SAR (used by variable shifts) and LBEG/LEND/
LCOUNT (hardware loops). C interrupt dispatch can overwrite these registers
while the interrupted process still needs their previous values.

The process and syscall frames now append these four registers at offsets
76/80/84/88 (92 bytes total). IRQ temporary frames use offsets 64..79 without
changing their 80-byte stack allocation. Entry captures the values before C;
the return epilogue restores the selected values while EXCM is still set.
Fresh descriptors zero the new state and C frame-copy paths preserve it.
This follows the SAR/loop save and restore pattern in Espressif's local
ESP-IDF v5.5.3 `components/xtensa/xtensa_context.S`; CP32 remains bare-metal.

All 12 host scripts pass. The assembly interpreter tests distinct outgoing
and selected special-register values, C clobbering, gate-off return, syscall
return, and zero-initialized entry. Layout assertions, clean Xtensa build,
and ELF/image layout checks pass. This is build/contract validation only.

Manual hardware image: `[FEATURE CONTEXT-SPECIAL 32]1` and
`[TEST CONTEXT-SPECIAL 32]`. Check continued FS resumption, keyboard/shell
operation and IRQs through 1500; V32 FS-return records include SAR/LCOUNT.
The subsequent hardware result is recorded below; no automatic flash was performed. Floating-
point/MAC/other extension state and real blocking task IPC remain unvalidated.


Image-32 hardware result: the manually flashed image ran through IRQ 1500
without an exception in `docs/hardware/context-special-v32.log`. FS return
at tick 11 reports SAR `0x15`, LCOUNT `0`, and `frame=1`; timer samples clear
RAW/ST after rearm and retain CPU INTENABLE `0x4`. Keyboard input forms
`ipc` and the existing fallback returns `0`. Idle heartbeats split the result
line; this is interleaved diagnostic output, not proof of a real IPC reply.
The capture passes the bounded regression check, but does not exercise an
active nonzero loop count or establish exhaustive special-register coverage.
Next work is the real TTY IPC suspension/request/reply path.


## Image 33 — first real TTY IPC exchange confirmed on hardware

The former `ipc` success came from shared-slot shell/clock fallbacks. Those
fallbacks are removed. `_send`, `_receive` and `_sendrec` now use SYSCALL and
resume through a saved task frame. The queued BOTH bug is fixed: accepting a
request clears SENDING only; the client remains RECEIVING until the reply.
TTY receives and handles DEV_IOCTL/TCGETS and replies through actual IPC.
The shell checks reply source, type and process before printing status.
CLOCK/SYS remain stopped; MM remains cooperative pending separate activation.

Markers: `[FEATURE TTY-IPC 33]1`, `[TEST TTY-IPC 33]`, first/per-5000-operation
`[IPC V33 op=... n=... owner=... blocked=... next=... frame=...]`, and
`[TTY IPC V33 reply-result=0]` on successful shell exchanges.

All 13 host test scripts pass, including production IPC/scheduler tests for
both message arrival orders and assembly SYSCALL immediate/blocked returns.
Clean build and image layout pass; ELF `_iram_end=0x4037432C`,
`_iram_ext_end=0x40380390`, `_stack_top=0x3FCCD500`.
The user manually flashed image 33. `docs/hardware/tty-ipc-v33.log` confirms
one real exchange: TTY RECEIVE blocks, FS BOTH blocks, TTY SEND replies, and
the resumed shell reports 0. Heartbeats split the result line; it is not
a crash. IPC return frames pass, and IRQs continue through 500 and 1000
without an exception. Repeated `ipc`, post-reply keyboard/`ls`, and IRQ 1500
remain pending before CLOCK/MM activation.
This validates the first task request/reply path, not full terminal input IPC,
CLOCK/MM service activation, nested interrupts or optional extension context.


## CLOCK wake starvation — image 34 observed, image 35 fix pending hardware

`docs/hardware/clock-ipc-v34.log` shows CLOCK entering and its blocked frame
waking, but clock-msgs remains zero through IRQ 1000. A real TTY exchange
still returns 0 and the capture contains no exception. CLOCK activation
therefore failed its progress check despite continued timer delivery.

The legacy scheduler's fixed nine rotations to prefer TTY can continually
select the same tail when TTY sleeps and five tasks are runnable. A test of
production pick_proc/sched reproduced starvation of CLOCK (-3). Image 35
removes the preference and restores FIFO within each queue class.

This includes image 34's real CLOCK receive/dispatch loop, saved-frame
completion for HARD_INT, single boot-time SYSTIMER initialization, correct
CPU line 2 at stop, and task-safe quantum accounting. MM remains cooperative;
SYS remains stopped. IRQ/RFE retains ownership of context selection.

Markers: `[FEATURE CLOCK-FAIR 35]1`, `[TEST CLOCK-FAIR 35]`,
`[CLOCK V35 received=... owner=4294967293 resumed=1]`, periodic IRQ
`clock-msgs=...`, and `[TTY IPC V35 reply-result=0]`.
All 14 test scripts, clean build and ELF/image layout checks pass.
Symbols: `_iram_end=0x403741C0`, `_iram_ext_end=0x4038056C`,
`_stack_top=0x3FCCD770`. Hardware validation remains pending; user flashes
manually and captures increasing clock-msgs, IRQ 1500 and repeated IPC/ls.


## Image 35 hardware result — CLOCK starvation fix confirmed

Evidence: `docs/hardware/clock-fair-v35.log`. CLOCK receives HARD_INT from
HARDWARE at ticks 15 and 32 with resumed=1. Its dispatch count advances to
57 at IRQ 500 and 115 at IRQ 1000. One real TTY IPC exchange returns 0;
heartbeats continue through tick 1106 with no exception. The split reply
line is diagnostic interleaving. This confirms the scheduler fix restores
CLOCK progress. Repeated ipc, ls and IRQ 1500 are not present in this capture.
Next implementation work is separate MM receive/request/reply activation;
SYS remains stopped.


## MM activation — image 36 built, hardware confirmation pending

MM's old cooperative loop never reached receive and its descriptor had no
usable map for its stack message buffer. Image 36 enables receive/handle/reply
and supplies the same flat SRAM map used by the bring-up FS client. This is
the existing small allocate/release service, not a complete MINIX MM server.
Shell `mm` performs two real SENDREC calls to allocate one click and release
it, checking MM source and status. SYS remains stopped; CLOCK and TTY stay live.

Markers: `[FEATURE MM-IPC 36]1`, `[TEST MM-IPC 36]`,
`[MM V36 received=... op=... source=... resumed=1]` and
`[MM IPC V36 alloc-release-result=0]`.
All 15 test scripts pass, including 200 production MM service cycles,
allocator ownership/error/coalescing checks, stack mapping, and server-queue
IPC suspension/resumption. Clean build and ELF/image checks pass without
warnings: `_iram_end=0x403741C4`, `_iram_ext_end=0x403807E0`,
`_stack_top=0x3FCCDA90`.
User flashes manually; repeated mm/ipc/ls and increasing CLOCK messages through
IRQ 1500 remain to be verified. Host checks do not certify hardware behavior.


## Image 36 hardware pass; image 37 quieter heartbeat

`docs/hardware/mm-ipc-v36.log` confirms four successful MM allocate/release
exchanges with resumed=1, ls capacity 65536/formatted=0, and a later TTY reply
of 0. CLOCK dispatch reaches 1175 messages at IRQ 10000; no exception appears
through the last heartbeat at tick 10193. Shell rendering is slow and its
USB lines interleave with diagnostics; responsiveness remains a separate issue.

At the user's request, image 37 changes the shared idle heartbeat interval
from 20 to 400 loop iterations (20 times less frequent, roughly 30 seconds
at the observed rate). Markers: `[FEATURE QUIET-HEARTBEAT 37]1` and
`[TEST QUIET-HEARTBEAT 37]`. Other diagnostic sampling rates are unchanged.
Clean build, all 15 existing host test scripts and image layout pass; the
new heartbeat cadence awaits manual hardware validation.


## Images 37/38 — quieter runtime diagnostics

Image-37 evidence in `docs/hardware/quiet-heartbeat-v37.log` confirms the
heartbeat spacing (ticks 1698 and 3368), successful MM/TTY IPC, and CLOCK
progress to 411 messages at IRQ 3500 without an exception.

Image 38 reduces recurring SYSTIMER, IRQ status and RFE trace intervals from
500 to 5000, keeping initial startup samples. Heartbeat and IPC sampling
intervals are unchanged. Markers: `[FEATURE QUIET-SYSTIMER 38]1` and
`[TEST QUIET-SYSTIMER 38]`. All 15 existing host scripts, clean build and
ELF/image layout pass; manual hardware verification of the cadence is pending.


## SYS task activation — image 39 pending hardware

Image-38 evidence (`docs/hardware/quiet-systimer-v38.log`) confirms MM/TTY
success, ls completion, CLOCK count 587 at IRQ 5000 and quieter diagnostics
without an exception. Image 39 enables the SYS descriptor and its real
receive/dispatch/reply loop. Shell sys queries its saved SP and uptime via
SYS_GETSP/SYS_TIMES. Those handlers reject free process slots; time sampling
preserves the interrupt mask. Receive/send failures are now explicit panics.

Markers: `[FEATURE SYS-IPC 39]1`, `[TEST SYS-IPC 39]`,
`[SYS V39 received=... resumed=1]`, `[SYS IPC V39 result=0 uptime=...]`.
All 16 host test scripts, clean build and ELF/image checks pass, with
`_iram_end=0x403741B4`, `_iram_ext_end=0x40380AC8`, `_stack_top=0x3FCCDE30`.
Hardware confirmation awaits manual flashing, repeated sys queries and
mm/ipc/ls with continued CLOCK progress. Other existing SYS handlers and
full CPU-accounting correctness remain unvalidated.


## SYS hardware pass; console latency fix in image 40

`docs/hardware/sys-ipc-v39.log` confirms four SYS replies with increasing
uptime (255/614/966/1495), MM/TTY success and CLOCK count 1175 at IRQ 10000.
No exception appears through heartbeat tick 11732. ls completes slowly,
with thousands of ticks between lines.

Image 40 fixes the unused/broken LCD batch path: scrolling marks a pending
repaint, nested writes coalesce to one outer-command redraw, and the final
cursor is preserved. Bottom-row wrapping now scrolls the text buffer instead
of clamping/overwriting; spaces erase old glyphs. SPI transport is unchanged.
Markers: `[FEATURE CONSOLE-BATCH 40]1`, `[TEST CONSOLE-BATCH 40]`.
All 17 host scripts and the clean ELF/image build pass. Pixel-model testing
shows identical final batched/unbatched output with 7 scroll redraws reduced
to 1. Symbols: `_iram_end=0x40374224`, `_iram_ext_end=0x40380AD0`,
`_stack_top=0x3FCCDE50`. Manual LCD appearance/performance validation remains
pending; test full-screen ls followed by sys/mm/ipc and CLOCK progress.


## Scroll black-pass delay — image 41 removes it in software

User confirms image 40's one-pass scrolling but reports slow full-screen
black cleanup. `docs/hardware/console-batch-v40.log` confirms repeated ls,
successful MM/SYS/TTY and CLOCK progress at IRQ 5000 without an exception.
Image 41 adds a 192-byte painted-character shadow and updates only changed
opaque cells, including spaces, at batch flush. Scrolling no longer issues a
full-screen clear. Explicit/boot clear remains and resets both text shadows.
Markers: `[FEATURE LCD-CELLS 41]1`, `[TEST LCD-CELLS 41]`.
All 17 host scripts and clean ELF/image checks pass; pixel-model tests verify
zero scroll clears and equality to a complete reference rasterization.
`_iram_end=0x40374264`, `_iram_ext_end=0x40380AD0`, `_stack_top=0x3FCCDF00`.
Manual display verification remains pending; software SPI still limits pixel
transfer speed. No claim of a hardware single-command fill is made.


## Hyphen appearance unresolved — image 43 adds direct comparison

User accepted image-41 scrolling but reports '-' still incorrect on image 42.
The pasted image-42 log shows SYS/MM/TTY success and ls, with no hyphen input
trace; it cannot establish the visual cause. Image 43 centers the hyphen,
adds explicit underscore/slash/colon glyphs, and introduces shell font with
labelled '- _ / =' samples. Slash previously used a placeholder even in the
MM alloc/release message; this may be a separate observed symbol issue.

Markers: `[FEATURE LCD-PUNCT 43]1`, `[TEST LCD-PUNCT 43]`.
All 17 host scripts and clean build/image checks pass. Pixel tests verify
hyphen/underscore/slash shapes; the real keyboard decoder emits '-' or '_'
according to Shift state. Keyboard arrays now accommodate their terminators.
`_iram_end=0x403742F8`, `_iram_ext_end=0x40380B18`, `_stack_top=0x3FCCDF90`.
Hardware punctuation correctness remains pending. Run font and compare with
typed punctuation; an LCD photo and USB code would distinguish any remaining
rendering issue from an input mismatch. No automatic flashing performed.


## Punctuation confirmed; image 44 adds real DEV_WRITE

User confirms image-43 characters are correct; saved evidence is
`docs/hardware/lcd-punct-v43.log`. TTY output was still a no-op backend despite
working ioctl IPC. Image 44 connects console DEV_WRITE to mapped, bounded
buffer copies, existing termios output processing, batched LCD output and a
real consumed-byte reply. Shell write exercises it with 18 input bytes.
Markers: `[FEATURE TTY-WRITE 44]1`, `[TEST TTY-WRITE 44]`,
`[TTY WRITE V44 result=18 expected=18]`. All 18 host scripts and clean
ELF/image checks pass; hardware confirmation is pending. Symbols:
`_iram_end=0x40374310`, `_iram_ext_end=0x40380DD0`, `_stack_top=0x3FCCE280`.
Device input, full shell TTY routing and complete terminal control sequences
remain incomplete. LCD batch flush may occur after the byte-count reply when
the shell owns an outer command batch. No automatic flashing performed.

## TTY input duplicate copies — image 45, build-tested

The previous in_transfer directly wrote each input byte, advanced the virtual
address and count, then copied the same bytes again via the legacy 64-byte
buffer. Even a one-byte request could write a second byte beyond its requested
range and report twice the consumed count. It also bypassed canonical semantics
for FS and wrote an unrelated shell-global byte.

Image `[FEATURE TTY-READ-COPY 45]1` / `[TEST TTY-READ-COPY 45]` restores the
MINIX buffered accounting contract with CP32 numap translation: each byte is
copied and counted once, and invalid destinations fail before queue removal.
Canonical and EOF behavior now applies to FS as to other clients. Existing
shell input uses its separate direct reader, so device-backed input remains
unfinished. In particular, its raw keyboard queue does not produce the full
IN_EOT/IN_EOF line-discipline representation; connect in_process and task-owned
wakeups before enabling DEV_READ for the shell.

All 19 host scripts and clean Xtensa ELF/bin build pass. New tests execute the
production transfer with nonidentity mapping and destination guards, covering
chunk boundaries, ring wrap, canonical/EOF, partial reads and mapping failure.
Sections/segments and image layout pass: `_iram_end=0x40374310`,
`_iram_ext_end=0x40380DD4`, `_stack_top=0x3FCCE270`.
Hardware status: pending; no automatic flash or serial-console result.
Manual regression should exercise write (18-byte reply and LCD text),
sys/mm/ipc/ls and continued CLOCK progress. That regression alone will not
validate the repaired input path until a real DEV_READ backend is connected.


## Image 45 hardware regression — LCD and TTY write confirmed

Evidence: `docs/hardware/tty-read-copy-v45.log`; the user confirms everything
appears as expected on the LCD. Both `[FEATURE TTY-READ-COPY 45]1` and
`[TEST TTY-READ-COPY 45]` identify the image. Unchanged subsystem diagnostics
retain V44 labels; these do not identify a different flashed image.

[x] One real TTY DEV_WRITE exchange reports `result=18 expected=18` and the
user confirms correct LCD output. This validates the first hardware write
exchange for the backend introduced in image 44, running in image 45.

[x] Subsequent MM allocate/release returns 0, SYS returns 0 with uptime 1461,
TTY ioctl IPC returns 0, and ls prints capacity 65536/formatted=0. CLOCK
receives its initial two HARD_INT messages at ticks 14 and 33; kernel
heartbeats advance through ticks 1596 and 3266. No exception appears in the
capture, and initial selected-frame checks report frame=1.

Remaining: the capture has one write, not repeated-write stress, and ends
before the IRQ-5000 sample, so it does not show a later CLOCK message count.
The shell still reads through its direct helper; this regression does not
exercise the repaired DEV_READ transfer on hardware. Connect line-discipline
input, TTY wakeups and SUSPEND/REVIVE handling before claiming that feature
complete. No code or image change was made when recording this evidence.

## Image 46 — device-backed TTY input, awaiting hardware

`[FEATURE TTY-READ 46]1` and `[TEST TTY-READ 46]` identify the new image.
The shell now sends DEV_READ, accepts an immediate reply or waits for REVIVE
after SUSPEND, and validates reply source/type/process/count. TTY polls at most
eight controller events per device-read callback and feeds in_process; timer
interrupts only flag the line and post a coalesced TTY notification after init.
No I2C or LCD operation was added to the ISR.

Two source issues had to be resolved to activate this path: positional c_cc
defaults used MINIX's old indexes rather than CP32's header indexes, and
independent TTY echo could preempt a direct shell LCD transfer. Defaults now
use named indexes. All shell output uses DEV_WRITE, buffered into bounded
command batches, so TTY owns runtime LCD transactions and echo. The existing
boot display setup runs before task handoff. LCD backspace now crosses wrapped
rows, allowing MINIX BS-space-BS erase to update the preceding row.

All 20 host scripts pass, including production canonical/raw input, echo,
Ctrl-U/Ctrl-D, immediate/suspended replies, malformed/failed I/O, output bounds,
and IPC REVIVE arriving before or after the client starts RECEIVE. A pending
TTY poll does not complete a blocked SEND in the IPC tests. Clean build,
ELF/image layout and section/segment checks pass without compiler warnings:
`_iram_end=0x40374334`, `_iram_ext_end=0x40380E50`, `_stack_top=0x3FCCE420`.

Hardware status: pending. Test lx, Backspace, s, Enter first; expect ls and
`[TTY READ V46 reply=3 n=1]`. Then exercise wrapped erase, Ctrl-U, empty Ctrl-D,
repeated write/sys/mm/ipc/ls, typing during output, and continued CLOCK messages
through IRQ 5000. Unchanged subsystem markers still say V44; the feature/test
markers identify image 46. No automatic flash was performed.

This build changes scheduling load by waking TTY periodically and moves the
interactive shell onto suspended reads. Host passes cannot certify silicon
timing, keyboard FIFO behavior or long-duration progress. Raw/timed terminal
modes and full cancellation/signal behavior remain unvalidated on hardware.

## Image 46 latency regression — image 47 removes idle-task contention

The user's image-46 capture (excerpts in `docs/hardware/tty-read-v46.log`)
confirms working Backspace, a 3-byte TTY read, successful MM/SYS/TTY requests,
ls and CLOCK count 673 at IRQ 5000. Display writes are reported very slow.
The write command spans heartbeats at 7081 and 8285 before returning 18 bytes:
at least 1204 ticks occur inside that observed interval; the full latency is
not timestamped. No exception appears in the supplied capture.

Boot made four placeholder task slots and LOW_USER runnable despite assigning
them the idle loop. The class-rotating scheduler gives TTY only a fraction of
the task-class share, whereas FS previously rendered from the server class.
The IRQ-5000 sample selects -8, one of those placeholders. A production
scheduler model reproduces 100/1200 TTY selections with the old workload and
600/1200 when placeholders are stopped, with CLOCK continuously runnable.

Image 47 uses P_STOP for those reserved boot descriptors. Their frames/maps
remain initialized, the implemented services remain runnable, and IDLE is the
fallback when there is no useful work. IRQ/frame handling, class fairness,
TTY polling and software SPI are unchanged. There are no new hardware-register
assumptions in this fix.

Identity: `[FEATURE TTY-LATENCY 47]1`, `[TEST TTY-LATENCY 47]`.
`[TTY WRITE V47 bytes=... ticks=...]` reports task-side rendering elapsed ticks
for the first eight writes and every 500th, including descheduling and excluding
request queue wait. All 20 host scripts, clean Xtensa build and ELF/image checks
pass: `_iram_end=0x4037433C`, `_iram_ext_end=0x40380F70`,
`_stack_top=0x3FCCE570`. Hardware latency remains unverified; no flash performed.

Next capture: repeated write/ls, typing and Backspace, timing markers, service
queries and IRQ 5000 with advancing clock-msgs. Idle heartbeats are no longer
expected alongside every busy write. The scheduler model cannot establish the
actual speedup or prove that all remaining display latency is resolved.

## Image 47 faster; image 48 coalesces the double scroll repaint

User confirms improved speed on image 47 but reports two screen cycles for a
scroll. Excerpts in `docs/hardware/tty-latency-v47.log` show successful MM/SYS/
TTY/ls/write, and later write timings of 205–211 ticks. The separate prompt
costs one tick. The capture has no exception, but no IRQ-5000 sample either.

Two source behaviors caused avoidable transfer work: Enter echo immediately
painted its scroll before the command response, and begin-batch did not defer
ordinary glyphs until a later scroll occurred. Thus even a batched write could
paint characters that would subsequently move or leave the visible screen.

Image 48 computes the whole batch's text/cursor layout in memory, including
all required scrolling, and then paints final changed cells once. Enter echo
keeps its logical newline pending for the next output/character echo; starting
a batch preserves pending layout. No open batch spans IPC, and normal writes
still flush at completion. Explicit clear discards pending repaint state.
The tradeoff is deliberate: Enter alone does not visually scroll until the
next output or ordinary echo. The shell always writes a response or prompt.

Identity: `[FEATURE LCD-SCROLL 48]1`, `[TEST LCD-SCROLL 48]` and write timing
`[TTY WRITE V48 bytes=... ticks=...]`. All 20 scripts, clean Xtensa build,
image-layout and section/segment checks pass without warnings. Pixel tests
establish final-image equivalence and at most one paint per changed cell,
including nested batches and more than a screen of output. One modeled
Enter-plus-command workload drops from 344 to 178 cell writes. Symbols:
`_iram_end=0x40374354`, `_iram_ext_end=0x40380F78`, `_stack_top=0x3FCCE570`.

Hardware status: pending; no flash performed. Repeat commands on a full LCD,
check one visible scroll pass, wrapped erase and prompt placement, and capture
timings with continued CLOCK progress. Timing now includes the deferred Enter
scroll inside the next write; compare complete interaction time, not just a
single V47/V48 write marker. Software SPI transport remains unchanged.

## Image 48 scrolling accepted; image 49 adds MEM device IPC

The user confirms image-48 scrolling looks correct. Evidence excerpts in
`docs/hardware/lcd-scroll-v48.log` include repeated ls, MM/SYS/TTY success,
an 18-byte write and heartbeat tick 1928. No exception appears in the supplied
capture. That bounded acceptance does not include IRQ 5000 or full terminal
mode validation.

The next missing storage prerequisite was a device message service: the RAM
disk previously had only directly callable helpers. Image 49 adds memory.c's
MEM task using the existing MINIX RAM_DEV/DEV_READ/DEV_WRITE/TASK_REPLY ABI.
Only FS requests are serviced. Buffer mapping precedes data mutation, transfers
use 64-byte chunks, and EOF yields zero/short counts. Unknown minors and
unsupported operations are rejected; raw memory devices are not exposed.
MEM retains its existing mapped descriptor/stack and now blocks on RECEIVE
instead of remaining stopped. Other placeholder tasks remain stopped.

The disk command exercises five real exchanges while preserving the last
sector on success. It attempts restoration after test-I/O failure and reports
any restoration/verification failure. No format/reset is added to startup.
This command is a device check, not file I/O, and must be revisited once a
filesystem owns that sector. The ABI and limitations are in docs/ramdisk-ipc.md.

Markers: `[FEATURE RAM-IPC 49]1`, `[TEST RAM-IPC 49]`, normal-path
`[RAM V49 op=... result=... n=...]`, and `[RAM IPC V49 result=0]` on successful
shell completion. All 21 host scripts, clean Xtensa build and ELF/image checks
pass. Tests include the real backend, translated buffer bounds, 1 KiB blocks,
EOF, caller/operation checks, reply field aliases, transport errors, 100
checksum-preserving diagnostic cycles and injected partial-write/restore
failures. Existing production scheduler/IPC tests include MEM exchanges.
`_iram_end=0x40374368`, `_iram_ext_end=0x403814AC`, `_stack_top=0x3FCCEF10`.

Hardware remains pending; no flash performed. Run disk repeatedly and confirm
zero status, then check write/ls/mm/sys/ipc, LCD scrolling and CLOCK progress
through IRQ 5000. Filesystem structures, vectored block I/O and actual FS/user
services remain incomplete. The existing CP32 format marker is not a MINIX
filesystem and ls remains diagnostic output.

## Image 49 bounded stability result; image 50 superblock recognition

The supplied image-49 capture shows successful write/SYS/MM/IPC/ls commands
and heartbeat tick 1608, without an exception. The user reports kernel stable.
Excerpts: docs/hardware/ram-ipc-v49.log. It contains no disk command, RAM
service trace or IRQ 5000, so it does not establish MEM device correctness or
long-duration stability.

Image 50 adds read-only fsinfo through MEM DEV_READ. Original MINIX V2 headers
in both byte orders are decoded without struct-layout assumptions; capacity,
metadata overlap, bitmap sizes and shift bounds are validated. Errors do not
publish partial geometry. The blank RAM disk should report No MINIX filesystem.
No mount, format, inode traversal or file API is added, and ls remains a
diagnostic. Details: docs/minix-superblock.md and minix.port-status.md.

All 22 host scripts and the clean Xtensa build pass; no compiler warnings.
ELF size/segments/sections checked: `_iram_end=0x40374368`,
`_iram_ext_end=0x4038186c`, `_stack_top=0x3fccf380`. Parser and shell handler
are in extended IRAM. Markers: `[FEATURE MINIX-SUPER 50]1` and
`[TEST MINIX-SUPER 50]`. Existing service traces retain their versions.
Hardware pending; no flashing performed. Run fsinfo and disk, then the
accepted command/scrolling regression and extended CLOCK progress.

Review finding for future process lifecycle work: system.c:do_fork assigns
zero to p_reg.a[1] as a child return value, but a1 is Xtensa's stack pointer.
Do not enable fork on that assumption. Audit do_exec's complete saved frame
at the same time. This is outside the active storage-recognition path and is
not claimed as fixed by image 50.

## Image 50 hardware result — basic storage path accepted

The subsequent user capture identifies MINIX-SUPER 50. disk completes all five
512-byte transfers and reports `[RAM IPC V49 result=0]`, covering save,
pattern write/read, restoration and verification. fsinfo then reads 24 bytes
through MEM and prints No MINIX filesystem, as expected for the blank disk.
MM/IPC/SYS/ls and TTY output continue successfully, with SYS uptime 2147 and
no exception in the capture. Excerpts: docs/hardware/minix-super-v50.log.

Basic MEM I/O and blank-superblock recognition are now hardware-confirmed.
Repeated disk cycles, valid-image recognition, malformed-image behavior on
hardware and IRQ-5000/long-duration progress remain outside this evidence.
No firmware change or marker increment is needed for this result recording.

## Image 51 — real MINIX root-directory listing

Image 50 hardware established the basic MEM diagnostic and blank-superblock
path. Image 51 now provisions a deterministic volatile MINIX V2 boot image,
generated by tools/make_minix_demo.py. Its declared 63 zones exclude the final
physical block used by disk. ls reads actual root inode/map/directory records
through MEM IPC; hardcoded entries are removed. Expected entries: ., ..,
boot, README. fsinfo now reports inodes=32 zones=63 and Not mounted.

The read-only implementation supports seven direct zones and ASCII names.
It rejects unsupported larger directories, bad maps/types/sizes/zone pointers
and short I/O. It is not a mount, full consistency check or file-content API.
Details and next hardware procedure: docs/minix-directory.md.

All 23 host scripts and clean Xtensa build pass without warnings. Tests cover
disk endian conversion including 16-bit bitmap chunks, geometry and malformed
records, read failures and unchanged disks across ten real-backend listing/
diagnostic cycles using the shell/MEM adapter. ELF layout checked:
`_iram_end=0x4037438c`, `_iram_ext_end=0x40381d9c`, `_stack_top=0x3fcd18d0`.
The generated prefix occupies 8253 bytes of rodata; the RAM disk retains its
existing BSS allocation. New runtime code is in extended IRAM.

Markers: `[FEATURE MINIX-DIR 51]1`, `[TEST MINIX-DIR 51]`. No hardware result
yet and no flash performed. Confirm fsinfo/ls, repeat disk and listing, then
TTY/MM/SYS/IPC and extended clock regressions. Fork/exec frame issues remain
outside this storage step.
## Image 52 — missing LCD period glyph

The image-51 capture confirms a successful disk diagnostic, two real root
listings, valid superblock geometry and heartbeat tick 2619. Evidence:
docs/hardware/minix-dir-v51.log. The user reports incorrect LCD periods,
although USB correctly prints the directory names `.` and `..`.

Root cause: display.c:glyph_scaled had no period case and generated a fallback
pattern. Image 52 defines a 2x2 dot on the baseline. Cell dimensions, cursor
movement, opaque background painting and scrolling remain unchanged. The
font command now includes . and ..; host pixel tests verify both directory
rows and erasure. Markers: `[FEATURE LCD-DOT 52]1`, `[TEST LCD-DOT 52]`.
All 23 host scripts and warning-free clean build pass. ELF size, segments and
sections checked: `_iram_end=0x403743b0`, `_iram_ext_end=0x40381da8`,
`_stack_top=0x3fcd18f0`.
Hardware visual validation pending; no flashing performed. File reads and
mounting remain future work, and this capture does not establish IRQ-5000
or long-duration stability.
## Image 53 — read-only root files

The image-52 capture confirms ls/font/fsinfo/disk/MM/SYS/IPC execution and
heartbeat tick 3530 without an exception in the supplied log. It contains no
explicit LCD appearance confirmation or IRQ 5000. Evidence is preserved in
docs/hardware/lcd-dot-v52.log.

Image 53 implements root-name lookup and regular-file reads through MEM, exposed
by cat README and cat /README. The reader validates inode allocation/type/link
count/size and direct-zone ownership/bounds, returns zeros for sparse zones,
and handles EOF. Staged 64-byte reads preserve position and caller data on
device failure. cat distinguishes missing files and directory targets; it is
a text viewer, while the underlying reader returns exact bytes.

Seven direct zones and root names only are supported. There is no full path
resolver, permission enforcement, descriptor table, mount or writable file API.
The image and scratch reservation are unchanged. See docs/minix-file-read.md.

All 23 host scripts and the warning-free clean build pass. Tests cover endian,
EOF, sparse/empty/cross-zone files, invalid names/inodes/maps/zones, failure
atomicity, and ten checksum-preserving production cat/list/disk cycles through
the real backend and modeled MEM adapter. ELF checked: `_iram_end=0x403743b0`,
`_iram_ext_end=0x4038242c`, `_stack_top=0x3fcd1fe0`. New functions use extended
IRAM. Markers: `[FEATURE MINIX-READ 53]1`, `[TEST MINIX-READ 53]`.
Hardware remains pending; no flash performed. Validate cat success and errors,
repeat after disk, then regress directory, service, LCD and clock behavior.
## Image 54 — reversed keyboard event polarity

The image-53 hardware log confirms cat README and missing-file handling,
IRQ 5000 with unknown=0/clock-msgs=805, and heartbeat tick 5867. Full supplied
evidence: docs/hardware/minix-read-v53.log. The user reports Aa not behaving
as Shift, apparent uppercase via Fn, and inability to return to lowercase.

Confirmed defect: cp32_cardputer_key interpreted bit 7 as release, but the
official M5Stack TCA8418 reader interprets it as press. Modifiers were therefore
set on release and printable input emitted on release. Fn/Aa coordinates
already match the vendor map. Image 54 fixes polarity rather than swapping
keys, rejects invalid matrix positions and keeps Ctrl-Shift-letter usable.
No Fn function layer, caps lock or overflow recovery is claimed.

The host tests repeated the original polarity mistake and are corrected.
All 23 scripts and clean build pass without warnings, including repeated case
transitions, release order and Fn independence. ELF sections/segments checked:
`_iram_end=0x403743b0`, `_iram_ext_end=0x40382414`, `_stack_top=0x3fcd1fd0`.
Markers: `[FEATURE KBD-SHIFT 54]1`, `[TEST KBD-SHIFT 54]`. Hardware validation
pending; no flashing performed. References and procedure: docs/keyboard-shift.md.
## Image 55 — uppercase A duplicated C

The active glyph_scaled uppercase table used identical rows for A and C.
This confirms the reported LCD defect independently of keyboard input.
Image 55 gives A an apex, stems and crossbar and adds case: Aa Cc to font.
Pixel tests assert independent bitmaps for all four characters while retaining
cell geometry, lowercase forms, cursor and scrolling behavior.

All 23 host scripts and warning-free clean build pass. ELF size/segments/
sections checked: `_iram_end=0x403743b0`, `_iram_ext_end=0x40382420`,
`_stack_top=0x3fcd1fe0`. Markers: `[FEATURE LCD-A 55]1`, `[TEST LCD-A 55]`.
Hardware pending; no flash performed. Check font and README in ls on LCD.

The supplied image-54 log is preserved in docs/hardware/kbd-shift-v54.log;
it contains interleaved build text. Visible serial results include cat boot
and cat dot directory errors, disk success, MM/SYS, IRQ 5000 with unknown=0,
and heartbeat 6288. This is not explicit validation of repeated Aa/Fn cycles.
## Image 56 — subdirectory paths after LCD acceptance

The user explicitly accepts image 55's LCD and reports all known issues fixed.
docs/hardware/lcd-a-v55.log preserves the supplied capture: README reads,
disk/MM/SYS/IPC/TTY success, IRQ 5000 unknown=0 and heartbeat 5165. This closes
the reported visual/modifier issues within the user's acceptance, without
claiming exhaustive terminal-mode or lost-key-event validation.

Image 56 adds validated directory-inode opening and iterative pathname
traversal for cat and ls. Relative paths start at root; dot/dot-dot, repeated
slashes and directory-only trailing slashes are supported. Every intermediate
inode must be a directory; names are limited to 14 bytes and paths to 255
(the shell line remains 63 bytes). Invalid paths never publish a partial handle.
The demo adds boot/README as a hard link to the existing README inode, updating
its link count. Scratch space and storage size are unchanged.

All 23 host scripts and warning-free clean build pass. Tests cover both byte
orders, bounds, missing/non-directory components, corrupt intermediate metadata,
every short/error read, fixture links and unchanged disk checksums through
nested cat/list/disk integration. ELF checked: `_iram_end=0x403743b0`,
`_iram_ext_end=0x40382690`, `_stack_top=0x3fcd2270`. Runtime helpers use extended
IRAM. Markers: `[FEATURE MINIX-PATH 56]1`, `[TEST MINIX-PATH 56]`.
Hardware pending; no flash performed. Procedure: docs/minix-paths.md.
Indirect zones, symlinks, permissions, cwd and FS descriptors remain unimplemented.
## Image 57 — MINIX reference source layout

Image-56 capture confirms ls boot and nested/root README reads through tick
2872; excerpts are in docs/hardware/minix-path-v56.log. At the user's request
for following the MINIX 2 book, portable FS code is moved from combined kernel
helpers into src/fs/super.c, inode.c, path.c, open.c, read.c and utility.c,
with reference-matching header names. The former combined sources/headers are
removed. docs/minix-source-layout.md maps CP32 entry points to MINIX functions.

This is a source-organization change, not a complete MINIX FS server. Existing
helper APIs, on-disk ABI, bounded read-only behavior, fixture and command syntax
are preserved. The inode decode portion of file-open is now in inode.c; open.c
orchestrates lookup/open. Byte conversion is shared in utility.c. Kernel RAM
devices, fixture loader and temporary shell stay in their appropriate existing
locations. Tests now live in tests/fs; MEM integration remains in tests/kernel.

All 23 host scripts and warning-free clean build pass. The Makefile puts FS
objects in build/fs and tracks FS headers. ELF size/sections/segments checked:
`_iram_end=0x403743b0`, `_iram_ext_end=0x4038266c`, `_stack_top=0x3fcd2240`.
FS routines remain in extended IRAM. Markers: `[FEATURE FS-LAYOUT 57]1`,
`[TEST FS-LAYOUT 57]`. Hardware pending; no flash performed. Recheck nested
listing/cat and disk because addresses changed despite preserved behavior.
## Image 58 — reference-aligned memory manager

The image-57 capture confirms root and boot listing plus the expected error 8
for ls /boot/README (a regular file), with heartbeat 3087. Evidence:
docs/hardware/fs-layout-v57.log. It contains no MM request or IRQ-5000 result.

At the user's request, MM now follows MINIX directory/file names: src/mm/main.c
holds the service loop/dispatch, alloc.c holds allocation/free/coalescing and
ownership, with mm.h/proto.h. The old kernel/mm.c is removed. numap/mem_copy
move into kernel/system.c to match MINIX's address-translation boundary;
kernel/memory.c remains the separate RAM-device driver. Semantics and ABI are
preserved; CP32 is still kernel-linked and does not yet implement full MM
fork/exec/signals. See docs/minix-source-layout.md for the book mapping.

The Makefile builds build/mm objects separately and tracks MM headers. Tests
move to tests/mm/test_main.py, retaining allocation/ownership/coalescing,
200 receive/reply cycles and mapping checks against kernel/system.c. All 23
host scripts and warning-free clean build pass. ELF size/sections/segments
checked: `_iram_end=0x403743b0`, `_iram_ext_end=0x4038267c`,
`_stack_top=0x3fcd2250`. MM and mapping/copy routines remain in extended IRAM.
Markers: `[FEATURE MM-LAYOUT 58]1`, `[TEST MM-LAYOUT 58]`. Hardware pending;
no flashing performed. Validate repeated mm and nested cat/list/disk/services.

## Reference-aligned library layout — image 59

[x] Compare remaining source responsibilities against minix-2.0.0. Move
memcpy/memset/strcpy/strcmp/strtol unchanged from kernel/klib.c into matching
lib/ansi filenames. Keep CP32 delay and hardware/bring-up files in place.
Preserve the freestanding call0 ABI, implementations and section attributes.
MINIX's full libc semantics are not claimed; existing strtol gaps are recorded
in the refreshed minix.port-status.md. See docs/minix-source-layout.md.

[x] Update separate library object paths and relocate runtime tests under
tests/lib/ansi. Clean build has no warnings; all 23 host scripts pass.
ELF sections/segments and image-layout check pass: _iram_end=0x403743b0,
_iram_ext_end=0x4038267c, _stack_top=0x3fcd2250.

[x] Record supplied image-58 hardware results: mm alloc-release-result=0,
cat boot/README prints the expected two lines, disk result=0, heartbeat 1369.
No repeated MM cycle or IRQ-5000 result is present in that capture.

Identity: [FEATURE LIB-LAYOUT 59]1 and [TEST LIB-LAYOUT 59] immediately before
idle. Hardware pending; no flash performed. Recheck mm, cat boot/README,
ls boot, disk and sys, with normal keyboard/LCD behavior and clock progress.

## MINIX V2 single-indirect regular-file reads — image 60

[x] Record image-59 hardware acceptance in docs/hardware/lib-layout-v59.log:
SYS/MM/IPC succeed, root and /boot list correctly, /boot/README content is
correct, TTY WRITE returns 18, IRQ 5000 has unknown=0. No disk command was
included in this capture.

[x] Implement single-indirect regular-file mapping in fs/read.c, following
MINIX read_map/rd_indir: seven direct zones plus 256 four-byte V2 entries in
one 1024-byte indirect block, independent of zone scaling. Inode open stores
validated geometry and checks the indirect root's bounds/allocation/aliasing.
Read mapping explicitly decodes either endian order, checks referenced data
zones and allocation, and preserves sparse holes. CP32 uses four-byte metadata
reads and a 64-byte staged data transfer instead of MINIX's block cache; this
preserves bounded stack use, freestanding ABI and error atomicity. Directories
remain direct-only; double-indirect regular files return unsupported.

[x] Host tests cover direct/indirect boundaries, last entry 255, both byte
orders, 1/2 KiB zones, missing indirect trees and entries, EOF, corrupt and
unallocated pointers, metadata/data short reads, unchanged buffers/positions,
and unchanged handles on open failures. All 23 scripts pass. Clean build is
warning-free; ELF/image layout checks pass. _iram_end=0x403743b0,
_iram_ext_end=0x40382870, _stack_top=0x3fcd2450. Mapping/read code stays in
extended IRAM. Previous uncommitted image-59 layout work is preserved.

Identity: [FEATURE MINIX-INDIRECT 60]1 and [TEST MINIX-INDIRECT 60] immediately
before idle. Hardware validation pending; no flash performed. Existing mm,
sys, ipc, ls /boot, cat /boot/README, disk and write commands are regression
checks only: the boot fixture has no indirect file. An on-device indirect-file
fixture is still needed to validate the new path through real MEM IPC.

## On-device single-indirect fixture — image 61

[x] Record supplied image-60 log in docs/hardware/minix-indirect-v60.log.
Root/nested README reads, boot listing, disk/MM/SYS/IPC/TTY calls succeed;
IRQ 5000 reports unknown=0 and heartbeat reaches 5332. This validates the
existing direct-file regression, not the new single-indirect path.

[x] Extend the production boot image with boot/INDIRECT (inode 4). Seven
1024-byte direct zones 9..15 contain 224 labeled lines; indirect block 16
points to data zone 17 containing the final INDIRECT READ OK line. File size
7185 bytes. Inode/zone maps and boot directory size are updated, root README
and links preserved, final scratch block 63 remains outside filesystem zones.
The generator retains its minimal fixture option for existing hostile parser
tests; its normal CLI, used by firmware and MEM integration, emits the larger
fixture. No runtime test hook or new shell command is introduced.

[x] Verify the production fixture through actual shell cat, filesystem, MEM
handler and backing storage with modeled IPC. Check every direct-zone line,
indirect tail, allocation metadata, and unchanged disk checksum. All 23 host
scripts pass; clean cross-build has no warnings and ELF/image layout checks
pass. _iram_end=0x403743b0, _iram_ext_end=0x40382870,
_stack_top=0x3fcd4820. Initialized fixture prefix is 17425 bytes (formerly
8253); task stacks remain inside DRAM. Earlier uncommitted work preserved.

Identity: [FEATURE INDIRECT-DEMO 61]1 and [TEST INDIRECT-DEMO 61] immediately
before idle. Hardware pending; no flash performed. Run ls boot, then
cat boot/INDIRECT: it prints 224 numbered direct-zone lines and must end with
INDIRECT READ OK. Then run disk, cat README and mm. The long output exercises
scrolling and scheduling as well as the first single-indirect data read.

## Read-only file seeking and tail — image 62

[x] Record image-61 hardware in docs/hardware/indirect-demo-v61.log. The full
INDIRECT fixture reaches INDIRECT READ OK, IRQ 5000 has unknown=0, subsequent
disk/MM checks return zero, and heartbeat reaches 6336. Single-indirect reads
are now hardware-validated for this fixture (not all malformed/endian cases).

[x] Add cp32_minix_file_seek to fs/open.c, matching MINIX do_lseek's file
position responsibility. Support start/current/end, signed 32-bit offsets,
beyond-EOF seeking, and unchanged state on invalid origin/negative position/
overflow. CP32 retains caller-owned handles rather than claiming descriptor
syscalls; target range is enforced on 64-bit host tests too. No cache/read-ahead
state exists to invalidate, and no disk I/O occurs during seeking.

[x] Add tail filename to the CP32 command client: last ten lines using 64-byte
backward windows, filling reads that stop at zone boundaries. Reuse cat's
existing rendering/error behavior. A trailing newline does not add an empty
line; unterminated final lines count. This is an ordinary command, not a manual
kernel diagnostic hook. Existing cat behavior remains tested.

[x] Clean build, all 23 host scripts, whitespace and ELF/image-layout checks
pass without warnings. Tests cover offset arithmetic, unchanged failure state,
EOF and indirect readback; shell/MEM integration checks the expected ten-line
indirect tail and empty/short/unterminated text. _iram_end=0x403743b0,
_iram_ext_end=0x40382b04, _stack_top=0x3fcd4ad0. Earlier uncommitted work kept.

Identity: [FEATURE MINIX-SEEK 62]1 and [TEST MINIX-SEEK 62] immediately before
idle. Hardware pending; no flash performed. Run tail boot/INDIRECT: expect
Direct zone 7, line 24 through line 32 then INDIRECT READ OK. Run tail README,
cat README, disk and mm to regress shorter reads and other services.

## Double-indirect regular files — image 63

[x] Record supplied image-62 hardware evidence: tail boot/INDIRECT shows
zone 7 lines 24–32 then INDIRECT READ OK; tail README and MM succeed. A
subsequent capture runs disk (correcting earlier dist typo): five 512-byte
transfers and RAM IPC result=0. Neither capture includes IRQ 5000.

[x] Extend fs/read.c mapping using MINIX read_map's excess/256 and excess%256
indices; inode.c decodes/validates the double root at inode byte 56. Handle
missing root/child/data as sparse holes. Validate allocation, geometry and
root/parent/direct aliases before following pointers. Four-byte explicit
endian decoding and staged 64-byte data reads preserve bounded Xtensa stack
use and unchanged caller buffer/position on failure. Regular files now cover
7+256+65536 zones; directories remain direct-only. This is read-only mapping,
not a complete filesystem integrity checker or descriptor service.

[x] Add boot/DOUBLE (inode 5): sparse logical prefix of 263 KiB, double root
18, child table 19, data zone 20. Last ten lines are Double indirect line 02
through 10, then DOUBLE INDIRECT READ OK. tail exercises the new tree without
printing/scanning the sparse prefix. Zone/inode maps and boot listing updated;
reserved scratch block remains outside the filesystem. No runtime probe added.

[x] All 23 host scripts and warning-free clean build pass. Tests cover both
byte orders and 1/2 KiB zones; single/double boundary, child-table transition,
last addressable entry, sparse trees, corrupt/unallocated roots/children/data,
short reads, unchanged failure state, and fixture tail via shell/MEM/backend.
ELF/image layout checks pass: _iram_end=0x403743b0,
_iram_ext_end=0x40382c4c, _stack_top=0x3fcd5910.

Identity: [FEATURE MINIX-DOUBLE 63]1, [TEST MINIX-DOUBLE 63] immediately before
idle. Hardware pending; no flash performed. Run tail boot/DOUBLE, then
tail boot/INDIRECT, disk and mm. Avoid cat boot/DOUBLE for routine validation:
it would render the large sparse prefix as question marks.

## Inode metadata / stat — image 64

[x] Save supplied image-63 hardware capture in docs/hardware/minix-double-v63.log.
Both single/double indirect tails match, disk and MM return zero, and IRQ 5000
reports unknown=0. This confirms the fixture paths, not every host edge case.

[x] Add fs/stadir.c:cp32_minix_stat, matching MINIX stadir.c:do_stat/stat_inode.
Resolve paths, check inode allocation, decode mode/links/uid/gid/logical size
and atime/mtime/ctime explicitly in either byte order. Publish only on success.
Support regular files and directories; special types remain unsupported. Unlike
a read, metadata inspection need not map data zones. No permission enforcement,
descriptor fstat, device metadata or timestamp updates are claimed. CP32 keeps
caller-owned results and byte decoding for the freestanding Xtensa environment.

[x] Add stat pathname to the temporary shell, printing type/inode/size/links,
uid/gid/mtime (decimal). Sparse files report logical size. Add the translation
unit to firmware, parser tests, integration build and reference-layout checks.
All 23 host scripts and warning-free clean build pass. Tests cover endian
metadata, nonzero owners/timestamps, root/nested paths, sparse logical size,
malformed inodes, every short-I/O stage and unchanged output on failure. Real
shell/MEM-backend tests verify README and boot metadata output. ELF/image
checks pass: _iram_end=0x403743b0, _iram_ext_end=0x40382f60,
_stack_top=0x3fcd5ca0. Prior working-tree changes preserved.

Identity: [FEATURE MINIX-STAT 64]1, [TEST MINIX-STAT 64] immediately before idle.
Hardware pending; no flash performed. Run stat README (inode 3 size 61 links 2),
stat boot (directory inode 2 size 80 links 2), stat boot/DOUBLE (inode 5 size
269576 links 1), then tail boot/DOUBLE, disk and mm. Fixture uid/gid/mtime are 0.

## Working directory — image 65

[x] Record image-64 hardware in docs/hardware/minix-stat-v64.log: stat boot,
README, DOUBLE and INDIRECT report expected metadata; disk/MM pass and IRQ
5000 has unknown=0. No new fault appears in the supplied capture.

[x] Add cp32_minix_abspath in fs/path.c and cp32_minix_chdir in fs/stadir.c,
following MINIX path traversal and do_chdir/change responsibilities. Join
relative paths without prematurely collapsing components: README/.. must
fail as not-a-directory. Validate target directory, canonicalize for pwd,
verify canonical/original inode identity, then publish cwd. Invalid paths,
path overflow and I/O errors preserve cwd. Absolute paths ignore cwd; root
parents remain at root. Bounded buffers preserve freestanding execution.

[x] Add cd/pwd to CP32 shell and route ls/cat/tail/stat through its working
directory. Bare ls uses current directory; bare cd returns to root. This is
single-client textual state, not MINIX per-process inode references, permission
checking, chroot, symlinks or mount-aware cwd. The read-only tree keeps paths
stable; those features require replacing/expanding this bounded API later.

[x] Clean build, all 23 host scripts, ELF/image and whitespace checks pass.
Tests cover relative/absolute and dot paths in both byte orders, failed
file-as-directory traversal, empty/oversized paths, every short-I/O stage,
unchanged cwd on errors, and actual shell/MEM relative stat/cat integration.
_iram_end=0x403743b0, _iram_ext_end=0x40383418, _stack_top=0x3fcd6280.
Previous uncommitted work is preserved.

Identity: [FEATURE MINIX-CWD 65]1, [TEST MINIX-CWD 65] immediately before idle.
Hardware pending; no flash performed. Run pwd (expect /), cd boot, pwd (expect
/boot), ls, stat DOUBLE, tail DOUBLE, cd README (must fail and retain /boot),
cd .., pwd (expect /), disk and mm.

## Previous-directory switching — image 66

[x] Save image-65 capture as docs/hardware/minix-cwd-v65.log. cd boot, pwd,
relative ls/stat/tail, cd / succeed; IRQ 5000 unknown=0 and heartbeat 9436.
The attempted cd - returns error 5 because image 65 resolves a literal hyphen.
No disk/MM command is present in this capture.

[x] Add previous-directory policy to cp32-shell.c:cp32_shell_cd. Successful
changes save the old path; cd - revalidates and switches to it, printing its
path. Before any successful change, report No previous directory. Stage the
new cwd so lookup and I/O failures preserve both current and previous paths.
Keep this CP32 command policy outside fs/stadir.c: MINIX change/do_chdir
validates directories, while previous-directory selection belongs to a shell.
No per-process environment/OLDPWD ABI is claimed. Existing FS and call0 ABI
remain unchanged; bounded path buffers only.

[x] All 23 host scripts and warning-free clean build pass. Integration tests
exercise first-use error, repeated toggling, regular-file rejection and failed
MEM read with both directory states preserved. ELF/image and whitespace
checks pass: _iram_end=0x403743b0, _iram_ext_end=0x403834d4,
_stack_top=0x3fcd6450. Earlier user/work-in-progress changes preserved.

Identity: [FEATURE CWD-PREV 66]1 and [TEST CWD-PREV 66] immediately before idle.
Hardware pending; no flash performed. Run cd boot, cd /, cd - (prints /boot),
pwd, tail DOUBLE, cd - (prints /), pwd, disk, mm. A failed cd README while in
/boot must leave current/previous directory state unchanged.

## Single-indirect directory mapping — image 67

[x] Record image-66 hardware in docs/hardware/cwd-prev-v66.log: cd - returns
from /boot to /, relative DOUBLE/README reads succeed, root listing/read works,
IRQ 5000 unknown=0 and heartbeat reaches 6608. No disk/MM command in capture.

[x] Extend directory inode decoding to seven direct zones plus 256 indirect
entries. Validate the indirect root and allocation before publishing a handle.
path.c directory scanning calls the shared fs/read.c:cp32_fs_read_map beyond
direct zones, corresponding to MINIX search_dir using read_map. Preserve
byte-order decoding, bounded Xtensa stack buffers, deleted-entry skipping,
inode/name checks and rejection of directory holes. Double-indirect directory
sizes still return unsupported; regular-file double mapping is unchanged.

[x] Add boot/LARGE, inode 6: seven direct zones 21..27, table 28 and data 29.
Dot entries are in zone 21, deleted entries fill intervening slots, and README
is the first indirect entry. Correct link accounting: boot links=3 size=96;
README links=3 (root, boot, LARGE). Root unchanged. Scratch block stays reserved.
This is a real on-disk fixture used by normal ls/cat/path operations.

[x] All 23 host scripts and warning-free clean build pass. Tests cover actual
shell/MEM listing and nested cat, both byte orders, corrupt/empty/unallocated
pointers, and metadata/data I/O failures preserving handles and entry outputs.
ELF/image/whitespace checks pass: _iram_end=0x403743b0,
_iram_ext_end=0x40383628, _stack_top=0x3fcd88b0. Prior changes preserved.

Identity: [FEATURE MINIX-DIRMAP 67]1, [TEST MINIX-DIRMAP 67] immediately before
idle. Hardware pending; no flash performed. Run ls boot/LARGE (., .., README),
cat boot/LARGE/README, cd boot/LARGE, pwd, cat README, cd /, disk and mm.
Repeated lookups scan deleted entries, so this fixture may be slower until a
filesystem block cache is implemented.

## Mask disabled pending interrupts before dispatch — image 68

[x] Record image-67 log in docs/hardware/minix-dirmap-v67.log. Large-directory
navigation/listing, parent traversal, disk/MM and cwd toggling work through
heartbeat 15749. IRQ 10000 has unknown=0; IRQ 15000 shows unknown=8265 and
raw pending=0x00018040. This is a new diagnostic failure, not clean IRQ soak.

[x] Identify architectural difference: MINIX mpx386.s receives individual
8259-delivered interrupt vectors; CP32 irq.S reads Xtensa's raw INTERRUPT
bitmap. Espressif core-isa.h defines timer mask 0x00018040 (CCOMPARE0/1/2 on
6/15/16); TRM chapter Interrupt Matrix documents INTENABLE masking. Startup
programs compare registers and leaves those lines disabled. Raw pending bits
can therefore exist without those lines being enabled interrupt causes.
Sources: https://github.com/espressif/esp-idf/blob/master/components/xtensa/esp32s3/include/xtensa/config/core-isa.h
https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf

[x] Mask IRQ dispatch input with INTENABLE after saving registers. Preserve
raw pending state, enabled sources, enabled-unregistered reporting, frame ABI,
owner selection and source-owned device acknowledgement. No timer reprogramming
or pending-bit clearing is added. IRQ status becomes [IRQ V68 count=...].

[x] Clean build and all 23 host scripts pass without warnings. Assembly model
executes both entry paths with masked compare bits, no enabled pending bits,
enabled unregistered bits and full bitmaps; verifies register restoration and
unchanged CPU mask/pending state. Existing handoff tests also inject compare
pending bits. Disassembly confirms rsr interrupt / rsr intenable / and before
call0 dispatch. ELF/image and whitespace checks pass: _iram_end=0x403743b8,
_iram_ext_end=0x40383628, _stack_top=0x3fcd88b0.

Identity: [FEATURE IRQ-MASK 68]1 and [TEST IRQ-MASK 68] immediately before idle.
Hardware pending; no flash performed. Run beyond tick 15000 with ls/cat/cd on
boot/LARGE, disk and mm. Expect unknown=0 in IRQ V68 reports while only the
registered SYSTIMER is enabled. Raw pending may still be 0x00018040: those bits
are deliberately neither cleared nor hidden. Actual hardware confirmation is
required before marking the long-run issue resolved.

## Clean filesystem block cache — image 69

[x] Record image-68 hardware in docs/hardware/irq-mask-v68.log. IRQ 15000 and
20000 retain unknown=0 despite raw pending=0x00018040 with ien=4; MM/disk,
SYS/IPC, cwd/listing and metadata calls succeed. This confirms the masked
pending-bit fix over the supplied longer run, not indefinite soak proof.

[x] Add fs/cache.c matching MINIX get_block/invalidate responsibilities:
four clean 1024-byte blocks, FIFO replacement and reader/capacity identity.
The single FS client wraps uncached MEM reads; cache misses remain actual IPC.
Bound parser requests to 64 bytes and stage output so cross-block failures
never partially publish bytes. Invalidate a victim before filling it; short
reads never publish valid cache state. Partial final device blocks are bounded.
CP32 uses static internal DRAM rather than MINIX's full device/hash/LRU/dirty
buffer pool; no write-back, concurrent callers or pinned buffers yet.

[x] Invalidate before all shell raw DEV_WRITE attempts, including failed or
partial writes and diagnostic restoration. Boot fixture initialization precedes
runtime cache use. Any future backing-device writer/reset path must likewise
invalidate before mutation. Host tests that mutate backing storage directly
explicitly invalidate it. Existing read-only filesystem semantics are preserved.

[x] Clean build, all 24 host scripts and ELF/image/whitespace checks pass.
New cache tests cover hits, eviction, crossing, short I/O, capacity edges,
reader replacement and explicit invalidation. Shell/MEM integration validates
raw successful/failed writes cannot retain stale blocks and listing LARGE
uses fewer than 40 device requests while traversing hundreds of slots.
_iram_end=0x403743b8, _iram_ext_end=0x40383920, _stack_top=0x3fcd9bd0.
Static cache blocks begin at 0x3fcb0798. Prior working-tree changes preserved.

Identity: [FEATURE MINIX-CACHE 69]1 and [TEST MINIX-CACHE 69] immediately before
idle. Hardware pending; no flash performed. Run ls boot/LARGE repeatedly,
cat boot/LARGE/README, cd boot/LARGE, pwd, cat README, cd /, disk, then repeat
ls boot/LARGE and cat boot/LARGE/README. Check tail boot/DOUBLE, mm, and IRQ
reports beyond tick 15000. Expect identical output with fewer MEM exchanges.

## Read-only file descriptors — image 70

[x] Save image-69 hardware in docs/hardware/minix-cache-v69.log. LARGE listing
and README reads work before and after disk; DOUBLE tail and MM succeed.
IRQ 15000 unknown=0 despite masked raw pending bits. READE typo correctly
reports File not found. This confirms the supplied cache regression sequence.

[x] Add fs/filedes.c following MINIX get_fd/get_filp responsibilities: eight
read-only slots, lowest-free allocation, publish only after successful open,
independent offsets, checked read/seek/close and reuse after close. Small
wrappers delegate pathname/open, read mapping and seek to existing files.
CP32 static DRAM replaces full MINIX per-process filp references for now;
no descriptor inheritance, dup, credentials, user syscall ABI or multiple
clients are claimed. Negative CP32 statuses remain distinct from syscall errno.

[x] Route normal shell cat/tail through the descriptor API, always closing
a successful open after EOF or read/seek failure. Tail obtains size through
seek-to-end and retains bounded backward scanning. No manual diagnostic probe.
Existing command syntax, cache invalidation and on-disk fixture stay unchanged.

[x] All 24 host scripts, warning-free clean build, ELF/image and whitespace
checks pass. Twenty fill/drain cycles verify failed opens do not consume slots,
independent offsets, exhaustion, reuse, invalid/double closes, failed-read
buffer/position preservation, failed-seek output preservation and indirect
reads. Repeated shell/MEM tests cover actual descriptor-backed cat/tail.
_iram_end=0x403743b8, _iram_ext_end=0x40383ae8, _stack_top=0x3fcda060.
Descriptor storage is internal DRAM at 0x3fcb0960. Prior edits preserved.

Identity: [FEATURE MINIX-FD 70]1, [TEST MINIX-FD 70] immediately before idle.
Hardware pending; no flash performed. Repeatedly run cat README, tail
boot/DOUBLE and cat boot/LARGE/README (more than eight commands total), then
cat missing, cat boot, disk, and cat README. Successful reads must continue
without descriptor exhaustion after both successful and failing commands.

## Shared open descriptions / duplication — image 71

[x] Save complete image-70 evidence in docs/hardware/minix-fd-v70.log. Two
boot sequences are present; the second has twelve consecutive successful cat
README calls, correct missing/directory errors, DOUBLE tail, disk result=0,
and another successful README read. IRQ 10000 has unknown=0 with raw masked
pending bits. Descriptor reuse is hardware-confirmed for this sequence.

[x] Separate descriptor slots from open descriptions in fs/filedes.c. Each
successful independent open owns a fresh description; aliases reference the
same offset via bounded reference counts. Close releases a description only
on the final reference. Add fs/misc.c duplication wrappers following MINIX
misc.c:do_dup, with dup2 source validation, self-target no-op and replacement.
No per-process tables, fork inheritance or user syscall interface yet. Static
internal DRAM and the existing read/seek ABI preserve CP32 task invariants.

[x] Tail scans through an owned duplicate, sharing its final position with
the original output descriptor and closing the duplicate even on scan error.
This exercises dup in production without a manual test hook. Add cmp file1
file2 to compare raw bytes via independent opens, with bounded buffers and
cleanup on every failure. Command parsing accepts two whitespace-separated
paths; quoting and filenames containing spaces are not supported by cmp yet.

[x] Clean build, all 24 host scripts, ELF/image and whitespace checks pass.
Host tests exercise shared/independent offsets, last-close lifetime, 20 reuse
cycles, full tables, dup2 replacement/self/alias cases and invalid descriptors.
Shell/MEM tests cover equal/different files, repeated second-open failures,
long equal files, I/O error recovery and descriptor-backed tail. ELF confirms
cp32_fd_dup/share are retained in extended IRAM; dup2 remains host-tested API
without a production caller. _iram_end=0x403743b8,
_iram_ext_end=0x4038400c, _stack_top=0x3fcda600. Earlier edits preserved.

Identity: [FEATURE MINIX-DUP 71]1, [TEST MINIX-DUP 71] immediately before idle.
Hardware pending; no flash performed. Run cmp README boot/LARGE/README
(identical), cmp README boot/INDIRECT (differ), cmp README missing (error 5),
then repeat tail boot/DOUBLE and cat README, disk and mm. Tail directly tests
shared-position duplicate lifetime; cmp tests independent simultaneous opens.

## Lowercase boot filenames — image 72

[x] Record image-71 hardware in docs/hardware/minix-dup-v71.log. Comparisons
report identical and different as expected, tail DOUBLE and README succeed,
disk/MM pass, IRQ 10000 unknown=0. The missing-file comparison used READMe
as its first operand, so it confirms case-sensitive failure, not specifically
second-open cleanup. Host tests cover second-open cleanup separately.

[x] Rename boot fixture entries README/INDIRECT/DOUBLE/LARGE to
readme/indirect/double/large at the user's request for easier keyboard input.
Update every hard-link name, parser and shell/MEM test path and listing.
Keep contents, inode numbers, links, byte lengths, geometry and read-only
behavior unchanged. Case-sensitive lookup is preserved (uppercase README
is now a negative test). Repository source filenames are unchanged.

[x] Warning-free clean build, all 24 host scripts, ELF/image and whitespace
checks pass. Memory endpoints are unchanged: _iram_end=0x403743b8,
_iram_ext_end=0x4038400c, _stack_top=0x3fcda600.

Identity: [FEATURE LOWER-NAMES 72]1 and [TEST LOWER-NAMES 72] immediately before
idle. Hardware pending; no flash performed. Run ls boot, cat readme,
cat boot/large/readme, tail boot/double, cmp readme boot/large/readme.
Use lowercase paths for all future hardware tests; historical logs retain
the spelling of the image actually tested.

## Descriptor-based metadata — image 73

[x] Record image-72 hardware in docs/hardware/lower-names-v72.log. Lowercase
large-directory listing, root/nested readme and double tail succeed; cmp
boot/readme boot/large/readme returns identical after an earlier cpm typo.
IRQ 10000 unknown=0. No disk/MM command is present in that capture.

[x] Store inode identity in each open description and add cp32_fd_fstat in
fs/stadir.c, following MINIX do_fstat/stat_inode. Path stat and descriptor
fstat share one byte-decoding helper. Descriptor metadata reads only allocation
and inode bytes using the saved reader/geometry/number, with no pathname lookup
or offset change. Duplicates retain identity after another reference closes.
Bad descriptors and metadata I/O failures preserve output and shared position.
The existing single-client, read-only and regular-file descriptor limits apply;
this does not add inode-cache lifetime/unlink semantics or a user syscall ABI.

[x] Tail obtains size through fstat instead of seeking solely to query EOF.
Its production duplicate/seek/read path remains intact. No manual probe added.
All 24 host scripts and warning-free clean build pass. New tests cover both
byte orders, path-stat parity, exact metadata-only reads, descriptor identity
after synthetic entry removal, shared lifetime, unchanged offsets/output on
short reads and invalid descriptors, and sparse logical size. Full shell/MEM
regressions exercise tail with fstat. ELF/image/whitespace checks pass:
_iram_end=0x403743b8, _iram_ext_end=0x403840e4, _stack_top=0x3fcda700.
cp32_fd_fstat is retained in extended IRAM at 0x40382248. Prior edits preserved.

Identity: [FEATURE MINIX-FSTAT 73]1 and [TEST MINIX-FSTAT 73] immediately before
idle. Hardware pending; no flash performed. Run tail readme, tail boot/indirect,
tail boot/double, cmp readme boot/large/readme, disk, tail boot/double and mm.
Expect existing output; the normal tail path now obtains metadata by descriptor.

## G0 standalone console and USB development restart — image 74

[x] Compare MINIX 2.0 cstart and console putk: startup prepares main and the
local console does not depend on a host. CP32 retains the same startup,
process/stack initialization, Cardputer TTY and shell paths for both modes.
ESP32-S3-specific selection happens before the first diagnostic print.

[x] Implement the boot gate accepting either a fresh USB serial EP1 IN token or
three consecutive low GPIO0 samples. Configure only GPIO0 as a pulled-up
input; discard loader-era IN status. An empty FIFO or USB SOF alone cannot
select development mode. G0 selects a latched standalone mode in which
USB diagnostics return without touching/waiting on the FIFO. Development
output pays at most one bounded wait on a stalled FIFO and resumes when it
drains. Hardware USB reset/flashing controls and USB pins stay unchanged.

[x] Implement idle-path monitoring for a new USB serial reader in standalone mode.
After G0 is released, write RTC OPTIONS0 SW_SYS_RST with interrupts locked:
the ROM reloads the image and CP32 reinitializes state from its entry point.
This is a system reset, not a call to main. Register definitions are based on
Espressif ESP-IDF v5.5.3 ESP32-S3 usb_serial_jtag_reg.h, gpio_reg.h,
io_mux_reg.h, rtc_cntl_reg.h and rtc_cntl_ll_reset_system; no IDF runtime/API
is linked. Detection means host serial endpoint reads, not cable voltage.

[x] Clean cross-build, all 25 host test scripts, image-layout and whitespace
checks pass. New production-serial.c MMIO simulation covers stale events,
FIFO-ready-without-reader, debounce, simultaneous USB/G0, watchdog service,
10,000 standalone logging iterations, timeout suppression/recovery, G0-held
reset deferral, and reset requests. Idle tests require polling without
changing process ownership. ELF sections/segments and reset disassembly
checked: _iram_end=0x40374314, _iram_ext_end=0x403842ec,
_stack_top=0x3fcda920. Boot gate and console poll live in extended IRAM;
reset writes 0x80000000 to 0x60008000 after lock().

Identity: [BOOT V74 console=usb], [FEATURE GO-CONSOLE 74]1 and
[TEST GO-CONSOLE 74] immediately before idle. Flashed with make flash and
verified by esptool hash. Initial USB capture showed a live heartbeat
(ticks=1106, heartbeat=1); it missed early boot output and does not validate
the new reset path. Subsequent user feedback confirms G0 startup/reset works
as expected. The supplied USB capture identifies [FEATURE GO-CONSOLE 74]1
and [TEST GO-CONSOLE 74], valid data/BSS sentinels and aligned stack, all CORE
checks equal to 1, keyboard initialization, repeated ls output, and
[MM IPC V44 alloc-release-result=0]. This is user-reported G0/reset validation
plus serial evidence of USB startup and shell operation; the capture alone
does not identify the reset cause. Held-G0 reset deferral, charge-only behavior
and the cat readme/sys test commands remain host-tested or undocumented on
hardware, not independently confirmed by this log.

Hardware procedure: disconnect USB, power-cycle, press/release G0 after
power-on, run ls, cat readme and sys on the keyboard, then reconnect USB and
open a reader. Expect a full fresh boot with image-74 markers, a reset shell
and fresh uptime. A held G0 must delay the software reset until release.

## Read-only directory descriptors — image 75

[x] Compare MINIX fs/open.c:common_open, fs/read.c:read_write and libc
_opendir/_readdir. MINIX permits read-only directory opens and shares byte
offsets through filp references. CP32 now supports directories in its bounded
single-client descriptor table alongside regular files. No new user syscall
ABI or full libc DIR stream is claimed. Xtensa still uses explicit endian
byte decoding, bounded stack objects and internal extended IRAM.

[x] Reuse validated directory inode/mapping state for descriptor read, seek,
fstat and dup lifetime. cp32_fd_readdir shares the byte offset, rejects
unaligned positions and regular files, skips deleted entries and preserves
offsets/outputs on errors. Raw directory reads reject missing indirect data
zones instead of returning sparse zeros. Existing single-indirect directory
and console-safe filename limits remain. The standalone file-handle API
keeps its regular-file-only contract.

[x] Route normal shell ls through open/readdir/close. cat, tail and cmp use
a regular-file check and close rejected descriptors. Existing command output
is preserved; no manual probe or extra diagnostic path was introduced.

[x] Clean cross-build, all 25 host scripts, ELF/image and whitespace checks
pass. New tests exercise both byte orders, shared and independent directory
offsets, fstat, raw reads and unaligned iterator rejection, seek/EOF, deleted
entries, malformed entries, short I/O, single-indirect reads and hole rejection,
close/reuse, plus repeated shell ls/cat/tail/cmp success/error cleanup.
_iram_end=0x40374314, _iram_ext_end=0x40384648, _stack_top=0x3fcdaca0.
cp32_fd_open=0x40381cdc and cp32_fd_readdir=0x40382050 are in extended IRAM,
as are the shell ls and regular-file open helper, with literals/callees
resolved to internal SRAM. The low IRAM endpoint is unchanged from image 74.

[x] User-flashed image 75 hardware capture confirms markers
[FEATURE MINIX-DIRFD 75]1 and [TEST MINIX-DIRFD 75], valid sentinels/aligned
stack, all CORE checks equal to 1, root/boot listings, cat readme, cd boot
followed by another listing, double-indirect tail, MM alloc/release result=0
and RAM disk result=0. Selected serial evidence is saved in
docs/hardware/minix-dirfd-v75.log. No exception appears in the supplied log.

[ ] Remaining image-75 hardware coverage: ls boot/large, directory error
cases, cmp and prolonged descriptor reuse are not shown in this capture.
They remain host-tested. G0/USB restart was not retested in this capture.

## MINIX descriptor controls / fcntl — image 76

[x] Port MINIX misc.c:do_fcntl / filedes.c:get_fd(start) semantics for
F_DUPFD, F_GETFD, F_SETFD, F_GETFL and F_SETFL. Constants match MINIX 2.0
include/fcntl.h with CP32 prefixes. Table mutation stays in CP32 filedes.c;
misc.c:cp32_fd_dup now uses F_DUPFD with minimum 0, as MINIX libc dup does.
The normal tail command reaches this path through its owned scan duplicate.
No manual probe or new shell command is needed.

[x] Descriptor flags are separate from shared open-description status flags.
F_DUPFD selects the lowest free descriptor at/above the supplied minimum and
never replaces an occupied descriptor. Duplicates share offsets/status and
start with CLOEXEC clear; dup2 self preserves flags, replacement clears them.
Open/close/reuse reset descriptor flags, and a new description starts O_RDONLY.
F_SETFL accepts only APPEND/NONBLOCK, preserving read-only access. These flags
are metadata for the currently supported regular files/directories; no write,
pipe, blocking-device or executable-loader functionality is claimed. CLOEXEC
is stored only: no exec lifecycle exists to consume it. Record-lock requests
explicitly report unsupported; unknown commands and bad arguments are rejected.

[x] Preserve the architecture-independent MINIX distinction between per-fd
and per-filp state using bounded static arrays, without changing existing
file/message/process layouts. Code and literals remain in internal SRAM.
Clean warning-free cross-build, all 25 host scripts and ELF/image/whitespace
checks pass. Tests cover minimum descriptor bounds and occupied slots,
high-bound/full-table exhaustion, shared vs independent flags, ignored flag
bits, dup/dup2 self and replacement, shared seek offsets, close/reuse over
12 cycles for regular files and directories, and invalid request/fd precedence.
Existing shell/MEM tests exercise tail through the new production F_DUPFD path.
_iram_end=0x40374314, _iram_ext_end=0x40384778, _stack_top=0x3fcdae30.
cp32_fd_fcntl=0x4038229c, cp32_fd_dup=0x40381c50, and the tail caller are in
extended IRAM. The low IRAM endpoint is unchanged.

[x] User-flashed image-76 serial capture confirms markers
[FEATURE MINIX-FCNTL 76]1 and [TEST MINIX-FCNTL 76], valid data/BSS sentinels,
aligned stack and all CORE checks equal to 1. tail boot/double prints the
expected last ten lines ending DOUBLE INDIRECT READ OK through the production
F_DUPFD path. ls boot/large lists dot, dot-dot and readme through the indirect
directory path. RAM disk and MM alloc/release both report result=0. No exception
appears in the supplied capture. Selected evidence is saved in
docs/hardware/minix-fcntl-v76.log.

[ ] Remaining hardware coverage: repeated tail/descriptor reuse, other tail
paths, cmp and flag operations beyond the normal F_DUPFD path are not shown
in this capture; their coverage remains host-side. No exec or record-locking
support is claimed. Flashing remains reserved for the user.

## MINIX directory-stream library — image 77

[x] Port the responsibilities of MINIX lib/posix/_opendir.c, _readdir.c,
_closedir.c, _rewinddir.c and lib/other/_seekdir.c, telldir.c into matching
CP32 library directories. cp32_opendir/readdir/closedir own the descriptor;
seekdir/telldir/rewinddir manage its logical byte position. Opening validates
the descriptor with fstat, sets CLOEXEC and NONBLOCK through fcntl, and closes
on every failure before publishing the stream. The flags do not add an exec
lifecycle or blocking-device support.

[x] Adapt MINIX's malloc-backed buffered DIR to a caller-owned, explicitly
initialized CP32 stream with no read-ahead allocation. Valid telldir positions
are aligned byte offsets; invalid/overflowing seeks preserve the position.
The supported MINIX V2 fixed 14-byte names still use FS endian/allocation/name
validation. FLEX directories and the POSIX DIR/errno/user-syscall ABI remain
outside this change. A stream must not be copied or its owned fd manipulated
externally. Error/EOF leaves the caller's entry unchanged; successful close
invalidates the stream, so repeated close cannot close a reused descriptor.

[x] Move normal shell ls onto opendir/readdir/closedir. Directory flags now
run through the production fcntl path as well as host tests. Preserve listing
text, failure reporting and all prior filesystem/keyboard/USB functionality.
Add library sources and header dependencies to the existing bare-metal Makefile;
no runtime migration, process/frame layout change or diagnostic probe.

[x] Clean warning-free cross-build, all 26 host test scripts, ELF/image and
whitespace checks pass. The new tests compile the production library and FS,
cover both byte orders, two independent streams, flags, full-table exhaustion,
failed/repeated opens, double-close with fd reuse, EOF/output preservation,
seek/tell/rewind including invalid offsets, and indirect entries after deleted
slots. Inject short I/O at every disk read in opendir (including fstat) and
prove all eight descriptors remain available afterward. Existing shell/MEM
regressions test production ls and error cleanup on the new stream path.
_iram_end=0x40374314, _iram_ext_end=0x403849fc, _stack_top=0x3fcdb0d0.
All six library routines and shell ls are in extended IRAM with internal-SRAM
literals/callees; low IRAM remains unchanged. opendir=0x403846e0,
readdir=0x403847d8, closedir=0x40384854.

[x] User-flashed image-77 hardware capture saved verbatim in
docs/hardware/minix-dirstream-v77.log. Markers [FEATURE MINIX-DIRSTREAM 77]1
and [TEST MINIX-DIRSTREAM 77] identify the image. Data/BSS sentinels and stack
alignment pass, and all CORE checks report 1. Root ls and ls boot/large return
the expected entries through the stream library. ls readme reports the expected
directory error 8. Subsequent tail boot/double prints the last ten lines ending
DOUBLE INDIRECT READ OK; disk and MM checks both return 0. IRQ count reaches
5000 with unknown=0 and clock-msgs=713. No exception appears in this capture.

[ ] Remaining hardware coverage: repeated listings/descriptor exhaustion,
ls missing and seek/tell/rewind are not exercised in this capture. They remain
host-tested only. Passing commands after ls readme show continued operation,
not proof of leak-free prolonged reuse. Flashing remains the user's responsibility.

## Range-safe numeric conversion — image 78

[x] Compare MINIX lib/ansi/strtol.c and lib/other/errno.c. Complete the CP32
strtol range/error behavior and add its already-declared strtoul counterpart.
Both use a shared unsigned cutoff/remainder parser for bases 2..36 and base-0
inference. Preserve ASCII whitespace/sign handling, stop at the first invalid
digit, continue consuming digits after overflow, saturate at the appropriate
signed/unsigned limit and report ERANGE. Invalid bases report EINVAL. No-digit
conversion leaves endptr at the original input. A hexadecimal prefix requires
a following hex digit; bare 0x consumes only its valid leading zero. This
intentionally avoids the reference implementation's permissive bare-prefix
edge behavior and signed-overflow assumptions.

[x] Preserve ESP32-S3/MINIX 32-bit long limits using the project limits header,
including during 64-bit host tests. Negative unsigned conversions wrap at
ULONG_MAX; LONG_MIN is returned without overflowing signed negation. Successful
conversion preserves errno. Add the freestanding errno storage declared by the
existing header. This is shared kernel-library state for current boot-time
callers, not per-process/TLS errno or a completed user libc ABI. No hosted
ctype, allocation, IDF API or hardware behavior is introduced.

[x] Harden the existing kernel env_parse path: clear errno before conversion
and reject conversion errors before publishing a parameter, even when its
allowed maximum is LONG_MAX. Check errno as nonzero because library errno
values are positive while kernel error constants use MINIX's negative convention.
The environment-parser tests now link CP32's real strtol instead of the host's.
No manual runtime probe or shell command was added.

[x] Clean warning-free cross-build, all 26 host scripts, ELF/image and
whitespace checks pass. Conversion tests run with undefined-behavior sanitizer
and cover signed/unsigned boundaries in all bases 2..36, over/underflow,
leading zeros, long overflow strings, whitespace/sign/no-digit cases, invalid
bases, incomplete hex prefixes, endptr and stale errno. Kernel tests prove
boundary values work and overflow cannot be accepted or overwrite the result.
_iram_end=0x403741e4, _iram_ext_end=0x40384c78, _stack_top=0x3fcdb350.
strtol=0x4038494c, strtoul=0x403849a8 and their helpers are in extended IRAM;
errno is in BSS at 0x3fcb3344. Low IRAM shrinks because strtol moves into the
ordinary-runtime region; all literals/callees remain internal SRAM.

[x] User-flashed image-78 hardware regression passes in the supplied capture.
[FEATURE MINIX-STRTOL 78]1 and [TEST MINIX-STRTOL 78] identify the image.
Data/BSS sentinels and stack alignment pass; all CORE checks report 1.
ls boot/large returns the expected entries, tail boot/double prints the last
ten lines ending DOUBLE INDIRECT READ OK, and disk/MM both return result=0.
No exception appears. CLOCK_TASK text is split by interrupt diagnostics;
subsequent CLOCK receipt markers show continued operation. Selected evidence
is saved in docs/hardware/minix-strtol-v78.log.

Numeric conversion boundaries and environment error handling remain host-tested
only; these commands validate the image regression, not those conversion paths.
Flashing remains reserved for the user.

## MINIX tail line/byte counts — image 79

[x] Port regular-file count semantics from MINIX commands/simple/tail.c:
-n count selects lines, -c count selects bytes; unsigned/negative counts
select the end and +N selects the start (1-based, historical +0 equals +1).
Unsigned/negative zero selects EOF. The existing bare filename defaults to
the last ten lines. Support -- before an option-like filename. Reject malformed
counts, unsupported options and signed-long overflow without opening a file.
Follow mode, standard input, obsolete syntax and a separate user executable
remain outside this kernel-linked command implementation.

[x] Use the production strtol from image 78, checking errno without depending
on the kernel/library error-sign convention. Handle LONG_MIN magnitude without
signed overflow. Use bounded 64-byte forward/backward reads and direct seeks
for byte counts; clamp byte positions at EOF. Preserve the fstat/dup/fcntl and
shared-offset scan path, descriptor cleanup, and normal output formatting.
Xtensa freestanding constraints require no stdio stream, dynamic line buffer,
large stack object or hosted utility runtime. Existing no-option behavior is
unchanged, including final-newline handling.

[x] Clean warning-free cross-build, all 26 host scripts, ELF/image and
whitespace checks pass. Shell/MEM tests link the actual target-width CP32
strtol/errno and exercise signed line/byte counts, +0/+N, zero, counts beyond
EOF, LONG_MIN/LONG_MAX, malformed/overflow counts, --, whitespace, default
behavior, missing-file/directory errors, and unterminated lines spanning
64-byte windows. Repeated invalid options and fault injection at every read
in the forward-line path are followed by successful commands to check cleanup.
_iram_end=0x403741e4, _iram_ext_end=0x40384f90, _stack_top=0x3fcdb690.
Tail parsing/scanning and strtol remain in extended IRAM; the low IRAM
endpoint is unchanged. No diagnostic-only trigger or probe was introduced.

[x] User-flashed image 79 confirms tail -n 1 boot/double, tail -n +2
readme, tail -c 3 boot/double and tail -n 0 readme return the expected
output. Startup and CORE checks pass, with no exception in the capture.
Full evidence: docs/hardware/minix-tail-count-v79.log. Overflow rejection
and the remaining count boundaries are host-tested only. The user reports
an incorrect LCD plus glyph; serial input and +2 parsing work correctly.

## LCD plus glyph — image 80

[x] Add the missing + bitmap to glyph_scaled; previously it used the
fallback pattern. MINIX console.c out_char stores printable character codes
for the PC display font; CP32 rasterizes characters on the SPI LCD instead.
Preserve the character byte, cell size, cursor movement and batched painting.
The existing font command now includes a plus sample.

[x] Add an independent pixel-model regression for the cross, black margins
and row gap. Clean warning-free build and all 26 host test scripts pass;
ELF sections and segments inspected. _iram_end=0x40374208,
_iram_ext_end=0x40384f9c, _stack_top=0x3fcdb690.

[x] User-flashed image 80 verified on 2026-09-28: user confirms the LCD
plus is correct; font prints all samples and tail -n +2 readme prints the
expected second line. Startup and all CORE checks pass; no exception appears.
Selected evidence: docs/hardware/lcd-plus-v80.log.

## MINIX head — image 81

[x] Port first-line selection from minix-2.0.0/src/commands/simple/head.c:
default ten lines and historical -N positive decimal count. Also accept -n N
and -- for consistency with the shell's tail interface. Reject missing,
zero, signed, malformed and overflowing counts before opening files.
Only one regular file is supported; stdin, multiple-file headers and a
standalone user executable remain unported.

[x] Reuse descriptor ownership and the cat/tail display path with a head
mode. Stop output at the requested newline or EOF; never issue another read
after reaching the limit. Existing 64-byte reads may read ahead within the
last chunk, but the command closes its private descriptor. Preserve bounded
stack use, error cleanup and existing text sanitization/CRLF formatting.
Unlike MINIX's stdio implementation, Xtensa uses freestanding kernel-linked
helpers, without FILE streams, allocation or a hosted runtime.

[x] Clean warning-free cross-build and all 26 host test scripts pass. Tests
cover default ten-line cutoff, both count syntaxes, whitespace/--, long
lines across 64-byte reads, unterminated and empty files, counts beyond EOF,
invalid/overflow counts, directory/path errors, repeated calls and injected
read failures followed by successful commands. Existing cat/tail tests pass.
ELF sections/segments inspected: _iram_end=0x40374208,
_iram_ext_end=0x403851fc, _stack_top=0x3fcdb920;
cp32_shell_head=0x40378ed8 in extended IRAM. Low IRAM endpoint unchanged.

[x] User-flashed image 81 passes head readme, head -1 readme and
head -n 2 readme with expected output. Startup/CORE checks pass; IRQ count
5000 reports unknown=0 and clock-msgs=777, with no exception in the capture.
Full evidence: docs/hardware/minix-head-v81.log. Default ten-line cutoff
on longer files, invalid options and error cleanup remain host-tested only.

## MINIX wc — image 82

[x] Adapt minix-2.0.0/src/commands/simple/wc.c to the existing shell:
wc [-lwc] [--] filename. Default output is lines, words, bytes and pathname;
combined/repeated flags select columns in that fixed order. Compact spacing
suits the LCD. One regular file only; stdin, multiple-file totals, separate
option groups and a standalone user executable are not implemented.

[x] Use bounded 64-byte descriptor reads, retaining word state between
chunks. Count raw bytes before display sanitization, ASCII whitespace word
boundaries, and LF lines. Intentional corrections to the MINIX 2 reference:
count a final word without trailing whitespace, and do not count form feed
as a line. All counters are unsigned 32-bit and bounded by file size.
Xtensa uses no hosted stdio, dynamic allocation or large automatic buffer.
Close the descriptor on all read outcomes; publish no partial counts on error.

[x] Clean warning-free build and all 26 host scripts pass, including tests
for option combinations/order, repeated flags, --, empty files, missing paths,
directories, malformed options, long words spanning chunks, unterminated
words, all six whitespace bytes, NUL/high bytes and injected read failures
followed by successful commands. ELF sections/segments inspected:
_iram_end=0x40374208, _iram_ext_end=0x40385598, _stack_top=0x3fcdbd00.
cp32_shell_wc=0x40378c9c is in extended IRAM; low IRAM endpoint unchanged.

[x] User image-82 capture confirms wc readme = 2 8 61, -l = 2,
-wc = 8 61, boot/double = 11 lines and boot/indirect = 225 lines. ls boot
also succeeds. IRQ 5000 reports unknown=0, clock-msgs=825; no exception.
Full capture: docs/hardware/minix-wc-v82.log. Error cases remain host-tested.

## Application execution foundation — image 83

[x] Audit application prerequisites against MINIX mm/exec.c and crtso.s.
Record the ordered loader/runtime/lifecycle work in docs/application-execution.md.
MM has allocation/release only; commands still execute inside the kernel.

[x] Add src/mm/exec.c stack staging helper: argc, argv NULL, envp NULL,
32-bit little-endian relocated string pointers, 16-byte aligned SP, up to
32 combined vector entries and a 4096-byte staging region. Bounded scans,
address-overflow checks and a validation pass precede any writes. Trusted
MM-owned vectors only, with documented non-aliasing requirements. This adapts
MINIX stack pointer patching to Xtensa; it neither changes process state nor
loads executable code. No diagnostic trigger or fake application was added.

[x] New tests/mm host regression covers layout, relocation, empty vectors,
alignment, malformed/null/oversized inputs, address wrap, unchanged buffers
on error and writes restricted to the selected stack region. All 27 scripts
and a clean cross-build pass. ELF sections/segments checked: _iram_end=0x40374208,
_iram_ext_end=0x40385870, _stack_top=0x3fcdbfd0;
cp32_exec_stack=0x40384f80 in extended IRAM.

[ ] Execution integration and hardware validation remain pending. Identity
[FEATURE EXEC-STACK 83]1 / [TEST EXEC-STACK 83] distinguishes this build.
There is no new application command yet; boot and existing shell commands
can provide regression evidence only. The stack builder is host-tested,
not exercised by production execution. Flashing remains with the user.

## Hello executable contract — image 84

[x] Adapt MINIX mm/exec.c read_header responsibility to fixed Xtensa ELF32.
Add MM image validator with exact-read callback and unchanged output on failure.
Reject wrong architecture/format, malformed program headers, invalid flags,
size/address/offset overflow, overlapping file payloads and invalid entry.
No target memory is written and no process is made runnable.

[x] Define one application slot using the existing D/IRAM mapping: RX code
403d8000..403dc000 (data alias 3fce8000..3fcec000), data/BSS
3fcec000..3fcef000, stack 3fcef000..3fcf0000. Kernel linker now asserts
_stack_top <= 3fce8000. Runtime alias copying/execution remain unverified.

[x] Add separate make hello target, call0 crt0 and hello C artifact. Entry
uses the prior argc/argv/envp stack and a versioned trusted write/exit callback
table. No kernel bridge or application launch exists yet. hello.elf has no
undefined symbols; entry 403d8000, RX file/memory 156 bytes, RW file 32 bytes,
RW memory 36 bytes (4 bytes BSS). Cross-disassembly confirms call0 entry flow.

[x] Clean kernel/application build and all 28 test scripts pass. Validator
runs against the actual hello ELF plus malformed/truncated/overflowing inputs
and injected reader failures; host hello verifies greeting and initial BSS.
ELF section/segment checks: _iram_end=40374208, _iram_ext_end=40385c80,
_stack_top=3fcdc3e0; cp32_image_read=40385268 in extended IRAM.

[ ] Hardware execution pending. Identity [FEATURE EXEC-IMAGE 84]1 and
[TEST EXEC-IMAGE 84] immediately before idle. No new shell command; existing
commands validate kernel regression only. Images 83/84 have no supplied
hardware execution evidence. Built but not flashed. Next integrate segment
copy/zeroing, package hello, and implement process startup/write/exit lifecycle.

## Segment staging and runtime stack reservation — image 85

[x] User image-84 capture confirms boot, all CORE checks, ls and ls boot.
hello reports unknown, as expected before command/lifecycle integration.
No exception appears. This is kernel regression evidence, not application
execution evidence; the image validator was not invoked on hardware.

[x] Implement cp32_image_load as the MINIX exec load_seg/BSS-zeroing stage.
Validate the full metadata first, then clear and fill inactive 16K code and
12K data buffers using bounded 64-byte reads. A payload read failure clears
both regions; output metadata publishes only on success. Caller must own an
inactive slot and stable, nonaliasing source. No target addresses, instruction
synchronization or runnable process state are changed by this helper.

[x] Correct image-84's incomplete kernel/application overlap assertion.
main initializes task/server stacks beyond the 32K boot stack, through
_stack_bottom + 0x13000 (LOW_USER=2). Reserve those bytes in .task_stacks,
keep the boot SP unchanged, and assert _runtime_stack_end <= 0x3fce8000.
Configuration guards require reservation review if process counts increase.
The application slot has never been written by the production path.

[x] Clean kernel/hello builds and all 28 host scripts pass. Real hello ELF
and synthetic images are staged; verify payload bytes, zero BSS/tails,
guard bytes, unchanged output on failure, each header/payload read failure,
clearing after partial copy and successful reload. ELF inspection:
_iram_end=40374208, _iram_ext_end=40385df4, _stack_top=3fcdc550,
_runtime_stack_end=3fce7550, cp32_image_load=403855fc. Remaining gap to
application code's data alias: 0xab0 bytes. Packaging must account for this
small margin; the linker now rejects overlap with runtime stacks.

[ ] Hardware validation pending for image 85, identified by
[FEATURE EXEC-LOAD 85]1 and [TEST EXEC-LOAD 85]. Built but not flashed.
No hello command yet: next implement filesystem packaging, inactive process
ownership, instruction synchronization, write/exit bridges and return to shell.
The load helper is host-tested only, not called by the production MM loop.

## Packaged hello file — image 86

[x] Package actual cross-linked hello.elf at /boot/hello, inode 7, mode
0100555, direct zones beginning at 30. Retain existing filesystem entries,
indirect fixtures and reserved final diagnostic sector. Reject empty or
larger-than-seven-zone payloads. The default firmware make target now builds
hello before generating the disk, avoiding stale or absent application bytes.

[x] Link a compact stripped ELF with four-byte segment alignment (-n/-s),
validated by the same production image parser. Current file size is 916 bytes;
entry remains 403d8000, with 156 code bytes, 32 initialized data and 4 BSS.
Use hello.map for symbols; kernel debug information remains enabled.

[x] Encode boot disk as packed nonzero runs plus offset/length records.
Provisioning resets the RAM disk then reconstructs runs. This preserves the
exact disk bytes while removing zero gaps from kernel rodata. No heap size
reduction or application-slot movement. MINIX directory/inode allocation
rules follow the existing original V2 image generator.

[x] Clean build and all 29 host scripts pass. New integration test exercises
actual generated provisioning, normal FS descriptor reads/stat, byte-for-byte
ELF comparison and image loading/BSS zeroing. Sparse round trips cover no
application, one-byte and seven-zone payloads, plus oversized rejection.
Real ELF integration requires the cross-built artifact; firmware build creates
it automatically. _iram_end=40374208, _iram_ext_end=40385e44,
_stack_top=3fcd7c40, _runtime_stack_end=3fce2c40. Kernel-to-application
margin is now 0x53c0 bytes (21440), without reducing the heap.

[ ] Hardware pending: [FEATURE HELLO-FILE 86]1 / [TEST HELLO-FILE 86].
Built but not flashed. Run ls boot (now includes hello), stat boot/hello
(916 bytes, regular inode 7), wc -c boot/hello (916 boot/hello), then disk
and mm. hello is still not a launch command. Remaining next step: process
ownership/context installation, runtime instruction alias copy/synchronization,
write/exit bridge and shell wait/resume. No application execution is claimed.

## First foreground hello execution — image 87

[x] Image-86 hardware confirms /boot/hello listing, inode 7 size 916 and
wc byte count 916. Startup/CORE checks pass; no exception appears. Selected
evidence: docs/hardware/hello-file-v86.log.

[x] Wire hello shell command to load /boot/hello through descriptors, copy
segments into the reserved SRAM slot, zero stack, and build argc/argv/envp
using only its top 512 bytes. Preserve >3K for C, IPC and interrupt frames.
Use memw/isync before publishing the initial call0 context. Initialize all
registers/bookkeeping, PC, aligned SP/a1/a15, PS=0x100 and service pointer.
Application endpoint LOW_USER+1 is dedicated and must be free before launch.

[x] Trusted write/exit callbacks use SENDREC to the waiting FS shell. FS
bounds output to 256 bytes in the application data/stack region, formats it
through normal serial/TTY output, and replies. Exit leaves the child blocked
waiting for a reply; FS verifies that state, reaps the descriptor without
resuming it, resets its billing target and returns to the prompt. Single
foreground application only, no protected user ABI, general exec, fork, or
application-fault containment. The next launch reloads and zeroes the slot.

[x] Reference behavior: MINIX mm/exec.c load_seg/initial stack publication
and exit/parent-wait responsibility adapted to the existing CP32 scheduler
and IPC. ESP32-S3 SRAM aliases follow existing linker policy, corroborated by
Espressif soc/esp32s3 memory_layout.c (same-order I/D buses). No ESP-IDF runtime
introduced. Actual instruction execution/synchronization still needs hardware.

[x] Clean build and all 30 test scripts pass. New production lifecycle model
covers fresh-context publication, 20 launches/reaps, bounded output and invalid
requests, load/stack failures, parent ownership and billing reset. ELF/loader,
BSS/argument tests and existing scheduler/IPC suites also pass. Model stubs
hardware boundaries and IPC delivery; it does not execute Xtensa instructions.
_iram_end=40374208, _iram_ext_end=403863c0, _runtime_stack_end=3fce3280;
cp32_application_run=40378048; services remain in internal SRAM.

[x] Image 87 hardware: two hello launches print the greeting and exit=0,
with the shell accepting subsequent commands; disk and MM return result=0.
Startup and all CORE checks pass. This confirms the first trusted application
load/start/write/exit path and repeated launch on this hardware. Selected
capture: docs/hardware/hello-run-v87.log. The user reports the missing LCD !
glyph; serial output is correct. Fault isolation/general exec remain absent.

## LCD exclamation glyph — image 88

[x] Add ! to glyph_scaled and the existing font command. MINIX console.c
out_char passes printable character codes to the PC font; CP32 must render
them in software on the LCD. Preserve character bytes, text-cell size,
cursor/batching behavior and application output. Only the missing bitmap
previously fell through to the fallback pattern.

[x] Pixel-model regression checks the vertical stem, separated dot, margins
and row gap. Clean warning-free build, all 30 test scripts and ELF layout
checks pass. _iram_end=4037422c, _iram_ext_end=403863cc,
_stack_top=3fcd8290, _runtime_stack_end=3fce3290.

[ ] LCD appearance pending: [FEATURE LCD-BANG 88]1 and [TEST LCD-BANG 88]
immediately before idle. Built but not flashed. Run font or hello and check !.

## Application arguments — image 89

[x] Image-88 capture shows font samples, cd boot and successful hello/exit=0.
Full capture: docs/hardware/lcd-bang-v88.log. LCD ! appearance is not provable
from serial alone; no explicit visual confirmation was supplied.

[x] Pass shell arguments through the production application API and existing
MINIX-style argc/argv/envp stack builder. Replace the hardcoded one-element
argv with caller-owned trusted vectors, copied before runnable publication.
Preserve Xtensa crt0's register/stack contract and the 512-byte argument budget.
Shell accepts up to eight whitespace-separated arguments within its existing
63-byte line limit. No quoting/expansion. hello prints each received argument
via the same bounded IPC write service; plain hello preserves its greeting.

[x] Clean build and all 30 test scripts pass, including new shell parsing
coverage for spaces/tabs, no args, maximum/too-many args, overlong input,
load error/descriptor cleanup. Lifecycle tests verify passed vector contents;
hello tests verify complete argument output. Prior stack relocation and ELF
provisioning/loading tests continue to pass. hello.elf is now 1184 bytes.
ELF endpoints: _iram_end=4037422c, _iram_ext_end=40386564,
_runtime_stack_end=3fce3590, all below application reservations.

[ ] Hardware pending: [FEATURE HELLO-ARGV 89]1 / [TEST HELLO-ARGV 89].
Built but not flashed. Try hello one two: greeting, arg: one, arg: two,
Hello exit=0. Then hello with no arguments and disk/mm regression checks.

## Pathname application launch — image 90

[x] Latest user image-89 capture confirms hello and hello um dois: correct
argument output, exit=0 and resumed shell. This supersedes the prior image-89
hardware-pending note; maximum arguments and failure paths remain host-tested.

[x] Add run path [up to 8 arguments] using cwd-relative/absolute resolution.
Share tokenization and loading with the existing hello shortcut. Follow MINIX
mm/exec.c's path/permission/header ordering while retaining the current trusted
single-slot service: reject nonregular files through open_file, require at least
one execute bit, then validate/load ELF. No UID/GID credential checks or PATH
search yet. Close descriptors on stat, permission and load failure. Derive the
process display name from argv[0]'s basename; preserve argument bytes and signed
exit status. No new privilege or concurrent execution claim.

[x] Package a separately linked /boot/echo at inode 8, zones 37..43. It uses
the same call0 startup/linker contract, emits arguments separated by spaces and
a final newline, and checks BSS on each launch. This is the basic behavior of
MINIX commands/simple/echo.c; -n and buffered stdio are not implemented. Correct
the stale shared ABI comment now that its write/exit bridge is operational.

[x] Clean kernel/application build and all 30 host scripts pass. Shell models
cover both path forms, the hello shortcut, count limits, execute-bit denial,
missing/stat/load failures, descriptor cleanup/retry and signed status. Lifecycle
model alternates process names across 20 launches. Production FS integration
loads both real ELF payloads into the same host buffers and verifies exact file
bytes, mode, segment contents and cleared BSS/tails. Packaging tests cover both
seven-zone slots and retain the diagnostic sector. Echo host tests cover empty
args, literal arguments, write failure and repeated entry without BSS reset.

_iram_end=4037422c, _iram_ext_end=40386744, _runtime_stack_end=3fce3cc0;
hello.elf=1184 bytes, echo.elf=1108 bytes. The fixed application reservation is
unchanged. Documentation-only review estimates remain a snapshot of image 89.

[ ] Hardware pending: [FEATURE APP-PATH 90]1 / [TEST APP-PATH 90] immediately
before idle. Built but not flashed. From / run:
run /boot/hello one two; run /boot/echo one two (one two, Application exit=0);
cd boot; run echo again; run missing (Cannot open executable);
run readme (File is not executable); run hello recovered; hello; disk; mm.
These validate sequential programs, cwd lookup, permission rejection and recovery.
Malformed-image tests remain host-only; no test-only executable is added to disk.

## Shared Xtensa exec context — image 91

[x] Image-90 hardware confirms run /boot/hello one two, run /boot/echo one two,
and run echo again after cd boot, each exiting with status 0. IRQ 5000 reports
unknown=0 and clock-msgs=756. Full capture: docs/hardware/app-path-v90.log.
Missing/nonexecutable rejection and malformed ELF recovery remain host-only.

[x] Add kernel/context.c:cp32_exec_frame and use it from application launch
and legacy SYS_EXEC. MINIX exec resets machine context for the replacement
image; Xtensa requires a1/a15 consistent with SP, call0 a2 argument/result,
initial RFE PS=0x100, and cleared SAR/loop/general state. Reject null PC or
zero/misaligned SP without mutation. Placement and map policy stay with caller;
the helper does not change runnable state or confer memory protection.

[x] SYS_EXEC accepts MM requests only and requires an existing receiver,
rejecting free/sending/runnable targets before frame mutation. Clear obsolete
blocked-frame fields and message pointer, reset alarm and bound name copying;
publish ready only after initialization. Retain trace-stop policy. Correct
SYS_FORK child result from a1 (stack pointer) to a2 (call0 result). This does
not finish fork bookkeeping/map cloning or establish a general MM exec API.

[x] Clean build, all 31 scripts and ELF section/segment checks pass. New
production-handler tests check register initialization, unchanged-on-invalid
input, caller/target rejection, stale receive-frame cleanup, name termination,
ready publication, tracing and preserved fork stack/a2 result. The lifecycle
model uses the actual shared initializer across repeated launches.
_iram_end=4037422c, _iram_ext_end=4038682c, _runtime_stack_end=3fce3dd0;
cp32_exec_frame=40378000 in extended IRAM. No linker region or assembly/frame
layout change. No runtime test trigger or diagnostic probe added.

[ ] Hardware pending: [FEATURE EXEC-CONTEXT 91]1 / [TEST EXEC-CONTEXT 91].
Built but not flashed. Run hello, run /boot/echo one two, then hello again,
disk and mm. This validates the shared initializer through the working launcher;
legacy SYS_EXEC/FORK remain host-tested only and are not exposed as shell calls.


## APP-EXIT 92 — explicit termination and exit status (2026-09-29)

Image 91 hardware result supplied by the user: CORE checks pass;
`hello one two`, `run /boot/echo one two`, and `hello` exit successfully;
`disk` and `mm` report result=0. This validates the shared frame initializer
through the foreground launcher, not legacy SYS_EXEC/FORK.

MINIX reference: src/mm/forkexit.c do_mm_exit/mm_exit suppresses the reply to
an exiting child and retains an eight-bit exit status. CP32 keeps its existing
trusted call0 callback/SENDREC bridge and fixed slot; the parent now reports
status & 255, directly rather than as a POSIX wait word. The child remains
blocked and is reaped before another image may reuse its slot.

`hello --exit N` invokes the exit callback directly, without a greeting or
return through main. Decimal 0..65535 is accepted; malformed/out-of-range
arguments print usage and return 2. Ordinary hello arguments are unchanged.
Host tests exercise explicit exit via a nonreturning modeled callback, parser
boundaries, unsigned/signed status normalization and repeated production reaping.

Hardware pending: [FEATURE APP-EXIT 92]1 / [TEST APP-EXIT 92].
Try hello --exit 7, hello --exit 263 (both report 7), hello --exit 65535
(reports 255), hello --exit 65536 (usage and 2), then hello, run /boot/echo ok,
disk and mm. No flashing performed. Fault recovery, cancellation, general MM
exit/wait, signals and resource ownership remain unfinished.

Build validation: clean cross-build and all 31 host scripts pass, without
compiler warnings. ELF section/segment checks pass: _iram_end=4037422c,
_iram_ext_end=4038682c, _runtime_stack_end=3fce4000, below app alias 3fce8000.


## APP-ENV 93 — initial application environment (2026-09-29)

Image 92 hardware passed explicit exits 7, 263 -> 7, 65535 -> 255 and
invalid 65536 -> usage/2, followed by hello, echo and disk/MM success.
Full capture: docs/hardware/app-exit-v92.log.

MINIX src/mm/exec.c installs arguments and environment in the new process
stack. CP32 now supplies HOME=/, PATH=/boot and USER=root through its existing
bounded stack builder. Xtensa crt0 already computes envp after argv's NULL
and passes it as the third call0 C argument. Strings and vector entries are
copied into application SRAM on every launch, rather than exposing pointers
to the kernel's environment. The 512-byte startup budget and 16-byte stack
alignment are preserved; remaining stack space is unchanged.

hello --env prints the received environment. This is a fixed bootstrap policy,
not mutable shell state, permission enforcement, PATH command search or full
execve inheritance. Applications remain trusted and share address space.
Tests cover loader environment selection, vector pointers/terminators, all
nine permitted arguments, fresh copies after mutation, populated/empty envp,
and existing exit/relaunch behavior.

Hardware pending: [FEATURE APP-ENV 93]1 / [TEST APP-ENV 93]. Try hello --env,
run /boot/hello --env, hello one two, hello --exit 7, hello --env, disk and mm.
Expected environment: HOME=/, PATH=/boot, USER=root, followed by exit=0.
Flashing remains with the user.

Validation: clean build and all 31 host scripts pass without compiler warnings.
ELF section/segment checks pass: _iram_end=4037422c, _iram_ext_end=40386830,
_runtime_stack_end=3fce41e0, below the application alias at 3fce8000.


## SHELL-EXEC 94 — direct external commands (2026-09-29)

Image 93 hardware confirms hello --env and run /boot/hello --env receive
HOME=/, PATH=/boot, USER=root, including relaunch after exit 7. Arguments and
disk/MM checks pass. Full capture: docs/hardware/app-env-v93.log.

MINIX reference: commands/ash/exec.c shellexec searches PATH for names without
slashes and executes slash-containing names directly. CP32 now dispatches
unmatched shell commands through its proven bounded foreground loader. Builtins
retain priority; the fixed bootstrap PATH has one directory, /boot. Explicit
run still resolves its argument against cwd. No environment mutation, general
PATH list parsing, quoting, pipes or separate user shell is implied.

The same ELF validation, execute-mode check, argument limits, blocking wait,
exit and reap path are reused. No architecture/frame/assembly change: this is
shell-side selection of the existing trusted call0 application path. Tests
cover bare-name lookup from another cwd, relative/absolute slash paths,
missing/nonexecutable errors and descriptor closure, alongside prior regressions.

Hardware pending: [FEATURE SHELL-EXEC 94]1 / [TEST SHELL-EXEC 94].
Try echo one two, /boot/hello --env, cd boot, ./echo again, cd /, nosuch,
echo recovered, hello --exit 7, disk and mm. No flashing performed.

Validation: clean build, all 31 host scripts and ELF section/segment checks
pass, with no compiler warnings. _iram_end=4037422c, _iram_ext_end=4038687c,
_runtime_stack_end=3fce4240 remain within their reserved regions.


## SHELL-ARGV 95 — quoted application arguments (2026-09-29)

Image 94 hardware passed echo, /boot/hello --env, ./echo after cd, unknown
command recovery, exit 7 and disk/MM checks. Capture: docs/hardware/shell-exec-v94.log.

MINIX reference: commands/ash/parser.c quote handling preserves quoted word
boundaries and removes quoting syntax. CP32 implements bounded in-place word
decoding for application launch only: single/double quotes, empty words,
adjacent quoted/unquoted fragments and backslash escapes. In double quotes,
backslash is removed before quote, backslash, dollar or backtick; otherwise it
is literal. No expansions or command operators are added. Other builtins keep
their existing parsers. Input remains 63 characters and at most eight app args.

Invariant: decoding never grows its buffer, rejects syntax/argument overflow
before opening a file, and passes ordinary strings through the existing SRAM
stack-copy and call0 startup path. No kernel frame or hardware changes.
Host tests cover spaces, empty strings, concatenation, escapes, malformed input,
argument exhaustion and rejection without a file open or process launch.

Hardware pending: [FEATURE SHELL-ARGV 95]1 / [TEST SHELL-ARGV 95]. Try
hello "one two" "", echo one\ two, hello 'unfinished, echo recovered,
hello --env, disk and mm. Flashing remains with the user.

Validation: clean build, all 31 host scripts and ELF section/segment checks
pass. _iram_end=4037422c, _iram_ext_end=403869e0,
_runtime_stack_end=3fce43c0 remain within reserved regions.


## LCD-QUOTES 96 — quote and backslash glyphs (2026-09-29)

Image 95 serial output confirms quoted/empty arguments, escaped space,
unclosed-quote rejection, recovery, environment and disk/MM checks. User
reports double quote, apostrophe and backslash rendered incorrectly on LCD.
Capture: docs/hardware/shell-argv-v95.log.

Cause: glyph_scaled had no explicit glyphs for these characters and used
its placeholder pattern fallback. Add top-aligned single/double quote strokes
and a backslash diagonal opposite the existing slash. Extend font samples.
Pixel-model tests check all pixels, spacing, row gap and cursor advancement.

This is Cardputer-specific rendering, not a change to MINIX character/TTY
semantics. Preserve byte values, keyboard mapping, shell parsing, 15x11 cell
layout and existing SPI transport; no new hardware behavior is assumed.

Hardware pending: [FEATURE LCD-QUOTES 96]1 / [TEST LCD-QUOTES 96]. Run font
and visually inspect quotes and backslash, then hello "one two" "" and
echo one\ two. Build/pixel evidence does not establish physical LCD success.
Flashing remains with the user.

Validation: clean build, all 31 host scripts including glyph pixel tests,
and ELF section/segment checks pass without compiler warnings.
_iram_end=40374298, _iram_ext_end=403869f8, _runtime_stack_end=3fce43f0.


## APP-PID 97 — process identity and short executable reads (2026-09-29)

User confirms image 96 font looks correct on LCD. Serial capture confirms
quoted/empty arguments, escapes and recovery after malformed input:
docs/hardware/lcd-quotes-v96.log.

MINIX mm/forkexit.c allocates PIDs separately from process slots, wraps at
30000 and avoids live identities. CP32 now allocates 100..30000, skips live
process PIDs, and publishes the chosen identity with the new frame under the
scheduler lock. The reserved range avoids bootstrap process identities.
There are no process groups yet; this remains one trusted foreground slot,
not general fork, parent bookkeeping or waitpid.

Application ABI v2 appends getpid after the unchanged write/exit table offsets.
The callback validates the active child and obtains its PID through SENDREC;
the parent responds from the live child metadata. hello --pid prints it.
Bundled hello/echo accept v1/v2; old binaries that require exactly version 1
must be rebuilt for the v2 service table. crt0 offsets and call0 ABI unchanged.

The larger hello exposed short reads at filesystem block boundaries. Fix the
shell's executable reader to accumulate positive reads, rejecting premature
EOF/errors. The filesystem-to-ELF integration test now extracts this actual
production reader rather than maintaining a duplicate. ELF bounds and failed
load cleanup are preserved.

Host tests cover collision avoidance, repeated fresh identities, wrap at
30000, getpid responses in the production launch loop, hello PID formatting,
and actual multi-block ELF loading. Hardware pending: [FEATURE APP-PID 97]1 /
[TEST APP-PID 97]. Try hello --pid twice (100,101 after a fresh boot),
echo ok, hello --pid (103), hello --env, hello --exit 7, disk and mm.
Other successful application launches also consume PIDs. No flashing performed.

Validation: clean build, all 31 host test scripts and ELF section/segment
checks pass without compiler warnings. _iram_end=40374298,
_iram_ext_end=40386b64, _runtime_stack_end=3fce47d0 remain in reserved regions.


## APP-PARENT 98 — bootstrap parent identity (2026-09-29)

Image 97 hardware confirms PID 100,101, echo using 102, then PID 103,
exit 7 and disk/MM success. Capture: docs/hardware/app-pid-v97.log.

MINIX mm/getset.c GETPID returns process PID plus the parent's PID from its
MM parent relationship. CP32's shell is still the kernel-linked FS process;
assign it bootstrap PID 1, leaving IPC endpoint numbers unchanged. Capture
its positive PID in the foreground launch activation before loading. That
activation survives the wait and is discarded on return/reap, avoiding stale
parent identity on the reused child slot. This is not an MM parent table,
init process, reparenting, orphan handling or general waitpid.

ABI v3 appends getppid after getpid, preserving prior field offsets and crt0.
The callback checks active child ownership and uses SENDREC; its response is
the captured parent PID. hello --ppid displays the value. Bundled applications
accept v1..v3; previously compiled versions with strict version checks require
rebuilding. No process structure/assembly/register-frame layout changes.

Host checks cover getppid replies across repeated child slots, application
formatting, legacy PID/exit services and filesystem loading. Hardware pending:
[FEATURE APP-PARENT 98]1 / [TEST APP-PARENT 98]. After boot run hello --pid,
hello --ppid, echo ok, hello --ppid, hello --pid, disk and mm. Expected first
PID 100, PPID always 1 and final PID 104. No flashing performed.

Validation: clean build and all 31 host scripts pass without compiler
warnings. ELF section/segment checks pass: _iram_end=403742ac,
_iram_ext_end=40386be4, _runtime_stack_end=3fce49a0.


## APP-HEAP 99 — bounded per-application sbrk (2026-09-29)

Image 98 hardware confirms PPID=1, successful application execution and disk/MM
checks. PIDs 101 and 105 are correct: initial hello --pip consumed PID 100.
Capture: docs/hardware/app-parent-v98.log.

MINIX mm/break.c validates data growth against stack space. CP32 uses its
fixed 12 KiB data region: heap begins at the 16-byte-aligned end of ELF data/BSS
and may grow up to CP32_APP_STACK, never into the separate 4 KiB stack. ABI v4
appends sbrk(int); returns the old break or (void *)-1, with sbrk(0) querying it.
The callback checks active-child ownership and requests changes through IPC.
Each launch gets a fresh break; failed changes leave it unchanged. Positive
growth is zeroed, including after shrinking. Signed-minimum negative increments
and oversized positive increments are handled without overflow.

No changes to flat memory protection or proc/frame layouts: applications remain
trusted and the entire reserved data window is mapped. This is not malloc/free,
general MM brk syscall dispatch, dynamic address-space allocation or fork.
Bundled apps accept ABI 1..4; older strict-version binaries need rebuilding.

hello --heap checks growth, zeroes, writes, oversized request rejection,
shrink, below-floor rejection and zeroed regrowth. Host tests exercise break
boundaries, INT_MIN, unchanged-on-failure, zeroing extent, repeated launch
reset and application behavior. Hardware pending: [FEATURE APP-HEAP 99]1 /
[TEST APP-HEAP 99]. Try hello --heap twice, hello --pid, hello --ppid,
hello --env, echo ok, disk and mm. Expect Heap grow/shrink OK and exit=0.
No flashing performed.

Validation: clean build and all 31 host test scripts pass without compiler
warnings. ELF section/segment checks pass: _iram_end=403742ac,
_iram_ext_end=40386d38, _runtime_stack_end=3fce4e90, below app alias 3fce8000.


## APP-MALLOC 100 — application allocation library (2026-09-29)

Image 99 hardware confirms two Heap grow/shrink OK results, PID/PPID,
environment, echo and disk/MM checks. Capture: docs/hardware/app-heap-v99.log.

MINIX lib/ansi/malloc.c grows through sbrk, tracks slots and merges free slots.
CP32's small bootstrap adaptation lives in apps/lib/heap.c: initialize once
with cp32_heap_init(services), then cp32_malloc(unsigned)/cp32_free(void *).
It uses first-fit, 16-byte payload alignment, split blocks and adjacent free
block coalescing. Metadata and payload live in application SRAM and reset on
image reload. Zero size, overflow and exhaustion return NULL; free(NULL) is
harmless. Reused bytes are unspecified. No kernel ABI bump or process/frame
change; the library uses the hardware-tested ABI-v4 sbrk callback.

The allocator requires exclusive ownership of sbrk after initialization and
is single-threaded. Freed blocks remain reusable rather than shrinking the
break; process-slot reload reclaims the whole region. No calloc/realloc,
errno, standard libc symbol replacement or protected heap is claimed.

hello --malloc exercises allocation, writes, preservation of a neighboring
live block, free/reuse, merge and oversized request rejection. Host tests
also cover splitting, alignment, exhaustion, interleaved frees and large
allocation from merged space without further growth, under UBSan.

Hardware pending: [FEATURE APP-MALLOC 100]1 / [TEST APP-MALLOC 100]. Run
hello --malloc twice, hello --heap, hello --pid, hello --ppid, echo ok,
disk and mm. Expect Malloc/free OK and exit=0. No flashing performed.

Validation: clean build, all 32 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403742ac, _iram_ext_end=40386d38,
_runtime_stack_end=3fce57c0 remain below the reserved application alias.


## APP-REALLOC 101 — calloc/realloc (2026-09-30)

Image 100 hardware confirms repeated Malloc/free OK, heap, identity, echo
and disk/MM checks. Capture: docs/hardware/app-malloc-v100.log.

MINIX lib/ansi/malloc.c realloc preserves contents, allocates for NULL and
frees for zero size; calloc.c clears allocated bytes. Add cp32_calloc and
cp32_realloc to the application library. Multiplication overflow is rejected;
calloc clears reused memory. Realloc keeps capacity when shrinking and uses
allocate/copy/free when growing. Failure leaves the original allocation and
contents intact. No in-place growth optimization or errno yet. ABI v4, SRAM
bounds and kernel interfaces stay unchanged.

hello --alloc exercises zeroing, growth, prefix preservation, oversized
failure, shrink, zero-size free and reused zeroed memory. Host allocator tests
cover multiplication overflow, exhaustion preservation, adjacent live data,
NULL allocation and zero-size behavior. Applications now compile with -Os:
unoptimized hello exceeded the existing 7168-byte RAM fixture capacity. Kernel
remains -O0; both generated optimized ELF files are validated/loaded by tests.

Hardware pending: [FEATURE APP-REALLOC 101]1 / [TEST APP-REALLOC 101]. Try
hello --alloc twice, hello --malloc, hello --heap, hello --pid, hello --ppid,
echo ok, disk and mm. Expect Calloc/realloc OK and exit=0. Flashing remains
with the user; optimized application execution needs hardware confirmation.

Validation: clean build, all 32 host scripts and ELF section/segment checks
pass without compiler warnings. hello.elf=4400 bytes, echo.elf=1012 bytes.
_iram_end=403742ac, _iram_ext_end=40386d38, _runtime_stack_end=3fce5240.


## APP-RESIZE 102 — allocator resizing in place (2026-09-30)

Image 101 hardware confirms repeated calloc/realloc checks, malloc/free,
sbrk, identity, echo and disk/MM checks with size-optimized applications.
Capture: docs/hardware/app-realloc-v101.log.

MINIX lib/ansi/malloc.c realloc consumes adjacent free space and splits excess
space into a free tail. Add these behaviors to cp32_realloc: retain address on
growth when the next free block satisfies the full request, and split useful
space on shrink. Freed tails coalesce through the existing free implementation.
If the neighbor is insufficient, leave it intact while trying the existing
allocate/copy/free fallback, preserving the original allocation on failure.
No kernel ABI, frame, mapping or heap-boundary change.

Host tests check original contents, live neighbor data, unchanged heap break
and tail reuse. hello --resize performs the same visible application check.
Hardware pending: [FEATURE APP-RESIZE 102]1 / [TEST APP-RESIZE 102]. Try
hello --resize twice, hello --alloc, hello --malloc, hello --heap, echo ok,
disk and mm. Expect Resize in place OK and exit=0. Not flashed.

Validation: clean build, all 32 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403742ac, _iram_ext_end=40386d38,
_runtime_stack_end=3fce5520 remain within reserved regions.


## APP-TRIM 103 — return free heap tail (2026-09-30)

Image 102 hardware confirms two Resize in place OK results, calloc/realloc,
heap, echo and disk/MM checks. hello -malloc was an ordinary argument (single
dash), not a malloc test. Capture: docs/hardware/app-resize-v102.log.

MINIX malloc maintains a top-of-heap boundary via brk; CP32 adds an explicit
cp32_heap_trim extension over the existing bounded sbrk service. It returns
a free last block, including its header, verifies the current break and
unlinks metadata only after shrink succeeds. Live last blocks are untouched;
failed shrink retains the list and contents. Return value is bytes released,
zero if nothing can be released, or -1 on failure. free still retains blocks
until trim is requested. The fixed address reservation is not released to
other processes; only this application's logical break shrinks.

No kernel ABI, map or frame changes. Host tests cover failed shrink, full
trim, live-prefix preservation and allocation after trim. hello --trim checks
the same behavior via real IPC/sbrk on hardware.

Hardware pending: [FEATURE APP-TRIM 103]1 / [TEST APP-TRIM 103]. Run hello
--trim twice, hello --resize, hello --alloc, hello --malloc, echo ok, disk and
mm. Expect Heap trim OK and exit=0. Not flashed.

Validation: clean build, all 32 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403742ac, _iram_ext_end=40386d38,
_runtime_stack_end=3fce57f0 remain within reserved regions.


## APP-TRIM 103 hardware confirmation (2026-09-30)

User capture docs/hardware/app-trim-v103.log confirms two Heap trim OK runs,
Resize in place OK, Calloc/realloc OK, Malloc/free OK and echo, all exit=0.
Disk and MM report result=0; CORE checks pass and IRQ count 5000 reports
unknown=0. This validates the planned image-103 hardware sequence. It does
not establish general fork/wait, fault isolation or per-process FS support.
Documentation-only update; firmware and image marker unchanged. No flashing.


## APP-READ 104 — foreground application console input (2026-09-30)

MINIX fs/device.c handles DEV_READ with immediate replies or SUSPEND/REVIVE.
CP32 now bridges an application read callback through the foreground parent
and the existing TTY protocol. ABI v5 appends read(char *,unsigned), max 64
bytes; the parent validates the full application buffer before servicing it.
Zero-length reads return zero without touching TTY. Input uses FS stack
staging because the TTY request carries the FS endpoint/map, then copies to
the blocked child's buffer. Flush pending application output before waiting.
No process layout or assembly changes. This is canonical console input only,
not file descriptors, arbitrary file reads or a general FS server.

hello --read prints a prompt, reads up to 64 bytes and writes the result.
Bundled apps accept ABI versions 1..5; strict older binaries need rebuilding.
Host checks cover count/range rejection, valid read replies, FS staging,
short read copying, error propagation, prompt flush ordering and application
output. Existing TTY tests cover suspend/revive and canonical editing.

Hardware pending: [FEATURE APP-READ 104]1 / [TEST APP-READ 104]. Run hello
--read, type test then Enter; expect Read: test and exit=0. Repeat with an
empty line and a line edited using Backspace. Then hello --alloc, echo ok,
disk and mm. No flashing performed.

Validation: clean build, all 32 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403742ac, _iram_ext_end=40386e80,
_runtime_stack_end=3fce5a60 remain within reserved regions.


## APP-STDIO 105 — standard-stream wrappers (2026-09-30)

Image 104 confirms normal and empty console reads and return to the shell;
user explicitly confirms Backspace editing. Allocator, echo and disk/MM checks
pass. Capture: docs/hardware/app-read-v104.log.

MINIX lib/posix/_read.c and _write.c provide descriptor-based byte-count APIs.
CP32's bootstrap io library now exposes cp32_io_init, cp32_read and cp32_write
for standard stream numbers only: 0 reads TTY, 1/2 write the same TTY.
Read returns at most 64 bytes, preserving canonical short reads. Write splits
requests into callback-sized chunks, collects short writes, stops on zero
progress, and returns transferred bytes if a later callback fails. Invalid
streams, null nonempty buffers, oversized requests or invalid callback counts
are rejected. Zero-length valid requests are no-ops. ABI remains v5.

This is not general FS descriptors, errno, FILE buffering, printf or a full
POSIX syscall implementation. hello --io prompts, reads through fd 0 and
writes through 1/2, then verifies wrong-direction stream rejection. Host tests
cover 600-byte output, partial/error/zero transfers, EOF and count bounds.

Hardware pending: [FEATURE APP-STDIO 105]1 / [TEST APP-STDIO 105]. Run
hello --io, type a line then Enter; expect Read: followed by that line and
exit=0. Repeat with an empty line and Backspace editing. Then hello --alloc,
echo ok, disk and mm. No flashing performed.

Validation: clean build, all 33 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403742ac, _iram_ext_end=40386e80,
_runtime_stack_end=3fce5e30 remain within reserved regions.


## APP-LINE 106 — bounded line input (2026-09-30)

Image 105 hardware confirms --io input, empty lines, allocator and device
regressions; user confirms Backspace editing. Capture: docs/hardware/app-stdio-v105.log.
README now summarizes the implemented application runtime and validated status,
while retaining build, debug, flash, standalone startup and shell instructions.

MINIX lib/stdio/fgets.c bounds input, retains newline and NUL-terminates.
CP32 adds cp32_readline over standard input, returning fragment length, zero
at EOF or -1 on error; partial error output remains terminated. Capacity must
be at least two. Byte-at-a-time reads avoid consuming the following line;
excess characters remain in the existing TTY queue. No FILE buffering or full
fgets ABI is claimed. Existing ABI v5 and kernel services remain unchanged.

hello --line consumes fragments through a 16-byte buffer until newline/EOF.
Host tests cover long-line fragmentation, subsequent lines, empty lines, EOF,
partial error, tiny buffers and the application loop. Hardware pending:
[FEATURE APP-LINE 106]1 / [TEST APP-LINE 106]. Run hello --line, enter a line
longer than 15 characters, then repeat with empty input and Backspace editing.
Then echo ok, hello --alloc, disk and mm. No flashing performed.

Validation: clean build, all 33 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403742ac, _iram_ext_end=40386e80,
_runtime_stack_end=3fce6030 remain within reserved regions.


## APP-CAT 107 — standalone standard-input utility (2026-09-30)

Image 106 confirms line-reading and allocator, echo, disk/MM, IPC and SYS
regressions. Capture: docs/hardware/app-line-v106.log.

MINIX commands/simple/cat.c copies standard input when no filenames are given.
Add independently linked apps/cat/cat.c using the shared cp32_read/cp32_write
library. Copy until EOF, fail on I/O errors, reject unsupported file arguments
with usage/exit=2. The kernel's cat filename builtin remains unchanged.
This is the stdin subset, not the complete MINIX utility or file API.

Package inode 9 at zones 44..50, preserving the other application extents and
reserved disk diagnostic sector. Reuse the fixed ELF slot, call0 crt0 and ABI
v5. make cat builds it independently. Host tests cover multi-read input,
short writes, EOF, read/write failures and unsupported arguments. The real
filesystem-to-ELF test now loads all three programs sequentially.

Hardware pending: [FEATURE APP-CAT 107]1 / [TEST APP-CAT 107]. Run ls boot,
run /boot/cat, enter two lines, then Ctrl-D on an empty line. Expect copied
lines and Application exit=0. Repeat for slot reuse, then hello --alloc,
echo ok, disk and mm. EOF after typed text may require a second Ctrl-D.
No flashing performed.

Validation: clean build, all 34 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403742ac, _iram_ext_end=40386e80,
_runtime_stack_end=3fce67c0 remain within reserved regions.


## APP-REDIRECT 108 — application stdin from files (2026-10-01)

Image 107 confirms repeated standalone cat input/EOF, allocator and device
regressions. Capture: docs/hardware/app-cat-v107.log.

MINIX commands/ash/redir.c NFROM opens input read-only and restores/closes
redirected descriptors. CP32 adds one trailing unquoted < path to application
launch only. The scanner respects quote/escape state; the filename is decoded
with the bounded word parser. Paths resolve against shell cwd. Missing,
multiple or extra operands are rejected before launch. Quoted '<' is literal.

The parent opens the file after validating the executable, services app reads
through the existing FS staging buffer, and closes/resets its input descriptor
on normal exit or load failure. Subsequent launches again use TTY. The shell
itself does not lose its keyboard input. No ABI/frame/map changes. This is
single foreground redirection, not per-process FS tables, output redirection,
pipes or application open/close. Other builtins retain existing parsers.

Host tests cover parser quoting/errors, redirected read routing, successful
launch and failed-load cleanup, plus existing TTY and filesystem tests.
Hardware pending: [FEATURE APP-REDIRECT 108]1 / [TEST APP-REDIRECT 108]. Try
run /boot/cat < readme, run /boot/cat < boot/readme, run /boot/cat < nosuch,
then run /boot/cat (type a line and Ctrl-D), hello --alloc, disk and mm.
Not flashed.

Validation: clean build, all 34 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403742ac, _iram_ext_end=40387074,
_runtime_stack_end=3fce69f0 remain within reserved regions.


## LCD-LESS 109 — input-redirection glyph (2026-10-01)

Image 108 confirms redirected file reads, missing-input rejection, subsequent
keyboard input/EOF, allocator and device checks. Capture:
docs/hardware/app-redirect-v108.log. User reports missing LCD < glyph.

The scaled renderer fell back to its placeholder pattern for <. Add an
explicit left-pointing chevron and a font sample. Pixel-model tests check
the complete cell, margins, row gap and cursor movement. This is a Cardputer
font change, not MINIX TTY byte handling: preserve ASCII, keyboard mapping,
redirection parsing, cell size and SPI behavior.

Hardware pending: [FEATURE LCD-LESS 109]1 / [TEST LCD-LESS 109]. Run font
and inspect <, then run /boot/cat < readme. No flashing performed.

Validation: clean build, all 34 host scripts (including the glyph pixel test)
and ELF section/segment checks pass without compiler warnings.
_iram_end=403742d0, _iram_ext_end=40387080, _runtime_stack_end=3fce6a00.


## FONT-COMPACT 110 — compact font sample (2026-10-01)

Image 109 user log confirms font output and successful redirected cat. User
reports the labeled multi-line sample scrolls before every glyph can be seen.
Replace font's labels and individual lines with one space-separated sequence,
retaining punctuation, repeated dots and uppercase/lowercase samples. The LCD
wraps it naturally across a few rows. No glyph, TTY, parser or hardware change;
this is CP32 diagnostic presentation rather than a MINIX behavior change.

Hardware pending: [FEATURE FONT-COMPACT 110]1 / [TEST FONT-COMPACT 110].
Run font and confirm the entire sample remains visible. Not flashed.

Validation: clean build, all 34 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403742d0, _iram_ext_end=40387008,
_runtime_stack_end=3fce6920.


## LCD-SYMBOLS 111 — additional punctuation (2026-10-01)

User confirms image 110 compact font display looks good. Add explicit glyphs
for > { } ( ) | ?, and improve existing square brackets with clearer caps.
Keep all samples space-separated in font. Pixel tests independently specify
each requested shape and verify its complete cell, margins and row gap.
This changes Cardputer glyph presentation only: ASCII values, TTY behavior,
cell geometry and SPI transport remain unchanged; no MINIX protocol change.

Hardware pending: [FEATURE LCD-SYMBOLS 111]1 / [TEST LCD-SYMBOLS 111]. Run font
and inspect > [ ] { } ( ) | ?. No flashing performed.

Validation: clean build, all 34 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403743d4, _iram_ext_end=40387008,
_runtime_stack_end=3fce6930.


## APP-WC 112 — standalone word count (2026-10-07)

User confirms image 111 looks good. Retain expanded font samples.
MINIX commands/simple/wc.c counts newline bytes, whitespace-delimited words
and bytes with -l/-w/-c selection. Add a standalone /boot/wc implementing the
stdin subset with combined/separate options and fixed lines/words/bytes output
order. Reuse shared I/O callbacks and shell-owned input redirection. Preserve
word state across reads, count the final non-newline word, reject unsupported
file operands and fail on I/O/counter overflow. No new kernel ABI or layout.

Package inode 10 in zones 51..57; keep existing fixtures and diagnostic block
63 intact. make wc builds its own ELF. Tests cover byte-at-a-time input,
short output, empty/whitespace-only input, option selection and error paths.
Real filesystem-to-ELF tests load all four application images sequentially.

Hardware pending: [FEATURE APP-WC 112]1 / [TEST APP-WC 112]. Run
run /boot/wc < readme, run /boot/wc -l < readme, run /boot/wc -c < readme,
then run /boot/wc interactively (type one two, Enter, then Ctrl-D on an empty
line; expect 1 2 8). Existing builtin wc remains available for comparison.
Then hello --alloc, disk and mm. No flashing performed.

Validation: clean build, all 35 host scripts and ELF section/segment checks
pass without compiler warnings. _iram_end=403743d4, _iram_ext_end=40387008,
_runtime_stack_end=3fce7360 stays below app alias 3fce8000 (3232-byte margin).


## APP-ERRNO 113 — application I/O errors (2026-10-07)

Image 112 hardware confirms readme counts 2 8 61, -l=2, -c=61 and interactive
1 2 8. Capture: docs/hardware/app-wc-v112.log.

MINIX include/errno.h defines positive userspace EIO=5, EBADF=9, EFAULT=14,
EINVAL=22. Add application-local cp32_errno with scoped CP32_ constants to
avoid kernel sign conventions. Standard-stream wrappers distinguish invalid
stream direction, null nonempty buffer, initialization/count errors and
callback failure. Success/EOF leaves errno unchanged; partial-write failure
returns progress and records EIO. Opaque bootstrap callback errors map to EIO
rather than inventing underlying FS error identities. Heap errno and full libc
errno/syscall translation remain unfinished. Kernel ABI stays v5.

hello --errno checks the new behavior. Consolidate repeated hello option
matching without removing modes. The added code exceeded the fixed 7168-byte
fixture, so independently linked applications use -mno-longcalls alongside
-Os: all direct callees are within their validated 16 KiB text region. The
linker resolves local call0 relocations; service callbacks remain callx0.
Kernel compilation remains unchanged. This compiler change needs hardware
regression. Final hello ELF is 7156 bytes, only 12 bytes below its fixture
limit; further growth needs a deliberate packaging/runtime-size solution.

Hardware pending: [FEATURE APP-ERRNO 113]1 / [TEST APP-ERRNO 113]. Run hello
--errno twice, hello --alloc, hello --io (enter a line), run /boot/wc < readme,
echo ok, disk and mm. Expect I/O errno OK and exit=0. Not flashed.

Validation: clean build, all 35 host scripts, ELF section/segment checks and
application call disassembly pass without compiler warnings.
_iram_end=403743d4, _iram_ext_end=40387008, _runtime_stack_end=3fce7540.


## APP-ZONES 114 — variable application file allocation (2026-10-07)

Hardware image 113 confirms repeated I/O errno checks, calloc/realloc, interactive
I/O, echo, disk and MM. Capture: docs/hardware/app-errno-v113.log. The wc command
in that capture was consumed by hello --io, so it is not a new wc regression.

MINIX V2 fs/const.h and read.c use seven direct zones followed by a table of
32-bit zone numbers. The image generator now uses this format for applications
and packs actual file sizes into shared zones 30..62, instead of reserving seven
blocks per executable. It accounts for indirect tables, updates allocation
bitmaps and rejects aggregate exhaustion. Block 63 stays reserved for the disk
diagnostic. ESP32 application addresses, call0 ABI, fixed executable slots and
read-only runtime filesystem are unchanged. This removes a packaging limit,
not the SRAM limit: embedded bytes and sparse-run records still consume SRAM.

Validation: clean build and all 35 host scripts pass. Tests cover the 7169-byte
boundary, exact zone capacity, aggregate overflow, bitmaps, following-file
placement and a padded valid ELF read through production FS and image loader.
ELF size/sections/segments pass; _iram_end=403743d4,
_iram_ext_end=40387008, _runtime_stack_end=3fce7550 (2736 bytes margin).

Hardware pending: [FEATURE APP-ZONES 114]1 / [TEST APP-ZONES 114]. Run hello
--errno, hello --alloc, echo ok, run /boot/wc < readme, run /boot/cat < readme,
disk and mm. Large-file loading is host-tested; current production hello still
fits direct zones. No flashing performed.


## APP-STREAM 115 — buffered application input (2026-10-07)

Image 114 hardware confirms errno/allocator checks, echo, redirected wc
(2 8 61), cat, disk and MM; capture: docs/hardware/app-zones-v114.log.

Add apps/lib/stream.c and stream.h: caller-owned 64-byte stdin buffering,
cp32_getc, cp32_fgets, cp32_feof, cp32_ferror and cp32_clearerr. MINIX 2
lib/stdio/fgetc.c and fgets.c establish unsigned-character results, retained
newline, bounded NUL termination, EOF after partial text and error distinction.
CP32 uses existing ABI-v5 read callbacks over IPC instead of a full FILE/syscall
runtime. EOF/error remain sticky until clearerr; clearing flags preserves unread
buffered bytes. Capacity below two is rejected. A valid stream pointer is
required. Do not mix buffered and raw reads from the same input source.

The standalone wc now uses buffered getc in its normal counting path. No kernel
ABI or process layout changes. Full stdio, file opening and output buffering
remain unfinished. Tests cover high-bit/NUL bytes, refill boundaries, line
fragments, final lines without newline, sticky EOF/error, recovery and partial
line failure; existing wc checks cover counting and read/write errors.

Validation: clean build and all 36 host scripts pass, including UBSan stream
checks; ELF sections/segments pass. _iram_end=403743d4,
_iram_ext_end=40387008, _runtime_stack_end=3fce7870. Only 1936 bytes remain
before the application text's DRAM alias; further embedded growth needs care.
Hardware pending: [FEATURE APP-STREAM 115]1 / [TEST APP-STREAM 115]. Test
run /boot/wc < readme (2 8 61), run /boot/wc -l < readme (2),
run /boot/wc -c < readme (61), then hello --errno, disk and mm.
Line helper behavior is host-tested; wc exercises character buffering on hardware.
Not flashed.


## APP-FLUSH 116 — buffered application output (2026-10-08)

Image 115 hardware confirms wc default/line/byte counts (2 8 61 / 2 / 61),
hello --errno, disk and MM. The capture also shows sustained timer activity
through a long idle interval; this is not concurrent-application stress proof.
Capture: docs/hardware/app-stream-v115.log.

MINIX 2 lib/stdio/fflush.c reports completion or a stream error when buffered
output cannot be written. CP32 adds apps/lib/output.c and output.h with a
caller-owned 64-byte stdout/stderr buffer, cp32_putc, cp32_flush, error inspection
and clearerr. It uses the existing ABI-v5 bounded IPC write wrapper, preserving
bare-metal call0 and current process ownership. A partial write removes only
the delivered prefix, retaining unsent bytes for retry after clearerr. A full
buffer is flushed before accepting the next character; failure leaves that
character unconsumed. Zero progress is an I/O error. Flush is explicit before
exit or blocking input; automatic exit cleanup, full FILE and general file
descriptors remain unimplemented. Do not interleave raw and buffered writes.

The standalone wc now buffers its result and flushes before returning; its
usage errors still use immediate stderr. Tests cover high-bit/NUL characters,
full buffers, empty flush, repeated short writes, partial failure and retry,
sticky errors, zero-progress writes, invalid streams and failure before
accepting the next character. Existing wc tests exercise normal counts and
input/output failure through the production application.

Validation: clean build, all 37 host scripts including UBSan checks, ELF
sections/segments and image layout pass without compiler warnings.
_iram_end=403743d4, _iram_ext_end=40387008, _runtime_stack_end=3fce7b60.
Only 1184 bytes remain before the application code DRAM alias. Embedded
application growth will need a memory-placement or packaging improvement soon.
Hardware pending: [FEATURE APP-FLUSH 116]1 / [TEST APP-FLUSH 116]. Run
run /boot/wc < readme, run /boot/wc -l < readme, run /boot/wc -c < readme,
hello --errno, disk and mm. Expected counts remain 2 8 61 / 2 / 61.
Write-failure injection remains host-tested. Not flashed.


## APP-FILES 117 — application file access and utility operands (2026-10-08)

Image 116 hardware passes default/selected wc counts, errno, disk and MM.
Capture: docs/hardware/app-flush-v116.log.

This feature spans the application ABI, IPC, foreground FS ownership, libc
wrappers and utilities. MINIX 2 fs/open.c do_open/do_close/do_lseek and
filedes.c establish per-client descriptors, independent open offsets, seek
validation and closing references. CP32 retains its single trusted fixed
application slot and adapts these rules to four owned handles (3..6), backed
by the existing read-only MINIX filesystem. Shell executable/redirection
handles are never exposed to the child. The parent handles requests while
waiting for that child and closes leftovers before launch and on normal exit.
This does not add concurrent FS clients, fork inheritance or fault cleanup.

ABI v6 appends one typed file request callback; earlier fields keep their
layout. Application callbacks validate process identity and use SENDREC to FS;
the parent checks operation, transfer/path length and complete application
memory span before dereferencing. Open names include a terminator and are
bounded to 255 bytes. Relative paths resolve from the waiting shell cwd.
Directories are rejected; a regular file needs read bits. This is the trusted
bootstrap permission policy, not full credential-based POSIX authorization.
File reads are staged through FS memory and capped at 64 bytes. Seek supports
signed 32-bit offsets and SET/CUR/END. Helpers translate private FS statuses
into positive MINIX errno in the application, preserving specific missing,
directory, descriptor, permission, exhaustion and argument errors.

Public wrappers: cp32_open(path), cp32_read(fd,buffer,count), cp32_lseek(fd,
offset,whence), cp32_close(fd). Buffered input can select a file descriptor;
reinitialize only when intentionally discarding unread buffered data.
Standalone cat copies sequential file operands or '-' stdin. Standalone wc
accepts -lwc, '--', filenames and '-' stdin, prints per-file names/counts and
aggregate totals, and continues after missing-file errors with exit=1.
The kernel builtins remain; use run /boot/cat and run /boot/wc to exercise apps.
hello --files checks independent offsets, seek/EOF, exhaustion, closed-handle
errors, missing/directory paths, and intentionally leaves three handles for
exit cleanup. Repeat it on hardware to prove subsequent launch reuse.

Memory: the first full implementation exceeded the fixed application boundary.
Coalescing embedded nonzero runs across zero gaps of at most four bytes avoids
redundant metadata; reconstruction remains byte-identical. Application linking
now uses --gc-sections so unreferenced library routines are omitted. No heap,
stack or application-slot reservation is reduced. Final _iram_end=403743d4,
_iram_ext_end=40387424, _runtime_stack_end=3fce6360, leaving 7328 bytes before
the application text data alias. Final hello is 5136 bytes; larger ELF loading
remains covered by the padded indirect-file integration test.

Validation: clean build, all 38 test scripts, ELF sections/segments and image
layout pass. Tests compile production FS and app wrappers/utilities together,
cover handle isolation/exhaustion/reuse, 40 leak/cleanup cycles, errno, cwd,
seek, single/double-indirect reads, request bounds, actual hello --files, cat/wc
multiple operands and missing-file recovery. Launch/reap tests check cleanup
on each of 20 launches. Sparse reconstruction and all four executable loading
checks pass. Hardware pending: [FEATURE APP-FILES 117]1 / [TEST APP-FILES 117].
Not flashed.

Hardware exercise:
hello --files (twice; File API OK and exit=0)
run /boot/cat readme boot/readme (file contents twice)
run /boot/wc readme boot/readme (2 8 61 per file, 4 16 122 total)
run /boot/wc -c readme boot/readme (61 per file, 122 total)
run /boot/cat missing readme (error, valid file still printed, exit=1)
cd boot; then run /boot/wc -c readme (61 readme), then cd /
run /boot/wc < readme (2 8 61), hello --errno, disk, mm
Enter each command separately; shell command chaining is not implemented.


## APP-DIRS 118 — application directory/metadata APIs and ls (2026-10-08)

Hardware image 117 confirms repeated hello --files, file operands and totals
in cat/wc, missing-file recovery, redirected stdin, disk and MM.
Capture: docs/hardware/app-files-v117.log.

MINIX 2 lib/posix/_fstat.c and fs/stadir.c obtain metadata from an open inode;
lib/posix/_readdir.c converts directory entries and skips deleted slots. CP32
preserves those portable semantics using its validated V2 directory decoder
and fixed ABI records, rather than exposing an in-kernel pointer or historical
host-sized struct stat. ABI v7 extends file operations without changing table
layout. cp32_opendir returns one of four owned fd handles, cp32_readdir returns
1/0/-1 for entry/EOF/error, cp32_fstat reads the opened inode, and cp32_stat
resolves a pathname without consuming a descriptor. cp32_close releases either
kind, and cp32_lseek(fd,0,0) rewinds directory iteration. Separate opens have
independent offsets; normal exit cleanup covers both kinds.

The parent validates exact record lengths and complete application address
spans before access. Path requests are bounded and terminated. Metadata and
entries are copied from aligned FS temporaries, allowing unaligned application
buffers; EOF/errors leave result records unchanged. stat/fstat return inode,
mode, link count, numeric uid/gid, size and three stored timestamps. Paths use
the launching shell cwd. Read-only directory opening requires read bits, while
path metadata lookup requires no extra descriptor or read-open permission.
This is still one trusted foreground client, not general FS credentials or a
protected multi-process server.

Add a fifth independent executable /boot/ls and package it in the MINIX image.
It lists current directory by default, supports -a (hidden entries), -l (mode,
links, UID, GID, byte size), -d (directory itself), '--', and multiple paths.
It reports a failed path and continues to later operands with exit=1. Listing
is streamed in disk order with bounded memory; sorting, recursion, dates and
owner names are not implemented. Bare ls remains the kernel builtin.
Application builds link the existing freestanding lib/ansi/memcpy.c for
compiler-generated aggregate copies; no hosted libc or ESP-IDF is introduced.

Validation: clean build and all 39 host scripts pass without compiler warnings.
New integration runs actual directory and metadata wrappers, production FS/IPC
request validation and ls over the demo disk, including boot/large's indirect
entry, deleted slots, independent offsets, rewind, closed/non-directory handles,
full handle tables, stat without spare fds, unchanged EOF/error results, short
record rejection, unaligned buffers, missing operands, default cwd, invalid
options, and output failure cleanup. All five real ELFs load through the FS
and image loader tests. ELF sections/segments and image layout pass.
_iram_end=403743d4, _iram_ext_end=403875ec, _runtime_stack_end=3fce6f40;
4288 bytes remain before the application text DRAM alias. ls.elf is 2616 bytes.

Hardware pending: [FEATURE APP-DIRS 118]1 / [TEST APP-DIRS 118]. Run:
run /boot/ls /boot
run /boot/ls -al /boot/large
run /boot/ls -l /readme
run /boot/ls -ld /boot
run /boot/ls missing /readme
hello --files
run /boot/wc readme boot/readme
disk
mm
For boot/large expect '.', '..', 'readme'; /readme long output is
-r--r--r-- 3 0 0 61 /readme. The missing-path command prints the valid operand
and exits 1; successful commands exit 0. Also try cd boot followed by
run /boot/ls and cd / as separate commands. Not flashed.

## Image 120: transactional foreground application exec

ABI v8 adds `cp32_execv(path, argv)` and `/boot/exec`. A running application
can replace its fixed-slot ELF while retaining its process slot, PID, parent
wait relationship and all four owned file/directory handles with their offsets.
Success starts at the replacement entry and never replies to the old SENDREC
buffer. The new context clears general/special registers and blocked-frame
bookkeeping, resets the application heap and BSS, and installs fresh argc/argv
and the fixed HOME/PATH/USER environment. Paths resolve against the shell cwd;
the process name is the executable basename.

MINIX reference: `minix-2.0.0/src/mm/exec.c` copies arguments before replacing
memory, installs a fresh context without allocating a new PID, and notifies FS
for close-on-exec processing. CP32 uses fixed Xtensa ELF addresses and its
existing internal SRAM instruction/data alias. The foreground FS coordinator
requests a temporary 32 KiB allocation from MM, loads and validates the complete
image and stack there, then copies into the blocked child's slot and publishes
the new context under the scheduler lock. It releases staging on both success
and failure. Unlike MINIX's early `new_mem` transition, no old image bytes are
changed before all payload reads succeed. No hardware mapping changes are made.

Missing/nonexecutable paths, malformed images, read errors and MM allocation
failure return errno through the existing file IPC callback; the old image,
registers, heap break and application handles remain intact. Loader descriptors
are separate from the application's four handles, so exec works with a full
application fd table. Arguments are bounded to nine entries and 256 string
bytes. This is trusted single-foreground execv, not general MM lifecycle
ownership, fork, execve environment inheritance or protected execution.
Close-on-exec flags are not exposed by this bootstrap application ABI.

Validation: `make clean && make`, all 40 `make tests` scripts, ELF section/segment
inspection and image-layout verification pass. No compiler warnings. The new
integration test runs production FS, ELF loading, stack construction and
replacement logic, modeling IPC and physical memory. It injects failures at
every disk-read boundary, checks exact rollback of image/process/heap state,
MM exhaustion, invalid executable/request/argument rejection, repeat staging
release and successful replacement with a full fd table and preserved offset.
All six generated application ELFs pass loader validation. Host tests do not
execute Xtensa replacement instructions.

ELF endpoints: `_iram_end=0x403743d4`, `_iram_ext_end=0x40387ba0`,
`_runtime_stack_end=0x3fce7c50`. The new helpers and literals are in extended
IRAM. Only 944 bytes remain before the application text's DRAM alias at
0x3fce8000; existing 128 KiB heap and stack reservations remain intact.

Hardware pending, not flashed: `[FEATURE APP-EXEC 120]1` and
`[TEST APP-EXEC 120]`. Run these commands separately:

```text
hello --exec-fail
hello --exec
run /boot/exec /boot/echo replaced successfully
run /boot/exec /missing
hello --files
run /boot/ls /boot
mm
disk
```

Expect `Exec failure recovery OK`, then `Exec PID and file OK`, both exit=0.
The exec-to-echo command prints `replaced successfully` and exits 0; missing
path prints `exec: cannot execute` and exits 1. Repeat `hello --exec` and check
that `mm` has no leaked staging allocation and the shell remains usable.
Invalid-image and injected read/allocation failures are host-verified only.

## Image 121: keep MM allocations inside the linker heap

Image 120 hardware FAILED during `hello --exec`, after `hello --exec-fail`
returned exit=0. User serial report: EXCCAUSE=0x1c, EXCVADDR=0,
EPC1=0x403d8002, PS=0x110. The expected instruction at that PC is `mov.n a6,a1`,
not a memory load; an intact image does not explain that fault there.

Root defect found in `mem_init`: `_heap_start=0x3fcb4c50` was rounded DOWN
to a 4 KiB click, yielding staging base 0x3fcb4000. The 3152 bytes before the
heap belong to kernel BSS, including part of the FS cache, its control fields,
and the MM allocation table at 0x3fcb4848. Clearing/loading the exec buffer
there overwrites these globals, and subsequent cache fills can overwrite
staged executable bytes. This is software memory overlap, not evidence of a
new Xtensa context or instruction-cache requirement. The earlier host exec
test modeled a separate staging array and therefore missed this integration
boundary; it also used 256-byte clicks instead of the target's 4096-byte clicks.

Fix: round the heap start UP and `_heap_end` DOWN to whole clicks, exposing
only the interior range. Empty/reversed/sub-click ranges expose zero pages.
Arithmetic rounds after division to avoid overflow at the address-space end.
The 128 KiB linker reservation is unchanged; this layout supplies 31 usable
4 KiB pages (124 KiB), enough for the 32 KiB exec staging allocation. MINIX's
whole-free-click allocation invariant is preserved without allocating BSS or
stack bytes. Correct the exec host model to use target-sized clicks.

Validation: clean ELF/bin build, all 41 host scripts and ELF sections/segments
and image-layout checks pass without compiler warnings. New regression runs
the production mem_init and allocator against image 120's exact addresses,
all 4096 alignment offsets, empty/reversed/address-limit ranges, whole-heap
exhaustion and release. The transactional exec regression still passes.
Image 121 endpoints: `_iram_end=0x403743d4`, `_iram_ext_end=0x40387bac`,
`_heap_start=0x3fcb4c60`, `_heap_end=0x3fcd4c60`,
`_runtime_stack_end=0x3fce7c60`; 928 bytes remain before the app reservation.
MM's usable interval is [0x3fcb5000, 0x3fcd4000).

Hardware retest pending, not flashed: `[FEATURE APP-EXEC 121]1` and
`[TEST APP-EXEC 121]`. Run `hello --exec-fail`, `hello --exec` twice,
`run /boot/exec /boot/echo replaced successfully`, then `mm` and `disk`.
Expect failure recovery, `Exec PID and file OK` with exit=0 on each successful
self-replacement, echo output and a usable shell without leaked MM staging.
Image 120 does not establish successful exec hardware validation.

## Image 122: drain stale keyboard input before publishing readiness

Image 121 hardware reported `[KBD init=1 stale=0 int=1 status=1 fifo=10]`
followed by five empty TTY lines and repeated `$ ` prompts without new typing.
`cardputer_keyboard_init` set `kbd_ready=0`, then called the public event reader
to flush the FIFO. That reader returns immediately while readiness is false,
so every queued event survived initialization. The ten queued events are
consistent with five Enter press/release pairs; the log does not identify
individual event bytes. Exec hardware validation is still pending.

Initialization now drains KEY_EVENT_A directly through the existing register
reader, masks the event count to its low four bits, and publishes readiness
only after successful drain and interrupt setup. I2C failures or a still-busy
FIFO after 32 discarded events leave the driver unready instead of releasing
stale input to TTY. The normal runtime reader and shell prompt behavior remain
unchanged; Enter and all other keys typed after initialization still work.
Interrupt setup also stops if clearing old status fails.

MINIX reference: src/kernel/keyboard.c kb_init consumes old scan input before
enabling the keyboard IRQ. CP32 uses the TCA8418 FIFO rather than PC keyboard
ports. Register behavior is from TI SCPS215G sections 8.6.2.3–4:
https://www.ti.com/lit/ds/symlink/tca8418.pdf (0x03 count bits 3:0; each 0x04
read pops one event). No new hardware timing assumptions or delays were added.

Validation: clean firmware build and ELF sections/segments/image-layout checks
pass. New production-init host regression covers FIFO depths 0–10, all count
read/event read failures, register write failures, upper count-register bits,
bounded draining and readiness gating. All 42 host test scripts pass.
ELF endpoints: _iram_end=0x403743d4, _iram_ext_end=0x40387bd0,
_runtime_stack_end=0x3fce7c90; 880 bytes remain before the application reservation.

Hardware pending, not flashed: `[FEATURE KBD-START 122]1`,
`[TEST KBD-START 122]`, and `[KBD V122 init=1 stale=... int=0 status=1 fifo=0]`
when no new keys arrive during the diagnostic. Reboot after queued key events,
then leave the keyboard untouched: expect a single prompt and no empty TTY
lines. Confirm newly typed characters and Enter work, then retry hello --exec.


## Image 122 hardware accepted; image 123 moves the root to SD

User capture docs/hardware/app-exec-v122.log confirms no stale startup input,
exec failure recovery, repeated PID/file-preserving self-replacement, exec to
echo, and successful MM/disk checks. The previous two regressions are resolved
on hardware. General multi-process lifecycle remains separate work.

Image 123 changes the default root backing store to SD SPI, using the existing
MINIX V2 FS and device IPC. Supported: SD v1/v2 SDSC and SDHC/SDXC command/address
formats, CRC-checked sector reads, one primary MINIX partition or raw V2 volume,
bounded waits and read-only diagnostics. Missing/bad media leaves the console
available. Root writes return EROFS. No card contents or firmware were flashed.
The RAM backend is retained as make STORAGE=ram in a separate build directory.

Static SRAM savings versus image 122 are 86,632 bytes net. SD heap reservation
increases from 128 to 192 KiB (188 KiB whole-page allocator); application and
stack reservations are unchanged. Remaining margin is 21,968 bytes. ELF:
_iram_end=403743e8, _iram_ext_end=403885f8, _heap_start=3fc9fa28,
_heap_end=3fccfa28, _runtime_stack_end=3fce2a30. No resident ramdisk/demo symbols.
Recovery RAM layout also passes, with _runtime_stack_end=3fce7cc0.

Validation: both clean builds, all 43 host scripts, ELF sections/segments and
image-layout checks pass without compiler warnings. New tests exercise SPI
initialization/addressing/CRC/errors, partition bounds and malformed media,
sector cache failure recovery, root/device readonly behavior and all six real
application ELF loads through the filesystem from the generated SD image.
Host tests model the card and GPIO is not yet hardware-validated.

Pending hardware: [FEATURE SD-ROOT 123]1 / [TEST SD-ROOT 123], ROOT result=0,
SD-backed directory/file/exec and no-card startup tests. See docs/sd-root.md for
exact media preparation, error codes, acceptance commands and references.
Writable MINIX allocation/sync/recovery and hardware SPI throughput are next.


## Image 123 hardware result and image 124 SPI2 — 2026-10-10

User capture `docs/hardware/sd-root-v123.log` confirms SD mounting, directory
reads, exec failure recovery, two PID/file-preserving exec replacements,
exec-to-echo, MM and disk result=0. Separate supplied no-card output confirms
ROOT V123 result=-2/capacity=0 and shell operation (ls reports a read error).
This closes basic SD-root acceptance; bad-volume/card-variation tests remain.

Image 124 replaces GPIO clocking with bare-metal SPI2: 400kHz identification,
4MHz reads and 64-byte FIFO batches, with software CS across command/data/CRC.
MINIX at_wini.c's bounded-controller-wait contract is preserved using wrapping
CPU-cycle deadlines; UPDATE/USR stalls latch a transport failure. CRC checking,
read-only sector IPC, filesystem validation, exec staging, and the 192KiB heap
remain. GPIO recovery uses SD_SPI=soft and separate build-sd-soft artifacts.
Hardware register/sequence sources and test commands are in docs/sd-root.md.

Build-only: clean SPI2, GPIO and RAM builds pass without compiler warnings;
all 43 host scripts pass. New register model covers FIFO packing, unaligned and
partial buffers, 512-byte batching, UPDATE/start ordering, counter wrap and
stuck-controller errors. Protocol tests cover burst/scalar paths, bulk errors,
sticky faults and minimum token timeout; existing FS tests load all six ELFs.
SPI2 ELF endpoints: _iram_end=0x403743e8, _iram_ext_end=0x40388aa0,
_heap_start=0x3fc9fee8, _heap_end=0x3fccfee8,
_runtime_stack_end=0x3fce2ef0 (20,752-byte app-alias margin).

Hardware: pending for image 124; no board/card writes performed. Markers:
[FEATURE SD-SPI 124]1, [TEST SD-SPI 124], [ROOT V124 ...],
[SD V124 transport=spi2 init-hz=400000 read-hz=4000000]. The GPIO build reports
[SD V124 transport=gpio]. Read-hz is configured speed, not measured throughput.


## Image 124 hardware acceptance; image 125 persistent patches — 2026-10-10

The user confirms much faster SD access. Image-124 log proves successful mount,
ls, repeated PID/file-preserving exec, disk and MM checks; retained excerpt is
`docs/hardware/sd-spi-v124-excerpt.log`. No benchmark, no-card SPI2 or bad-volume
results were supplied. The SD transport diagnostic was suppressed by a
`!defined(CP32_ROOT_RAM)` guard (the header defines it to 0); image 125 fixes
that guard to test the value. Feature/test identifiers remain authoritative.

Image 125 adds SD CMD24/CRC16, response/busy/CMD13 validation, FIFO transmit,
and synchronous root-sector read/modify/write with full readback verification.
DEV_WRITE remains owned by FS; copied chunks stop at sector boundaries.
A failed device update invalidates cached bytes and disables writes until
reboot. `patch` maps existing regular-file zones through the FS and device IPC,
rejecting executables, holes, EOF growth, >64 bytes and sector crossings.
This privileged maintenance command leaves metadata unchanged; application
write permissions/syscalls, allocation, timestamps and crash recovery remain
unimplemented. It is SD-only to preserve the tight RAM-recovery SRAM budget.

Tests: all 43 scripts pass, with new CMD24 CRC/busy/status rejection tests,
readback mismatch/write lockout, cached hard-link reads, remount persistence,
unchanged surrounding bytes and metadata, direct/indirect writes, failure
handling and command parsing. Memory-task tests now expect a separate chunk
at sector boundaries. All three clean builds pass without compiler warnings;
initial missing hosted strlen reference was replaced with bounded scanning.
ELF sections/segments and image layout checks pass. SD endpoints:
_iram_end=0x403743f8, _iram_ext_end=0x40389368,
_heap_start=0x3fca0aa8, _heap_end=0x3fcd0aa8,
_runtime_stack_end=0x3fce3ab0; margin 17,744 bytes. Heap 192 KiB remains.
RAM recovery runtime-stack end=0x3fce7e60, leaving 416 bytes.

Hardware writes/reboot persistence: pending. Markers [FEATURE SD-WRITE 125]1,
[TEST SD-WRITE 125], ROOT/SD/DISK V125. Follow docs/sd-root.md using the existing
card. Boot/disk diagnostics remain read-only. No flashing or SD writes were
performed here. An unsuccessful write can still have changed media; this is
not a transactional or power-loss-safe filesystem.


## Image 125 hardware / image 126 root-file creation — 2026-10-11

`docs/hardware/sd-write-v125.log` retains the user's two boots. Second boot
reads SD25 from /readme, patches CP32 with verified completion, and rereads
CP32. The initial SD25 write is outside this capture. First boot stops during
CORE diagnostics and is followed by a reset dump: cause undetermined; no
watchdog/manual-reset diagnosis is inferred. Recurrence needs a full capture.

Image 126 adds `create /name text`, allocating a MINIX inode and one data zone
for up to64 bytes in a root entry with a14-byte name. Existing names cannot be
overwritten. Root directory uses its existing first block, including deleted
slots. Larger geometries/directories are rejected before writes. Bitmap
reservations and zeroed data precede inode persistence; directory publication
is last, matching MINIX new_node's ordering. Failed operations can leak
reservations or have completed publication: no unsafe rollback or automatic
retry is attempted. General POSIX writes/recovery remain incomplete.

Clean SPI2/GPIO/RAM builds and44 host scripts pass. Tests cover endian maps,
allocation limits, duplicate/exhaustion handling, remount, unchanged existing
files, full-write failures before/after every step and parser validation.
Initial RAM build exceeded its alias limit because the linker KEEP retains
extended IRAM functions. Makefile now omits only the SD-only create object
from RAM recovery. All heaps/stacks and existing RAM commands are preserved.
SD endpoints: _iram_end=0x403743f8, _iram_ext_end=0x40389c94,
_heap_start=0x3fca1470, _heap_end=0x3fcd1470,
_runtime_stack_end=0x3fce4470 (15,248-byte margin). RAM end0x3fce7e60.
Markers [FEATURE FS-CREATE 126]1 / [TEST FS-CREATE 126], ROOT/SD V126.
Hardware creation/reboot validation pending; no board or card writes performed.


## Image 126 hardware and image 127 append/growth — 2026-10-11

User clarification closes the early-reset investigation: the restart in the
image 125 capture was intentional to verify persistence after a full restart.
Do not treat it as an unexplained watchdog/kernel failure. Latest capture
`docs/hardware/fs-create-v126.log` verifies creation of /note, ls/cat/stat,
inode 13, size 8, links 1. Reboot and duplicate rejection are not in this log.

Image 127 adds privileged `append path text` with relative/nested pathname
resolution, 1–64 bytes per command, direct/single-indirect zone allocation and
size publication after verified data writes. Preserves the old prefix and
metadata other than size/pointers. File limit 263 KiB/one-block zones, constrained
by actual free volume space. Rejects executable/directory targets, sparse EOF,
stale unused pointers, larger geometries and growth beyond supported mapping.
No POSIX write handles, truncation, timestamps or recovery claim is made.

Validation: 44 host scripts, clean SPI2/GPIO/RAM builds and ELF section/segment
checks pass without warnings. Tests cover both byte orders, empty/sector/zone
boundaries, new/existing indirect table, final single-indirect slot, poisoned
free-zone zeroing, space/error preflight and every complete-write interruption.
FS->root->SD mock remount verifies appended content and retains all six ELF
loads. Parser tests cover literal spaces, lengths, relative paths and errors.
SD: _iram_end=0x403743f8, _iram_ext_end=0x4038a3a4,
_heap_start=0x3fca1bc8, _heap_end=0x3fcd1bc8,
_runtime_stack_end=0x3fce4bd0, margin 13,360 bytes; heap 192 KiB unchanged.
RAM end=0x3fce7e60 (416-byte margin); SD-only allocator remains excluded.

Markers [FEATURE FS-APPEND 127]1 / [TEST FS-APPEND 127], ROOT/SD V127.
Hardware append/reboot validation pending; no board/card writes performed.
After I/O failure, reserved space or an indirect pointer beyond EOF may remain;
no automatic rollback/retry or torn-sector/power-loss guarantee is provided.


## Image 127 persistence / image 128 truncation — 2026-10-11

The user's latest two-boot capture is retained in docs/hardware/fs-append-v127.log.
It reads hello SD! from /note after restart. This confirms persisted appended
content, but does not show the append command, stat or full regression matrix.

Image 128 implements privileged shrink-only `truncate path length` through
shell, filesystem, device IPC and verified SD writes. It validates all direct
and single-indirect mappings before mutation, publishes the reduced size,
detaches discarded mappings, zeros partial-zone tail bytes and only then frees
zones. Emptying a file releases its indirect table too. Same-size truncation
can clean still-referenced unused mappings after failed append. Existing inode,
links and non-size metadata remain intact. No application write ABI is added.

All 44 host scripts and clean SPI2/GPIO/RAM builds pass without compiler warnings;
ELF sections/segments pass. Both endian formats, partial/zero/same-size cases,
indirect reclamation, released-space reuse, parser rejection and every complete-
write interruption are covered. Failure tests ensure no remaining mapping points
to freed storage. Root/SD mock remount and all six ELF loads pass.
SD endpoints: _iram_end=0x403743f8, _iram_ext_end=0x4038ad08,
_heap_start=0x3fca29b0, _heap_end=0x3fcd29b0,
_runtime_stack_end=0x3fce59b0 (9,808-byte margin). Heap remains 192 KiB.
The static mapping snapshot uses 1,056 bytes. RAM recovery excludes the SD-only
allocator and ends at0x3fce7e70 (400-byte margin); GPIO SD ends at0x3fce5580.

Markers [FEATURE FS-TRUNCATE 128]1 / [TEST FS-TRUNCATE 128], ROOT/SD V128.
Hardware acceptance pending; no board/card writes performed. I/O failure can
leave the shorter size visible and leak unreachable zones. No rollback/retry,
whole-volume cross-inode validation, torn-sector recovery or power-loss
atomicity is claimed. Documentation includes a disposable /trim reboot test.


## Image 128 hardware / image 129 hard links — 2026-10-11

Retained docs/hardware/fs-truncate-v128.log verifies truncate-to-zero, empty
readback, append/read reused, exec, disk and MM. Partial shrink and restart
readback after these writes are not shown. A first startup is interrupted by
another boot; cause is not established by this capture. Earlier image-125
intentional-reset clarification is preserved and not generalized to this log.

Image 129 ports MINIX link.c:do_link, preserving shared inode identity and
LINK_MAX=127. `link existing /alias` accepts existing regular files and a new
root name, reuses directory slots, and allocates no inode or data zone.
CP32 uses synchronous verified writes: increased link count precedes entry
publication, preventing an undercount at every complete-write failure point.
Failure can overcount or leave an unpublished entry; no automatic rollback,
recovery or power-loss/torn-sector atomicity is claimed. Directory links and
root growth beyond its first block remain unsupported. This is a privileged
shell operation; the application syscall ABI and timestamps are unchanged.

All 44 host scripts and clean SPI2/GPIO/RAM builds pass without warnings.
Tests cover endian metadata, shared append/truncate visibility, unchanged
allocation maps, invalid/duplicate/full/limit checks, deleted-slot reuse,
every before/after write failure, parser validation and SD-mock remount.
All six ELF applications still load. ELF sections/segments checked.
SD: _iram_end=0x403743f8, _iram_ext_end=0x4038b344,
_heap_start=0x3fca3048, _heap_end=0x3fcd3048,
_runtime_stack_end=0x3fce6050 (8,112-byte margin); heap stays 192 KiB.
RAM end=0x3fce7e60 (416-byte margin).
Markers [FEATURE FS-LINK 129]1 / [TEST FS-LINK 129], ROOT/SD V129.
Hardware pending; no board/card writes performed. Next is unlink with safe
last-link reclamation rather than treating shell maintenance as full POSIX FS.


## Image 129 hardware / image 130 file and link deletion — 2026-10-11

Retained docs/hardware/fs-link-v129.log confirms both names persist with inode14,
links2, size7 and reused!, plus ls/exec/disk/MM. The actual link/append commands
are absent, so the log is readback evidence rather than a complete test matrix.

Image130 adds rm/unlink through shell -> FS -> device IPC -> verified SD writes.
Preflight rejects directories, invalid names, unsupported geometry and open
inodes. Removing a shared name only decrements links; last-link removal clears
the inode, releases data/indirect zones, then frees the inode bit. Name and inode
references are detached before storage becomes reusable. Root/nested one-block
parents work; directory size stays unchanged and deleted slots are reusable.
The existing truncation snapshot is shared for last-link mapping validation.
MINIX link.c:unlink_file and inode.c:put_inode/free_inode are the reference.
Open-file deletion is busy (13), not POSIX deferred last-close reclamation.

All44 host scripts and clean SPI2/GPIO/RAM builds pass without warnings.
Tests cover byte orders, shared/nested/busy/invalid cases, empty/direct/indirect/
sparse reclamation, inode/zone/name reuse, parser handling and every before/after
complete-write fault. SD mock remount checks both deletion stages and reuse;
all six ELF applications still load. ELF sections/segments checked.
_iram_end=0x403743f8, _iram_ext_end=0x4038bb18,
_heap_start=0x3fca3880, _heap_end=0x3fcd3880,
_runtime_stack_end=0x3fce6880 (6,016-byte SD margin). Heap192KiB retained.
RAM runtime end0x3fce7e60 (416 bytes). Markers [FEATURE FS-UNLINK 130]1 /
[TEST FS-UNLINK 130], ROOT/SD V130. No board/card writes; hardware pending.

An error can occur after the name disappears and leave leaked allocations or
an overcount. No automatic retry, fsck, torn-sector/power-loss guarantee or
secure erasure. Last-link double/triple-indirect files and larger parent
directories remain unsupported, as does directory deletion. Device I/O lockout
until reboot remains unchanged. Follow docs/sd-root.md disposable-file test.


## README refresh / image131 rename — 2026-10-11

README now describes SD persistence, mutation commands, current validation,
six applications and exec instead of stale image118/read-only-RAM statements.
No image130 hardware results have been provided since deletion implementation.

Image131 ports a no-replacement regular-file subset of MINIX link.c:do_rename.
Shell mv/rename supports same-directory rename and cross-directory moves within
existing one-block parents. Same-directory rename rewrites its original slot;
cross-directory move increases the inode count, publishes the destination,
removes the source, then restores the count. Failure may leave both names or
an overcount, but complete-write faults never remove the only candidate name
or undercount visible links. Same-inode destinations are no-ops; different
existing targets and directory sources are rejected. No timestamps or public
application rename syscall; no torn-sector guarantee or automatic rollback.

All44 host scripts and clean SPI2/GPIO/RAM builds pass without warnings. Both
endians, descriptor/link identity, deleted/full slots, collision/invalid/limit
checks, all complete-write failures and parser tests pass. SD-mock remount
verifies both rename forms and all six application ELFs still load. ELF
sections/segments and whitespace checks pass.
_iram_end=0x403743f8, _iram_ext_end=0x4038c480,
_heap_start=0x3fca4278, _heap_end=0x3fcd4278,
_runtime_stack_end=0x3fce7280 (3,456-byte margin). Heap192KiB preserved;
RAM end0x3fce7e60 (416 bytes). Placement headroom is now tight for future work.
Markers [FEATURE FS-RENAME 131]1 / [TEST FS-RENAME 131], ROOT/SD V131.
Hardware pending; no board/card writes. Acceptance sequence in docs/sd-root.md.


## Image131 hardware / image132 chmod — 2026-10-11

Retained docs/hardware/fs-rename-v131.log confirms create aaa and same-directory
rename, then /boot/moved content aaa after restart. It omits the cross-parent
command, inode/link comparison and full exec/disk/MM matrix. No new image130
delete/reclaim hardware evidence was supplied.

Image132 adds numeric chmod000–777 (optional leading zero), files/directories,
two-byte inode mode update, shared hard-link/fstat visibility and existing
execute-bit enforcement. MINIX protect.c:do_chmod is the reference; CP32's
trusted shell replaces owner checks and synchronous verified writes replace
dirty inode flushing. Special bits cannot be set and existing ones are cleared;
type/content/allocations/other inode fields remain unchanged. No timestamps or
full read/write/search access model is claimed. No new hardware registers.

All44 scripts and clean SPI2/GPIO/RAM builds pass without warnings; ELF checks
pass. Byte orders, no-op/zero/invalid/directory/special modes, exact non-mode
preservation, read/write failures, shared/open metadata and parser validated.
Production exec replacement rejects after chmod644 without MM staging or
process changes; restoring execute bits permits the existing success tests.
SD-mock remount/restore and all six ELF loads pass.
_iram_end=0x403743f8, _iram_ext_end=0x4038c7f8,
_heap_start=0x3fca4648, _heap_end=0x3fcd4648,
_runtime_stack_end=0x3fce7650 (2,480-byte margin). Heap192KiB unchanged;
RAM end0x3fce7e60 (416 bytes). Larger resident features need placement work.
Markers [FEATURE FS-CHMOD 132]1 / [TEST FS-CHMOD 132], ROOT/SD V132.
Hardware pending; no board/card writes. Write failure may leave the new mode
visible and latches further writes until reboot; no power-loss guarantee.


## Image132 hardware / image133 blinking input cursor — 2026-10-11

The attached chmod log is retained in docs/hardware/fs-chmod-v132.log. It
confirms execute-bit removal rejects echo, then restoration permits output
and exit0. Reboot-persistent modes/aliases are not shown.

Image133 adds a10x10 filled white square cursor with a30-tick half-period.
MINIX console.c:flush separates hardware cursor position from text; the
Cardputer uses a software overlay through its existing LCD pixel path instead
of the PC6845 cursor register. No new peripheral behavior is assumed. Only
TTY task context calls the renderer, after queued input is transferred/replied.
Clock interrupts retain coalesced notification only. Pending reads with ECHO
show the cursor; completed/non-echoing reads hide it. Underlying painted glyphs
are restored without changing textbuf or logical cursor coordinates. Batches,
clear and deferred Enter remove the overlay first, preserving scroll batching.
At pending right-edge wrap the cursor stays on the last cell until text wraps.

All44 host scripts and clean SPI2/GPIO/RAM builds pass without warnings;
ELF sections/segments and whitespace checks pass. Pixel-model tests check exact
square pixels, half-period/tick wrap, text preservation, nonblank restoration,
typing/backspace, edge wrapping, deferred scrolling, clear, batches and fault
suppression. TTY tests check read/echo gating and no display work from clock
notification. Both recovery and default builds include the cursor.
SD: _iram_end=0x40374624, _iram_ext_end=0x4038c834,
_heap_start=0x3fca46a0, _heap_end=0x3fcd46a0,
_runtime_stack_end=0x3fce76a0 (2,400-byte margin); heap192KiB preserved.
RAM: _iram_end=0x40374614, _iram_ext_end=0x40387dd8,
_runtime_stack_end=0x3fce7ec0 (320-byte margin). Display helpers follow the
existing display.c section placement; both IRAM endpoints were inspected.
Markers [FEATURE TTY-CURSOR 133]1 / [TEST TTY-CURSOR 133], ROOT/SD V133.
Visual hardware acceptance remains pending; no board/card writes performed.


## Image133 hardware / image134 nested creation — 2026-10-11

User confirms the blinking cursor works; supplied log also shows hello --line
input and exit0, followed by pwd. Retained as an explicitly labeled excerpt in
docs/hardware/tty-cursor-v133-excerpt.log. No exhaustive visual edge-case claim.

Image134 ports parent lookup from MINIX open.c:new_node/last_dir to create.
Shell accepts absolute/cwd-relative names inside existing directories, keeps
one-block parent/name/text bounds, and updates the selected parent inode only.
The shared mutation_location resolver serves create and rename; old root-only
API remains compatible. Duplicate/missing/non-directory/full-parent errors
precede writes. Data and inode are verified before directory publication.
No new directory creation, permission model or application write ABI yet.

All44 host scripts and clean SPI2/GPIO/RAM builds pass without warnings;
ELF placement and whitespace checks pass. Tests cover both byte orders, actual
cwd normalization, root-vs-parent isolation, identical names in different
parents, reuse/rejection and every complete-write failure. SD-mock remount
checks nested create/read/append/rename/delete, and all six existing ELF loads.
_iram_end=0x40374624, _iram_ext_end=0x4038c89c,
_heap_start=0x3fca4700, _heap_end=0x3fcd4700,
_runtime_stack_end=0x3fce7700 (2,304-byte margin); heap192KiB preserved.
RAM end0x3fce7ec0 (320 bytes). Markers [FEATURE FS-CREATE-PATH 134]1 /
[TEST FS-CREATE-PATH 134], ROOT/SD V134. Hardware pending; no board/card writes.
Failure can leak reservations or leave a successfully published file despite
an error. No rollback/retry/torn-sector guarantee. Next growth needs SRAM care.


## Image134 hardware / image135 mkdir — 2026-10-12

Retained docs/hardware/fs-create-path-v134.log proves nested create/read/stat,
same/cross-directory moves, removal and exec. No reboot persistence or complete
error matrix is shown, so those acceptance checks remain open.

Image135 implements mkdir with shared create_node allocation, directory0755,
size32, links2 and initialized dot entries; parent count increment is verified
before directory publication. MINIX open.c:do_mkdir/new_node is the reference.
Existing paths never overwrite; parents must exist and fit one1024-byte block.
Missing parents, inode/zone exhaustion and link limit127 are rejected before
writes. No process umask, credentials, timestamps, rmdir or directory rename.
Failed writes can leak allocations or overcount parents; no unsafe rollback,
retry or torn-sector/power-loss claim. No new peripheral behavior is assumed.

All44 host scripts and clean SPI2/GPIO/RAM builds pass without warnings.
Both byte orders, nested tree/file/traversal, links, slots, invalid/space/limit
cases and all24 before/after write boundaries pass. SD-mock remount verifies
nested note and parent inode; all six ELFs load. Parser/cursor regressions and
ELF sections/segments pass. _iram_end=0x40374624, _iram_ext_end=0x4038cc84,
_heap_start=0x3fca4b30, _heap_end=0x3fcd4b30,
_runtime_stack_end=0x3fce7b30 (1,232-byte margin). Heap192KiB unchanged.
RAM end0x3fce7eb0 (336 bytes); mkdir is excluded with other SD mutation commands.
Markers [FEATURE FS-MKDIR 135]1 / [TEST FS-MKDIR 135], ROOT/SD V135.
Hardware pending; no board/card writes. Next larger features need SRAM planning.


## Image135 hardware / image136 rmdir — 2026-10-12

User confirms mkdir works and says the capture was garbled by their handling.
Retained docs/hardware/fs-mkdir-v135.log reads the nested note after boot.
No crash is inferred from garbled diagnostics; full hardware matrices remain
limited to commands actually visible and the user's explicit confirmation.

Image136 ports MINIX link.c:remove_dir emptiness, dot, root and cwd guards.
Shell rmdir accepts empty1024-byte directories, rejects open handles, validates
self/parent entries and requires links2. Shared remove_node handles unlink and
rmdir. Ordering is parent name removal, child inode clearing, parent-count
reduction, zone release then inode-bit release. Uncertain writes stop without
rollback; failures may leak or overcount but never free a still-visible inode
at complete-write boundaries. No recursive deletion or power-loss guarantee.

All44 scripts and clean SPI2/GPIO/RAM builds pass without warnings. Endian,
nonempty/tombstone/cwd/open/root/dot/corruption/reuse cases and all five write
boundaries pass. SD-mock remount covers child/parent removal and recreation;
six app ELFs load and existing unlink/cursor tests pass. ELF placement checked.
_iram_end=0x40374624, _iram_ext_end=0x4038ceac,
_heap_start=0x3fca4d98, _heap_end=0x3fcd4d98,
_runtime_stack_end=0x3fce7da0 (608 bytes). Heap192KiB unchanged; RAM end0x3fce7eb0
(336 bytes). Resident headroom must be addressed before larger additions.
Markers [FEATURE FS-RMDIR 136]1 / [TEST FS-RMDIR 136], ROOT/SD V136.
Hardware pending; no board/card writes performed. Test sequence in docs/sd-root.md.


### 2026-10-12 — FS memory headroom, image137

Image136 hardware capture confirms nonempty rejection and ordered child/parent
removal; saved as docs/hardware/fs-rmdir-v136.log. Broader hardware tests remain.
The image136 SD margin of608 bytes blocked substantial feature growth. FS-only
-Os plus per-function linker collection recovers5680 bytes, leaving6288 bytes.
This does not enlarge the192KiB heap or reduce stacks. MINIX FS logic and disk
format are unchanged; FS remains resident in extended internal SRAM.
Image137 SD: _iram_end=0x40374624, _iram_ext_end=0x4038b884,
_heap_start=0x3fca3770, _heap_end=0x3fcd3770,
_runtime_stack_end=0x3fce6770. RAM runtime end=0x3fce7150;
GPIO SD end=0x3fce6340. All44 scripts and three clean builds pass without warnings.
Optimized mutation tests retain UBSan and failure-injection checks. ELF sections,
segments and reachable filesystem symbols checked. Hardware acceptance pending:
FS-MEMORY137 / ROOT/SD V137. No flash or card modification performed.

### 2026-10-12 — nested hard-link destinations, image138

Image137 hardware validates FS deletion, SD/MM and exec (fs-memory-v137.log).
Image138 removes the shell/root-only hard-link restriction using MINIX-style
parent lookup and CP32's existing one-block mutation resolver. Increments are
persisted before entry publication; the selected parent inode, not root inode,
is extended. Failure may overcount but does not reclaim visible data. No new
on-disk format or heap/stack sizing changes. All44 scripts and three clean
builds pass; target hardware tests remain pending. SD _iram_end=0x40374624,
_iram_ext_end=0x4038b844, runtime end=0x3fce6730 (6352 bytes headroom).
No board or SD card writes performed. Markers FS-LINK-PATH138, ROOT/SD V138.

### 2026-10-12 — cross-sector patch, image139

Image138 capture confirms /links/alias reads shared after boot; wider link
acceptance remains unverified. Image139 removes the maintenance patch's sector
boundary rejection. Preflight maps both chunks before writes, including disjoint
zones; the verified writer is called at most twice. Missing maps fail before any
write. I/O failure may leave a changed prefix; cache is invalidated after each
attempt. EOF, executable protection, 64-byte cap and no-allocation remain.
All44 host scripts and clean SPI2/GPIO/RAM builds pass. Added optimized UBSan
boundary and failure checks plus SD-mock remount readback. SD _iram_end=0x40374624,
_iram_ext_end=0x4038b8b4, runtime end=0x3fce6790 (6256 bytes headroom).
Hardware validation pending, FS-PATCH-SPAN139 / ROOT/SD V139. Nothing flashed.

### 2026-10-13 — independent file copy, image140

Image139 logs cover169-byte readback and exec/SD/MM; sector crossing remains
hardware-unverified. Image140 adds trusted-shell cp using64-byte streaming
through create/append, independent allocation and mode application after data.
No overwrite or rollback: errors may leave a partial destination. Empty copies
retain a zeroed allocated zone until reclaimed; no change to the public create
helper's nonempty input contract. Source data/metadata remain untouched.
All44 scripts and clean SPI2/GPIO/RAM builds pass without warnings. Both byte
orders, every write failure and SD remount tested; ELF layout checked.
SD _iram_end=0x40374624, _iram_ext_end=0x4038bc6c,
_runtime_stack_end=0x3fce6be0 (5152 bytes headroom); heap/stacks unchanged.
Hardware pending: FS-COPY140, ROOT/SD V140. No flash or SD writes performed.

### 2026-10-13 — image140 syscall halt / image141 frame-check fix

Reported EXCCAUSE=1 EPC1=0x40374360 PS=0x110 after cp/patch/cat. This is the normal
cp32_ipc_trap SYSCALL, not a bad filesystem instruction. irq_user sends rejected
IPC frames to exception_dump. Runtime checks demanded a15!=0 even though -Os
filesystem code assigns zero to that preserved general register. A timer-saved
frame can therefore fail scheduler/IPC return validation. This source bug matches
the intermittent symptom; exact rejected registers were not printed in image140.
Fixed runtime validity checks to accept any a15 and preserve it. Stack alignment,
a1/SP equality and ownership/runnable invariants remain. Initial-only probe
expectations are unchanged. Actual validator is exercised by host IPC tests with
zero a15 across blocking/wakeup and return; invalid stack/PC cases still reject.
All44 scripts and three clean builds pass. _iram_end=0x40374620,
_iram_ext_end=0x4038bc6c, runtime end=0x3fce6be0, margin5152 bytes. Hardware pending:
CTX-A15 141 / ROOT/SD V141. Nothing flashed or written to the card.

### 2026-10-13 — empty creation, image142

Image141 supplied log repeats cat without exception and completes cleanup/SD/MM;
retained ctx-a15-v141.log. Image142 uses MINIX NO_ZONE-style empty inodes rather
than reserving a zeroed data block. Empty create and copy update no zone bitmap;
append retains existing allocate-before-EOF ordering. Existing-file rejection,
nonempty creation and mkdir semantics remain. Tested both byte orders, full
zone bitmap, empty-copy independence, deletion, write faults and SD remount.
ELF _iram_end=0x40374620, _iram_ext_end=0x4038bc70,
runtime end=0x3fce6be0 (5152 bytes margin), heap/stacks unchanged. Hardware pending,
FS-EMPTY142 / ROOT/SD V142. Nothing flashed or written to hardware.

Image142 validation: all44 scripts pass (43 in the full run, then the corrected
empty-file allocation assertion suite rerun successfully). All three clean
builds pass without warnings; ELF sections/segments inspected.


## Image143 — writable application descriptors

Image142 hardware output confirms empty create, stat, append, read and removal.
Image143 APP-WRITE adds application ABI v9 open/create/exclusive/truncate/append,
regular-file write, dup, shared offsets, inode refresh across independent opens,
sparse and single-indirect allocation, errno/short-write reporting and exec/exit
handle lifetime. MINIX access/open-description semantics are retained within
CP32's four-handle trusted application and existing 263 KiB mutation limits.
No new heap, stack, MMU or peripheral behavior is assumed. Synchronous SD
readback and write-disable-on-fault remain; no crash-recovery guarantee is added.

Implementation and host coverage are present; hardware acceptance is pending,
so this milestone is not marked complete. Install matching firmware and SD
`/boot/hello`, run `hello --file`, fully restart, then `hello --check` and
`rm wtest`. See README for expected output and existing-file handling.

Image143 validation: all44 host test scripts pass, including ABI request bounds,
production hello write/reboot-check paths, writable duplicate handles across
exec, SD-driver remount, little/big-endian allocation and injected write faults.
Clean default SPI2, GPIO-SPI and RAM-recovery cross-builds pass image-layout
checks. Default ELF inspection: `_iram_end=0x40374620`,
`_iram_ext_end=0x4038c56c`, `_runtime_stack_end=0x3fce7530`; 2768 bytes remain
before the application alias boundary. Heap remains192 KiB. The host headroom
floor is now2 KiB (previously4 KiB); the linker boundary is unchanged.
Hardware not flashed or tested by this work; acceptance remains pending.


## Image144 — correct SD application-open selection

Hardware capture `docs/hardware/app-write-v143.log` confirms image143 boots and
reads SD directories, but `hello --file` exits20 without creating `/wtest`;
`hello --check` then exits31. No exception appears. Exit20 was previously
misdocumented as only EEXIST; it covers any initial-open failure.

Root cause: rootdisk.h defines CP32_ROOT_RAM=0 for SD, while the new shell
bridge used #ifndef, supplying no writer and returning EROFS. Use numeric
#if conditions throughout the new bridge/descriptor code. This preserves
MINIX common_open's writable-create semantics and CP32's read-only recovery
policy, without changing Xtensa ABI, memory bounds or peripheral behavior.
Host application/exec tests now compile with explicit CP32_ROOT_RAM=0, matching
the production setting; error-message tests cover existing and missing files.
Hello reports both stage and errno on failure. Image marker APP-WRITE144,
ROOT/SD V144. Hardware revalidation remains pending; run `hello --file`, reboot,
`hello --check`, `rm wtest`, `hello --exec` with matching firmware/application.

Image144 validation: all44 host test scripts pass, including the explicit-zero
SD configuration and failure diagnostics. Clean SPI2, software-SPI and RAM
builds pass with no compiler warnings; ELF/image layout checks pass.
`_iram_end=0x40374620`, `_iram_ext_end=0x4038c570`,
`_runtime_stack_end=0x3fce7530` (2768-byte margin). No hardware flash or card
write was performed; corrected hardware behavior is pending user validation.


## Image145 — optional embedded application updater

`make updater` / `make flash-updater` select UPDATE_APPS=1 and build-updater;
normal images exclude the `apps` command, updater object and generated payload.
Six built ELF applications are embedded in internal DRAM. The temporary build
uses a160 KiB heap rather than192 KiB; all stacks and application bounds remain.
The updater reuses MINIX open/truncate/write/chmod behavior and CP32's serialized
FS/verified SD writes. No new hardware access or flash mapping is introduced.
It rejects directory/hardlink targets, skips identical files, clears execute
permission during in-place replacement and restores0555 after complete readback.
Failure stops the batch; no atomic replacement or rollback is claimed. Reboot
before retry after an SD I/O error. Other SD files and the volume are retained.

Feature/TEST APP-UPDATE145, ROOT/SD V145; optional UPDATER145 enabled tag.
Hardware validation pending: flash updater, `apps` twice, `hello --file`, reboot,
`hello --check`, cleanup `rm wtest`, `hello --exec`; then flash normal firmware
and confirm updated apps still run. Do not mark this hardware-unverified item
complete. README documents build and recovery instructions.

Image145 validation: all45 host test scripts pass. Updater tests install the
actual six generated ELF payloads and verify no-write repeat installation;
replacement, hardlink/directory rejection and sampled write-failure retries
also pass. Normal, RAM, software-SPI, updater SPI2 and updater software-SPI
clean cross-builds pass without warnings and pass image-layout validation.
Normal ELF excludes payload/updater symbols and retains192 KiB heap. Updater
ELF has160 KiB heap, `_iram_end=0x40374630`, `_iram_ext_end=0x4038c8d0`,
`_runtime_stack_end=0x3fce36a0`; updater code is in extended internal IRAM and
payload in DRAM. Hardware updater validation remains pending. No flash or
physical SD-card writes were performed by the agent.


## Image146 — per-process filesystem state

[x] Writable application file milestone: user reports updater success, and
`docs/hardware/fs-app-write-v145.log` confirms File IO OK for --file/--check,
normal app exit and deletion on clean image145. Updater output was lost; the
retained capture has one boot, not a reboot between the two test commands.

Image146 FS-PROC adds fproc records, inherited cwd/root/identity/umask, separate
owned fd namespaces and stdin references, shared open descriptions, clone
rollback, close-on-exec at successful commit and exit cleanup. ABI10 exposes
chdir/getcwd/umask and descriptor/status fcntl. Production requests select the
kernel-bound child record; applications cannot provide a target PID. MINIX
fproc.h and misc.c fork/exec/exit semantics guide the implementation. CP32
retains the trusted single-foreground execution model and serialized FS; no
new privilege/MMU boundary, general fork or credential enforcement is claimed.
The shared backend's private bounded metadata is compacted, with compile-time
size checks, to retain the192 KiB heap and all stacks. Application FS dispatch
and pointer validation now live in the existing size-optimized FS module.

Hardware validation pending: updater `apps`, then clean146 firmware; `cd /`,
`pwd`, `hello --state`, `pwd`, `cat statefile`, `rm statefile`, repeat state test
and removal, then `hello --exec`. Expect cwd unchanged, FS state OK and ok!.
Do not mark the per-process milestone hardware-complete before that capture.

Image146 validation: all46 host test scripts pass, including explicit-client
isolation, creation masks, inherited identities, shared offsets/status/stdin,
local CLOEXEC flags, clone exhaustion rollback and fresh teardown. Production
hello --state/child paths pass host integration; injected exec read failures
retain flagged descriptors, while successful commit closes them. Pointer spans,
failed/empty chdir, small getcwd buffers and inactive records are covered.
Five clean builds (SPI2, GPIO-SPI, RAM, updater SPI2 and updater GPIO-SPI) pass
without compiler warnings; ELF/image sections and segments pass inspection.
Default `_iram_end=0x40374620`, `_iram_ext_end=0x4038c730`,
`_runtime_stack_end=0x3fce7800`:2048 bytes of placement margin,192 KiB heap.
Updater `_iram_ext_end=0x4038caa0`, runtime end0x3fce3cf0,160 KiB heap.
RAM runtime end0x3fce7e40;128 KiB heap and all stack sizes are preserved.
RAM's demo hello omits only the new SD-writing state acceptance command; the
kernel process-state API is present. This prevents the larger embedded demo
payload from overlapping the fixed application slot. No safety/linker bounds
were lowered. Hardware image146 validation remains pending; nothing flashed.


## Image146 hardware acceptance — 2026-10-15

[x] Per-process filesystem state acceptance passes on updater and clean firmware.
Retained captures: `docs/hardware/fs-proc-v146-updater.log` and
`docs/hardware/fs-proc-v146-clean.log`. The updater installs hello/echo, skips
four identical applications and reports Apps update OK. The first boot has
UPDATER146 enabled; the subsequent clean boot has FS-PROC146 without that tag.
Both execute hello --state with FS state OK and exit0, preserve shell cwd `/`,
and remove statefile successfully. The clean boot additionally reads `ok!`
from statefile. This validates the self-test's cwd/mask, descriptor sharing,
failed-exec preservation and successful-exec CLOEXEC behavior on hardware.
`cd statefile` returning error8 in the first capture is expected: it is a file,
not a directory. Neither capture contains an exception. The updated application
survives flashing clean firmware; statefile itself was deleted before reboot,
so these captures do not establish its persistence across that reboot.
General fork/concurrent applications and credential enforcement remain outside
this milestone. Documentation-only evidence update; no firmware changes.


## Image147 — open-file unlink lifetime

MINIX link.c unlink_file and inode.c put_inode separate directory links from
live inode references. CP32 now removes regular-file names while retaining
open inodes and allocations until the final backend reference closes. Pending
last-link removal attaches its writer to all open descriptions, including
read-only ones; access flags remain unchanged. Zero-link inode reads/fstat are
accepted only while a matching reader/inode has a live descriptor. Final close
resnapshots current mappings, so allocations made after unlink are also freed.
Duplicate, separate-open, process-clone, exec and exit lifetimes share this
path. Directory removal retains its existing restrictions. ABI11 adds unlink.

Write ordering remains detach-before-free; uncertain writes may leak, never
promise rollback or orphan recovery across reboot. Close consumes its fd even
when reclamation fails, and the app namespace drops that owned reference too.
The shell-service C compilation now uses -Os (like FS); IRQ/assembly/context
sources, call0 ABI, memory boundaries, heap and stack reservations are unchanged.
This recovers space for continued service growth without weakening the layout
check. RAM recovery excludes SD-writing acceptance commands and returns EROFS.

Feature/TEST FS-UNLINK147, ROOT/SD V147, optional UPDATER147 enabled. Hardware
acceptance pending: update with apps, run hello --unlink twice, ls (no utest),
then hello --state/cleanup and hello --exec. Do not mark hardware complete yet.

Image147 validation: all47 host test scripts pass. Coverage includes production
hello acceptance, bounded unlink requests, hard links, both disk byte orders,
zero-link read/write/fstat, duplicated/separate opens, same-name replacement,
indirect growth after unlink, final-close bitmap reuse, close-before/after-write
fault injection, clone/CLOEXEC/exit cleanup, and SD-driver unlink/readback/remount.
Clean default SPI2, GPIO-SPI, RAM, updater SPI2 and updater GPIO-SPI builds pass
without warnings and pass ELF/image layout checks. Default IRAM end0x40374620,
extended end0x4038b4a8, runtime end0x3fce6480 (7040-byte margin); heap192 KiB.
Updater extended end0x4038b768/runtime end0x3fce2ba0, heap160 KiB. RAM runtime
end0x3fce70f0, heap128 KiB. Stack reservations and linker bounds are unchanged.
Image147 hardware validation is pending. No flashing or physical SD writes
were performed by the agent.

## Image148: application directory creation

Image147 hardware acceptance: the supplied updater-boot log shows `apps`
succeeding, `hello --unlink` passing twice with exit0, and `ls` showing no
utest residue. Capture: `docs/hardware/fs-unlink-v147.log`. This confirms the
reported unlink scenario; it is not evidence of a clean-image reboot test.

ABI12 adds `cp32_mkdir(path, mode)` through the application IPC boundary,
process cwd and umask, and the existing synchronous SD filesystem. Following
MINIX open.c do_mkdir, requested rwx bits are masked by the process umask.
The inode mode and dot entries are initialized before directory publication;
parent link counts use the existing safe ordering. No new Xtensa mechanism is
needed: trusted call0 callbacks, bounded copied request records and single FS
ownership remain unchanged. RAM recovery returns EROFS. Existing limits remain:
one-block writable directories, no credential enforcement, no transactional
power-loss recovery. Application rmdir/link/rename are separate future work.

Marker: FEATURE/TEST APP-MKDIR148, SD/ROOT V148, optional UPDATER148.
Hardware validation pending: install via apps, run hello --dir (Mkdir OK,
exit0), inspect stat dtest and stat dtest/sub, then rmdir dtest/sub and
rmdir dtest. Repeat hello --dir after cleanup. Shell pwd should remain /.
The test uses exclusive directory creation and does not overwrite an existing
dtest; an existing directory produces exit70. Successful tests leave the two
empty directories for inspection and manual cleanup.

Image148 build validation: all 47 host test scripts pass, including production
hello --dir, runtime ABI/error handling, malformed IPC records, both filesystem
byte orders, and existing mkdir publication fault injection. Clean normal,
updater, RAM recovery, GPIO-SPI and GPIO-SPI updater builds pass without compiler
warnings; ELF/image layout checks pass. Default IRAM end0x40374620, extended
end0x4038b550, runtime end0x3fce6530 (6864 bytes below the application boundary).
Updater runtime end0x3fce2ea0; RAM end0x3fce7120. Heap and stack reservations are
unchanged. Hardware validation remains pending; no flashing was performed.

[x] Image148 application mkdir hardware acceptance passed on updater and clean
boots. Both logs show Mkdir OK/exit0, shell cwd /, expected directory link counts,
successful cleanup and no residual dtest. Clean image rejects apps as intended.
Captures: docs/hardware/app-mkdir-v148-updater.log and
 docs/hardware/app-mkdir-v148-clean.log.

## Image149: application hard links (hardware pending)

ABI13 adds cp32_link(source, destination) through the runtime, bounded IPC
record and process filesystem dispatch. Both paths resolve against the process
cwd. The existing SD link implementation preserves inode identity, shared data,
link counts and deferred open-file reclamation. Duplicate names are rejected;
127 links returns EMLINK. RAM recovery returns EROFS.

MINIX reference: src/fs/link.c do_link resolves both paths and increments the
same inode's link count. CP32 has one mounted filesystem and trusted call0
applications; it rejects directory hard links and does not enforce credentials.
No architecture-specific register or context change is needed. Fixed-size
512-byte request validation precedes access; all filesystem work remains under
the single FS owner. Existing durable link-count-before-name ordering and
uncertain-I/O leakage policy are unchanged. One-block writable-directory limits
remain; this milestone does not add directory growth or application rmdir.

FEATURE/TEST APP-LINK149, SD/ROOT V149, optional UPDATER149 identify the image.
Hardware: install apps with updater, run hello --link twice. Expect Link OK and
Hello exit=0 each time, shell pwd /, no /ltest or /boot/lalias afterward. The
acceptance command creates /ltest exclusively, links it into /boot using relative
paths, checks shared writes, duplicate/missing-source errors, link counts and
last-name deletion with open descriptors; successful runs clean up both names.
No hardware validation or flashing has been performed for image149.

Image149 validation: all 47 host scripts pass, including production hello link
acceptance, runtime null/overlong/old-ABI errors, malformed two-path IPC records,
and existing little/big-endian link publication and fault-injection coverage.
Clean normal, updater, RAM recovery, GPIO-SPI and GPIO-SPI updater builds pass
without compiler warnings. ELF sections/segments and image checks pass. Default
IRAM end0x40374620, extended end0x4038b5c4, runtime end0x3fce65b0 (6736-byte
margin below application data). Updater runtime end0x3fce31e0, RAM end0x3fce7150.
Heap/stack reservations are unchanged. Hardware status remains pending.

[x] Image149 hard-link hardware acceptance passed on the supplied updater boot:
apps succeeded, hello --link passed twice with exit0, shell pwd remained /,
and listings showed no ltest or lalias. Capture:
docs/hardware/app-link-v149-updater.log. No clean-image boot was supplied here.

## Image150: application chmod (hardware pending)

ABI14 adds cp32_chmod(path, mode) through runtime, validated request and process
cwd resolution to the existing synchronous inode-mode writer. Modes0000..0777
are supported; unsupported bits return EINVAL. Umask does not apply. The change
preserves inode identity/type, contents, mappings, link count and other metadata.
Hard links observe the same mode; open descriptors retain their open-time access.
RAM recovery returns EROFS. No descriptor slot is consumed by chmod.

MINIX reference: src/fs/protect.c do_chmod updates inode mode without recreating
the file. CP32 remains a single-owner, trusted call0 environment; credential
ownership/group checks, special bits and ctime are not implemented. Existing
aggregate read/write/execute checks apply to new opens/exec; directory search
permissions are not enforced. No Xtensa interrupt/context changes are needed.
The invariant is validation before request access and unchanged inode ownership
and open-file lifetime. Existing verified SD writes and uncertain-I/O policy apply.

FEATURE/TEST APP-CHMOD150, SD/ROOT V150, optional UPDATER150 identify this image.
Hardware acceptance pending: install apps then hello --mode twice. Expect Chmod
OK and Hello exit=0, shell pwd /, and no /mtest or /boot/malias residue. The test
creates its source exclusively and cleans up on success. It verifies relative
paths, shared mode through a hard link, umask independence, failed new opens,
continued read/write through the original descriptor, fstat refresh and invalid
mode rejection. No flashing or physical SD writes were performed by the agent.

Image150 validation: all 47 host test scripts pass, including production chmod
acceptance, runtime null/long-path/old-ABI handling, invalid flags/modes and
malformed IPC records, plus existing endian and fault-injection chmod coverage.
Clean normal, updater, RAM recovery, GPIO-SPI and GPIO-SPI updater builds pass
without compiler warnings and pass image-layout checks. ELF sections/segments
inspected: default IRAM end0x40374620, extended end0x4038b5d8, runtime end
0x3fce65c0 (6720-byte margin). Updater runtime end0x3fce3450; RAM end0x3fce7140.
Heap and stack reservations are unchanged. Hardware status remains pending.

[x] Image150 chmod hardware acceptance passed on the supplied updater boot:
apps succeeded, hello --mode returned Chmod OK/exit0 twice, pwd stayed / and
listings showed no mtest/malias residue. Capture:
docs/hardware/app-chmod-v150-updater.log. A clean-image boot was not supplied.

## Image151: application rmdir (hardware pending)

ABI15 adds cp32_rmdir(path). Runtime and kernel validate the terminated path;
relative lookup uses process cwd. The production owner supplies both live FS
records (foreground application and suspended shell), protecting their working
directories by inode identity. The filesystem also rejects open directories,
non-empty directories and root. Literal terminal . or .. components are rejected
before normalization. Successful removal uses the existing detach-before-free
path and adjusts the parent's link count. EBUSY and ENOTEMPTY have explicit
application error mappings. RAM recovery returns EROFS.

MINIX reference: src/fs/link.c remove_dir checks emptiness, dot components,
root and every process cwd. CP32 has only the two live foreground FS clients;
future concurrent process support must supply all live cwd records. This adds
no Xtensa context or register changes: trusted call0 IPC, validated spans and
single FS ownership remain unchanged. Open-directory removal is conservatively
rejected rather than deferred. One-block directory mutation, credential and
power-loss recovery limits remain unchanged.

FEATURE/TEST APP-RMDIR151, SD/ROOT V151, optional UPDATER151 identify the image.
Hardware pending: install apps then hello --rmdir twice. Expect Rmdir OK and
Hello exit=0 both times, shell pwd / and no rtest. The test verifies own-cwd,
root, dot, non-empty and open-directory rejection, file-vs-directory errors,
parent link counts, cleanup and recreation. A separate host integration test
protects the suspended shell cwd. No flashing was performed by the agent.

Image151 validation: all 47 host test scripts pass; production application
integration passed again after final cleanup. All five clean build variants
(normal, updater, RAM, GPIO-SPI and GPIO-SPI updater) pass without compiler
warnings and pass image-layout checks. ELF sections/segments inspected: default
IRAM end0x40374620, extended end0x4038b790, runtime end0x3fce6780 (6272-byte
margin below application data). Updater runtime end0x3fce3800; RAM end0x3fce7170.
Heap and stack reservations are unchanged. Hardware validation remains pending.

[x] Image151 rmdir hardware acceptance passed on the supplied updater boot:
apps succeeded, hello --rmdir returned Rmdir OK/exit0 twice, pwd stayed / and
ls showed no rtest residue. Capture: docs/hardware/app-rmdir-v151-updater.log.
This log does not establish a clean-image boot result.

## Image152: application no-replacement rename (hardware pending)

ABI16 adds cp32_rename_noreplace(source, destination), resolving both paths
against application cwd and reusing the existing regular-file rename backend.
The bounded two-path IPC record is validated before access. Same-directory
renames rewrite the entry; cross-directory moves use the established counted
link publication sequence. Inode identity, contents, mode and live descriptors
are preserved. A different inode at the destination returns EEXIST; a same-path
or same-inode alias is a no-op. RAM returns EROFS. Cross-directory link-count
exhaustion now maps to EMLINK rather than generic unsupported.

MINIX reference: src/fs/link.c do_rename resolves both parents and preserves
inode identity. This remains CP32's explicitly named no-replacement subset:
directory moves and destination replacement are not implemented. No claim of
POSIX-complete rename or power-loss atomicity is made. Uncertain writes can
leave both names or an overcount. One-block writable-directory limits remain.
The Xtensa call0, single-owner FS, request bounds and descriptor ownership
invariants are unchanged; no hardware register/context changes were required.

FEATURE/TEST APP-RENAME152, SD/ROOT V152, optional UPDATER152 identify the image.
Hardware pending: update apps, then hello --move twice. Expect Rename OK and
Hello exit=0 each time, pwd /, no ntest. The test creates a private directory,
checks same-directory and cross-directory moves, occupied destination errors,
open descriptor I/O and same-inode no-ops, then removes all test artifacts.
No flashing or physical SD writes were performed by the agent.

Image152 validation: all 47 host scripts pass, including production application
rename, runtime version/null/length errors, malformed IPC records, and existing
little/big-endian rename publication and fault tests. All five clean firmware
variants (normal, updater, RAM, GPIO-SPI, GPIO-SPI updater) build without compiler
warnings and pass image-layout checks. ELF sections/segments inspected: default
IRAM end0x40374620, extended end0x4038b798, runtime end0x3fce6790 (6256-byte
margin). Updater runtime end0x3fce3b00; RAM end0x3fce71a0. Heap and stack
reservations are unchanged. Hardware validation remains pending.

[x] Image152 rename hardware acceptance passed on the supplied updater boot:
hello --move returned Rename OK/exit0 twice, pwd stayed / and ls showed no ntest.
Capture: docs/hardware/app-rename-v152-updater.log. No clean boot was supplied.

## Image153: descriptor file resizing (hardware pending)

ABI17 adds cp32_ftruncate(fd, length) for writable regular-file descriptors.
Shrinking reuses inode truncation/reclamation; growth publishes a larger EOF
with sparse holes. Before publishing growth, every mapped byte entering the
visible range is zeroed, including stale mappings from interrupted writes.
Growth never allocates blocks. Shared descriptor offsets remain unchanged;
independent readers refresh metadata. Open zero-link inodes are supported.
Lengths are nonnegative signed32-bit bytes and bounded by the superblock maximum
and direct/single-indirect limit263 KiB; oversized lengths return EFBIG. RAM
recovery returns EROFS. Read-only/invalid application descriptors return EBADF.

MINIX reference: link.c truncate releases inode zones and filedes.c separates
shared open descriptions from descriptors. CP32 combines that existing shrink
path with sparse extension and a descriptor-facing runtime operation; this is
not a claim that MINIX2 exposes this exact added API. Xtensa differences remain
bounded call0 IPC and one FS owner. No interrupt/context changes were made.
The preserved invariant is inode identity and descriptor offset/lifetime;
shrink detaches before freeing, growth zeroes before exposing EOF. Uncertain
writes may still partially commit or leak; there is no transactional recovery.
The shell's existing shrink-only truncate command remains unchanged.

FEATURE/TEST APP-RESIZE153, SD/ROOT V153, optional UPDATER153 identify the image.
Hardware pending: update apps then hello --size twice. Expect Resize OK and
Hello exit=0, pwd / and no ztest. The test checks read-only rejection, dup offset
preservation, independent metadata refresh, shrink/regrow zeroing, sparse growth
past the direct range, indirect allocation and shrink after unlink, bounds,
and final descriptor cleanup. No flashing was performed by the agent.

Image153 validation: all 47 host scripts pass. New tests cover sparse extension
through the maximum size without bitmap allocation, zeroing stale allocated
tails, every growth write failure before/after commit in both disk byte orders,
production hello acceptance and runtime error handling. Existing shrink fault
and reclaim tests also pass. All five clean variants (normal, updater, RAM,
GPIO-SPI and GPIO-SPI updater) build without compiler warnings and pass image
layout checks. ELF sections/segments inspected: default IRAM end0x40374620,
extended end0x4038b9f0, runtime end0x3fce69f0 (5648-byte margin). Updater runtime
end0x3fce3ff0; RAM end0x3fce71f0. Heap/stack reservations remain unchanged.
Hardware validation is pending.

[x] Image153 resize hardware acceptance passed on the supplied updater boot:
hello --size returned Resize OK/exit0 twice, pwd stayed / and ls showed no ztest.
Capture: docs/hardware/app-resize-v153-updater.log. No clean boot was supplied.

## Image154: application dup2 (hardware pending)

ABI18 adds cp32_dup2(source, target) for application file slots3..6. Validate
both local descriptors before mutation, reuse the existing backend dup2 when
the target is occupied, or duplicate into a free backend slot otherwise. Source
and target share the open description, offset and status flags. Replacement
clears target CLOEXEC; dup2(fd,fd) preserves it. Invalid sources leave the target
untouched. An occupied target can be replaced with a full backend table; failure
to allocate for an empty target leaves the namespace unchanged. Replacing the
last open reference to an unlinked file invokes normal final-close reclamation.

MINIX reference: src/fs/misc.c do_dup validates source/target, treats equal fds
as a no-op and reuses the shared filp after closing an occupied target. CP32
retains its bounded process namespace and trusted call0 IPC. Standard streams
0..2 remain callback-backed and are not dup2 targets; full redirection is future
work. The single FS owner serializes replacement; no Xtensa register/context
changes are needed. Backend close errors follow existing dup2 semantics (not
reported), with uncertain reclamation allowed to leak instead of unsafe reuse.

FEATURE/TEST APP-DUP2154, SD/ROOT V154, optional UPDATER154 identify the image.
Hardware pending: install apps and run hello --dup twice. Expect Dup2 OK and
Hello exit=0, pwd / and no qtest/qold residue. The command checks full local
namespace replacement, shared offsets/status, CLOEXEC/no-op behavior, invalid
sources, empty targets and unlinked-target cleanup. Host integration also
fills all backend slots and verifies empty-target allocation failure. No
flashing or physical SD writes were performed by the agent.

Image154 validation: all 47 host test scripts pass, including production hello
with a saturated backend, process-table exhaustion rollback, CLOEXEC/exec
lifecycle, runtime version/range checks and existing backend descriptor tests.
All five clean builds (normal, updater, RAM, GPIO-SPI, GPIO-SPI updater) pass
without compiler warnings and pass image layout checks. ELF sections/segments
inspected: default IRAM end0x40374620, extended end0x4038ba90, runtime end
0x3fce6a90 (5488-byte margin). Updater runtime end0x3fce42f0; RAM end0x3fce72a0.
Heap and stack reservations remain unchanged. Hardware validation is pending.

[x] Image154 dup2 hardware acceptance passed on the supplied updater boot:
Dup2 OK/exit0 twice, pwd /, and no qtest/qold residue. Capture:
docs/hardware/app-dup2-v154-updater.log. No clean boot was supplied.

## Image155: application F_DUPFD (hardware pending)

ABI19 adds cp32_fcntl(fd, CP32_F_DUPFD, minimum). Search the application's own
namespace for the lowest free descriptor at/above minimum, skipping reserved
standard streams0..2. Unlike dup2, never replace an occupied slot. Source and
new descriptor share offsets/status flags; new CLOEXEC is clear. Invalid source
returns EBADF, out-of-range minimum EINVAL, and local/backend exhaustion EMFILE.
Backend failure leaves the local table unchanged. This also works with readable
RAM files; no disk mutation is intrinsic to duplication.

MINIX reference: src/fs/misc.c do_fcntl F_DUPFD uses get_fd(start) and increments
the shared filp reference. CP32 translates local descriptor numbers separately
from backend numbers and keeps its four-slot namespace. No Xtensa context or
register changes are needed. Trusted call0 IPC, single FS ownership, descriptor
reference lifetimes and validation-before-mutation are preserved. Standard
streams remain callback-backed, so this is not full shell redirection.

FEATURE/TEST APP-DUPFD155, SD/ROOT V155, optional UPDATER155 identify the image.
Hardware pending: install apps and run hello --fcntl twice. Expect Dupfd OK and
Hello exit=0, pwd / and no ftest. The command checks requested minimum, skipped
occupied slots, full-table errors, shared offsets/status, CLOEXEC and invalid
sources, then cleans up. No flashing or physical SD writes were performed.

Image155 validation: all 47 host scripts pass, including production hello,
backend exhaustion rollback, invalid source/minimum and runtime ABI handling.
All five clean builds (normal, updater, RAM, GPIO-SPI, GPIO-SPI updater) pass
without compiler warnings and pass image layout checks. ELF sections/segments
inspected: default IRAM end0x40374620, extended end0x4038bb20, runtime end
0x3fce6b20 (5344-byte margin). Updater runtime end0x3fce4570; RAM end0x3fce7330.
Heap and stack reservations are unchanged. Hardware validation remains pending.

[x] Image155 F_DUPFD hardware acceptance passed once on the supplied updater
boot: hello --fcntl returned Dupfd OK/exit0, pwd stayed / and ls had no ftest.
The earlier hello --fcnyl was a typo and ran the generic hello path; it is not a
second F_DUPFD test. Capture: docs/hardware/app-dupfd-v155-updater.log.
No clean-image boot was supplied.

## Image156: descriptor chmod (hardware pending)

ABI20 adds cp32_fchmod(fd, mode) for regular-file and directory descriptors.
Both path chmod and fchmod now use a common validated inode-mode writer. Mode
updates preserve type, identity, contents, offsets and all non-mode metadata.
Read-only descriptors are accepted because metadata permission is separate from
open data-access mode. The mounted FS writer is supplied by the trusted owner,
not by an application. Open zero-link inodes remain valid targets. Modes outside
0000..0777 return EINVAL; invalid fds EBADF; RAM recovery EROFS.

MINIX reference: src/fs/protect.c do_chmod updates inode mode and stadir.c
fstat resolves an open inode. CP32 adds the descriptor-facing combination using
its existing trusted permission model. Owner/group enforcement, special bits,
ctime and full directory-search permissions remain unimplemented. No Xtensa
context or hardware changes are needed. Bounded call0 IPC, single FS ownership,
validated inode lifetime and existing verified write ordering remain unchanged.

FEATURE/TEST APP-FCHMOD156, SD/ROOT V156, optional UPDATER156 identify the image.
Hardware pending: install apps then hello --fmode twice. Expect Fchmod OK and
Hello exit=0, pwd / and no htest. The command tests read-only handles, umask
independence, new-open rejection, metadata/offset preservation, updates after
unlink, invalid modes/closed handles and directory descriptors. Successful runs
clean up. No flashing or physical SD writes were performed by the agent.

Image156 validation: all 47 host test scripts pass, including production hello,
read-only/directory/unlinked descriptor coverage, runtime ABI/mode errors and
existing chmod byte-order/write-failure tests using the shared inode helper.
All five clean builds (normal, updater, RAM, GPIO-SPI, GPIO-SPI updater) pass
without compiler warnings and pass image layout checks. ELF sections/segments
inspected: default IRAM end0x40374620, extended end0x4038bbe0, runtime end
0x3fce6be0 (5152-byte margin). Updater runtime end0x3fce4880; RAM end0x3fce7350.
Heap and stack reservations remain unchanged. Hardware validation is pending.

[x] Image156 fchmod hardware acceptance passed on the supplied updater boot:
Fchmod OK/exit0 twice, pwd / and no htest residue. Capture:
docs/hardware/app-fchmod-v156-updater.log. No clean-image boot was supplied.

## Image157: positional file I/O (hardware pending)

ABI21 adds cp32_pread and cp32_pwrite. Both use explicit byte offsets without
changing shared descriptor positions. Reads refresh inode metadata and use a
local cursor. Writes use the existing inode writer directly with the requested
offset, ignoring APPEND for that call while preserving flags. Regular files
only; access modes remain enforced. Sparse and indirect mappings and open
zero-link files use existing read/write machinery. RAM permits pread and
rejects pwrite. Requests hold offset/count and at most64 bytes; the kernel
checks size, alignment, span, count and signed-range overflow before copying.

MINIX reference: read.c read_write copies filp_pos into a local position and
publishes it afterward. CP32's positional interface deliberately omits that
publication, building on the port's existing read/write machinery rather than
claiming an identical MINIX2 syscall. Trusted call0 IPC, bounded buffers and
single FS ownership are unchanged. No hardware register/context changes are
needed. pwrite may complete partially on an I/O error; no rollback is promised.
pread may return fewer bytes at block boundaries and returns at most64 bytes.
The runtime loops pwrite chunks and returns completed progress on later errors.

FEATURE/TEST APP-POSIO157, SD/ROOT V157, optional UPDATER157 identify the image.
Hardware pending: install apps, hello --at twice, pwd and ls. Expect PosIO OK,
Hello exit=0, cwd / and no ptest. Acceptance tests shared-offset preservation,
explicit writes under APPEND, zero-filled holes, direct/indirect crossing,
read-only/negative-offset errors and reads after unlink. No flashing performed.

Image157 validation: all 47 host scripts pass. New tests cover production hello,
malformed positional requests, short writes and partial progress, range errors,
EOF/zero counts, shared offsets on read/write failures before/after commit in
both disk byte orders, sparse and direct/indirect crossing. All five clean builds
(normal, updater, RAM, GPIO-SPI, GPIO-SPI updater) pass without compiler warnings
and pass image layout checks. ELF sections/segments inspected: default IRAM
end0x40374620, extended end0x4038bdc0, runtime end0x3fce6dc0 (4672-byte margin).
Updater runtime end0x3fce4e10; RAM end0x3fce7490. Heap and stack reservations
remain unchanged. Hardware validation is pending.

[x] Image157 positional I/O hardware acceptance passed on the supplied updater
boot: PosIO OK/exit0 twice, pwd / and no ptest residue. Capture:
docs/hardware/app-posio-v157-updater.log. No clean-image boot was supplied.

## Image158: filesystem space reporting (hardware pending)

ABI22 adds cp32_fsinfo and the shell adds df. The allocation-map scanner reports
zone size, allocatable data zones, free data zones, total/free inodes and maximum
name length for the sole mounted volume. Reserved bit0, metadata zones and bitmap
padding are excluded. Both disk byte orders and validated scaled zones work.
A failed read leaves the output unchanged; no descriptor slot is consumed.
The filesystem cache is invalidated before scanning so reports use current
allocation maps. The service's single-owner execution serializes the snapshot.

MINIX reference: commands/simple/df.c bit_count counts allocation-map bits and
excludes the reserved inode. CP32 exposes this via bounded trusted call0 IPC;
no Xtensa register or context changes are needed. df displays free/total KiB
of the allocatable data area and free/total inodes, not SD-card capacity or RAM.
Allocated indirect tables count as used zones. Unlinked open files remain used
until final close. Reports are also available for the RAM recovery volume.
Existing crash-recovery/bitmap corruption limitations remain unchanged: the
report counts recorded allocations, it does not repair or independently audit
inode references.

FEATURE/TEST FS-SPACE158, SD/ROOT V158, optional UPDATER158 identify the image.
Hardware pending: install apps, df, hello --space twice, df, ls. Expect Space OK
and Hello exit=0, equal free counts before/after and no stest residue. The test
checks inode-only empty-file allocation, first data allocation, retained space
while unlinked/open, and restoration on final close. No flashing was performed.

Image158 validation: all 48 host scripts pass. Coverage includes production
application allocation/reclamation, shell df success/error formatting, both byte
orders, scaled zones, reserved/padding bits, full/free maps, every scan-read
failure and output preservation, runtime errors and IPC bounds. The standalone
superblock unit test now links the cache implementation required by the scanner.
All five clean firmware builds (normal, updater, RAM, GPIO-SPI, GPIO-SPI updater)
pass without compiler warnings and pass image layout checks. ELF sections and
segments inspected: default IRAM end0x40374620, extended end0x4038bf7c, runtime
end0x3fce6fc0 (4160-byte margin). Updater runtime end0x3fce51a0; RAM end0x3fce75f0.
Heap and stack reservations are unchanged. Hardware validation remains pending.


[x] Image158 FS-SPACE: hardware allocation/reclamation validation accepted.
Capture: docs/hardware/fs-space-v158-updater.log. The updater reports Apps update
OK. Two correctly entered hello --space commands report Space OK and Hello
exit=0. Before/after df reports match: 5/57 KiB free data space and 20/32 free
inodes. Final ls contains only dot entries, boot and readme, with no stest
residue. Mistyped options ran generic hello and are not counted as test passes.
This supersedes the pending space-test status above for the updater image;
a separate clean-image boot is not demonstrated by this capture.

README reorganized around current features, boundaries, command/API references,
build/SD-update instructions and debugging/hardware checks. Historical version
notes remain in the development logs. Documentation links and whitespace checked;
no firmware source changes were made for this documentation update.


## Image159: growing directories (hardware pending)

MINIX reference: fs/path.c search_dir scans mapped blocks, reuses empty slots,
and calls write.c new_block when full. CP32 now supports directory mutation
through seven direct and 256 single-indirect data blocks with 1 KiB zones.
Creation, mkdir, hard links, regular-file rename, unlink and rmdir use mapped
entries; removal of an empty grown directory reclaims all its data/table zones.
Open directory descriptors refresh mappings/size while preserving shared offsets.
The existing ABI22 suffices; directory writes are private namespace operations,
not arbitrary writes through application directory descriptors.

No hardware-register changes are needed. Bounded buffers, serialized FS ownership,
initialized-data-before-publication, and no freeing after uncertain writes remain
invariants. Expansion reserves a zero entry before publishing a new child/link;
a later failure can leave reusable empty capacity or leaked allocations, as with
other existing mutations. There is no rollback or power-loss atomicity. Ordinary
unlink reuses slots rather than shrinking parent directories. Scaled-zone and
double-indirect mutation, replacement/directory rename remain out of scope.

FEATURE/TEST FS-DIRGROW159, SD/ROOT V159 and optional UPDATER159 identify this
image. Install applications with updater/apps, then test hello --grow twice,
df and ls on normal firmware. Expect Growth OK/exit0, unchanged free counts
and no gtest. The command uses 70 hard links to an empty file to exceed 64 slots
without needing 70 inodes; it needs 2 free KiB and 3 free inodes. Retain the log
on failure. No physical flashing or SD writes were performed by the agent.

[x] Image159 host and build validation complete; hardware acceptance pending.
All 48 host scripts pass. Directory coverage includes both disk byte orders,
457-entry direct-to-indirect growth, already-open directory refresh/seek,
tombstone reuse, create/link/mkdir/rename/unlink/rmdir, free-count restoration,
full media, and every write fault before/after commit at first-block and
first-indirect expansion. The real hello --grow application passes through
production runtime/FS dispatch. Existing file/descriptor regressions pass.

All five clean builds pass without compiler warnings and pass image-layout checks.
Normal _iram_end=0x40374620, _iram_ext_end=0x4038c198, runtime end=0x3fce71e0
(3616-byte placement margin). Updater runtime end=0x3fce56a0; RAM=0x3fce7630.
ELF sections/segments inspected; heap/stack reservations unchanged. The updater's
ELF-container cap is now 32 KiB because hello exceeds the old 16 KiB file cap;
its actual text segment remains below the unchanged 16 KiB loader limit and
its data remains below 12 KiB. Actual application installation is host-tested.


[x] Image159 directory-growth hardware acceptance passed on the supplied
updater boot: Growth OK/exit0 twice, df unchanged at 4/57 KiB and 20/32 free
inodes, and no gtest after cleanup. Capture:
docs/hardware/fs-dirgrow-v159-updater.log. No separate clean boot was supplied.

## Image160: replacement rename and directory moves (hardware pending)

MINIX reference: fs/link.c do_rename handles replacement, matching types,
empty destination directories, ancestry and dot-dot/parent counts. CP32 adds
cp32_rename through ABI23, with shell mv/rename using the same implementation.
The older cp32_rename_noreplace API retains its regular-file/no-replace contract.
File replacement preserves existing open destination descriptors until final
close. Directory moves preserve source inode/open handles and rebase shell,
application and previous-shell cwd paths after successful commit. All prospective
cwd lengths are checked first. Cycles, type mismatches and nonempty directory
replacement are rejected. Existing protection against replacing open/current
working directories remains; this is not unrestricted POSIX directory lifetime.

No ESP32 register or context changes. Trusted single-owner IPC, bounded buffers,
no recycling after uncertain writes and existing loader limits are preserved.
Like the existing FS, rename is not power-loss atomic. On an I/O error stop and
inspect both names after reboot: replacement removal or publication may already
have happened, and runtime cwd rebasing is performed only on complete success.
UID-based permission checks and multiple mounts remain unimplemented.

FEATURE/TEST FS-RENAME160, SD/ROOT V160 and optional UPDATER160 identify this
image. Install apps with updater/apps then restore normal firmware. Run df,
hello --rename twice, pwd, df, ls. Expect Rename OK/exit0, pwd /, no ra/rb/rt/ru/rv,
and unchanged free counts. The test needs three free data zones and three inodes
at peak. Hardware validation remains pending; no flashing was performed.

[x] Image160 build/host validation complete; hardware acceptance remains pending.
All 48 host scripts pass. Tests cover both byte orders, open-destination lifetime,
source directory identity, cross-parent dot-dot/link counts, both clients' cwd
and previous-cwd rebasing, cycle/type/nonempty rejection, interrupted move writes,
production hello/runtime/IPC, malformed request spans and old ABI rejection.

All five clean builds pass without warnings and pass layout checks. MM service C
now uses -Os, like FS/shell services; the original 2 KiB placement-margin check,
192/160/128 KiB heap reservations and all stacks remain unchanged. Context/IRQ
code retains its existing flags. ELF sections/segments and optimized MM call0
prologues were inspected. Normal _iram_end=0x40374620, _iram_ext_end=0x4038c6cc,
runtime end=0x3fce7700 (2304-byte margin). Updater runtime=0x3fce5e90;
RAM=0x3fce7190. New FS and MM helper symbols remain in internal extended IRAM.
hello text PT_LOAD is 0x3d5a bytes, within its unchanged 16 KiB limit.
Include hello --exec and mm with the rename hardware acceptance commands because
MM compilation changed. No hardware success is inferred from the host tests.


## Image161: restore MM task compilation after image160 exec crash

Capture: docs/hardware/fs-rename-v160-exec-crash.log. Image160 updater installed
applications and completed hello --rename twice (Rename OK/exit0). The subsequent
hello --exec halted with EXCCAUSE0x14, EPC1=0 and EXCVADDR=0. No MM receive trace
appears before the halt. This establishes an exec-path regression, not the exact
instruction that produced the zero PC; full image160 acceptance is withdrawn.

Image160 introduced -Os for all MM C to recover SRAM. Image161 restores only
mm/main.c (blocking receive/dispatch/reply task) to the previously hardware-tested
-O0. Allocation, image and argument-stack helpers remain -Os. This is a targeted
regression rollback, not a proven diagnosis of a compiler or context-switch bug.
The MINIX mm/main.c receive/dispatch/reply invariant and CP32 task-owned blocked
return contract remain unchanged; no x86 behavior or Xtensa assembly is changed.
Further optimized MM task resumption requires independent hardware validation.

FEATURE/TEST MM-RESUME161, SD/ROOT V161 and optional UPDATER161 identify the
candidate fix. The new test_mm_build.sh inspects all generated MM task objects
for the retained a15 frame and separate receive trace. Existing exec/MM tests
exercise rollback, ownership and descriptor preservation. This build guard is
not a hardware reproduction of the null-PC failure.

Hardware pending: make && make flash from src (applications already installed
by image160 need no update). Run mm, hello --exec-fail, hello --exec twice,
then hello --rename. Retain the complete serial log. Expected MM alloc/release
result0, exec failure recovery, Exec PID and file OK/exit0 twice and Rename OK.
No physical flashing or SD writes were performed by the agent.

Image161 validation: all 49 host test scripts passed. Clean normal SD, updater,
RAM recovery, software-SPI, and software-SPI updater builds passed. ELF section
and MM task disassembly inspections passed. Normal _iram_end=0x40374620,
_iram_ext_end=0x4038c760, _runtime_stack_end=0x3fce77a0; the remaining SRAM
margin is 2144 bytes, above the existing 2048-byte requirement. Heap and stack
reservations are unchanged. Hardware confirmation remains pending.

## Image162: bound the shell/exec stack after repeated null-PC crash

Hardware capture: docs/hardware/mm-resume-v161-exec-crash.log. Image161 updater
reports applications unchanged, passes hello --exec-fail, then hello --exec
halts at EPC1=0 / EXCCAUSE=0x14 before an MM receive trace. The image161 MM
compilation rollback did not resolve the failure; hardware acceptance remains
withdrawn. Do not interpret this as evidence of an MM optimizer defect.

MINIX fs/main.c and mm/main.c retain separate server stacks while servicing
messages. CP32 combines the shell and foreground application service on FS's
4 KiB downward-growing call0 stack, immediately above MM's suspended stack,
without memory protection. Its syscall exception frame and C dispatch also
consume the caller's stack. Those stacks must not overlap.

Compiled evidence: image161's shell frame is 1056 bytes because GCC inlines
large command-local buffers into cp32_tty_read_client. The exec-open path through
pathname traversal, a cache miss and IPC message copying/address translation
has a 4400-byte aggregate frame budget including the 128-byte trap frame.
This exceeds 4096 before considering other interrupt branches and can destroy
MM's saved return state before its next request. The zero-PC log alone cannot
identify the overwritten word, but this is a concrete stack-budget defect.

Image162 prevents large shell command handlers from being inlined into the
persistent command loop. Its frame is now 192 bytes. Size optimization of the
two ordinary C application service routines preserves code/SRAM space; task
startup and interrupt assembly are unchanged. MM task compilation remains O0.
No heap/stack reservations or application ABI/on-disk formats change.

-fstack-usage produces compiler reports. test_fs_stack.sh checks the actual
compiled exec-open/IPC path, with explicit disk callback edges, against 3584
bytes (512 bytes reserved beyond that path). This is a focused regression
budget, not a complete static stack proof for every kernel operation. A separate
compile without the noinline boundaries reproduces the old 1056-byte shell
frame. FEATURE/TEST FS-STACK162 and SD/ROOT/UPDATER162 identify this image.

Hardware pending: from src run make && make flash, then mm, hello --exec-fail,
hello --exec twice, hello --rename twice, and hello --exec again. Expect memory
allocation/release success, failure recovery, Exec PID and file OK, Rename OK,
and exit0 without a halt. Applications already on SD do not need updating.
No physical flashing or SD writes were performed by the agent.

Image162 validation: all 50 host test scripts passed, including the compiled
stack-budget regression. All five clean builds passed (normal SD, updater,
RAM recovery, software-SPI and software-SPI updater). ELF sections/load segments
were inspected. Normal _iram_end=0x40374620, _iram_ext_end=0x4038c710 and
_runtime_stack_end=0x3fce7730 leave 2256 bytes before application memory.
Exec-open/IPC budgets are 3488 bytes for SD variants and 3376 for RAM, under
the 3584-byte test ceiling. Hardware acceptance of image162 remains pending.

## Image163: give the combined FS/application server its own 8 KiB stack

Hardware: docs/hardware/fs-stack-v162-rename-exec-crash.log confirms mm,
exec-fail, exec twice and rename twice succeed. The final exec halts with
EXCCAUSE=0x1d, EXCVADDR=0x28, EPC1=0x40382421 in the image162 updater ELF.
This maps to copy_message's store of mem_copy's return value through a15+4;
the effective address implies a15=0x24 instead of a valid stack address.
Image162 therefore improved exec but did not resolve the full sequence.

The image162 check missed deeper rename paths: compiled app rename replacement
requires 4432 bytes and shell rename 4544 including nested FS and IPC frames,
exceeding the original 4096-byte stack. This can corrupt MM's neighboring saved
state and fail later. The captured fault does not itself identify the original
overwriting instruction; the excess stack requirement is independently measured.

MINIX fs/main.c and mm/main.c use independent server state/stacks. CP32 adds
shell launch and application servicing to FS, and Xtensa syscall entry consumes
the same downward-growing stack. Image163 allocates a dedicated 8192-byte,
FS-owned block through the existing MM allocator before tasks are runnable;
initial SP and S map use that block. Allocation failure is fatal before scheduling.
The block lives for the boot and cannot be reused for exec staging. The old
static stack reservations stay intact. This explicitly consumes 8 KiB of the
existing heap (normal 192 KiB reservation leaves 184 KiB before other allocations;
updater 160 KiB leaves 152 KiB, RAM 128 KiB leaves 120 KiB). No heap reservation,
application area or another task's stack is reduced. No hardware/assembly ABI
change, SD update or application rebuild is required for this kernel correction.

Tests now exercise allocation size/owner/top and exhausted-heap failure, and
check compiled exec, application rename, shell rename and cwd canonicalization
call paths against the new stack with 1024 bytes of extra headroom. These checks
are focused budgets, not a whole-program maximum-stack proof. Image markers:
FEATURE/TEST FS-STACK163 and SD/ROOT/UPDATER163.

Hardware pending: flash normal image from src with make && make flash. Run mm,
hello --exec-fail, then alternate hello --rename and hello --exec at least three
times. Expect Rename OK / Exec PID and file OK with exit0 and no exception.
Keep the complete log. No flashing or SD writes performed by the agent.

Image163 validation: all 50 test scripts and all five clean firmware builds
passed. ELF section/load-segment inspection confirms internal placement and
unchanged heap reservations. Normal _iram_end=0x40374654,
_iram_ext_end=0x4038c75c, _runtime_stack_end=0x3fce7790 (2160-byte static margin).
The new FS allocation helper is in extended internal IRAM. Hardware confirmation
is pending; host tests do not reproduce or certify the physical crash sequence.

## Image164: explicit filesystem/device synchronization

[x] Image163 hardware sequence accepted for the supplied updater image:
repeated rename/exec runs, MM allocation/release and exec failure recovery pass
without an exception. Capture: docs/hardware/fs-stack-v163-pass.log.
A separate normal-image capture was not supplied.

MINIX fs/misc.c:do_sync flushes dirty inodes and blocks in order. CP32 has no
dirty writeback cache: writes already wait for SD busy completion, CMD13 status
and readback verification. Image164 adds shell sync plus ABI24 cp32_sync/fsync,
through FS-owned descriptor validation and a serialized CP32_DEV_SYNC request.
The SD boundary uses bounded readiness and CMD13 R2 status, sharing the existing
write completion contract. The root's uncertain-write latch remains sticky;
sync does not repair failures. RAM reports in-memory completion only.
fsync accepts owned file/directory handles, readonly and duplicated handles and
unlinked-open files; it does not move offsets, close handles or change flags.
Invalid/closed descriptors and malformed payloads fail before touching the device.
There are no new hardware registers or interrupt changes. Root-volume C uses
-Os to preserve the existing static SRAM margin. Heap/stack reservations and
on-disk format remain unchanged. Echo's obsolete ABI upper bound was removed
because its service-table prefix is unchanged; its test now uses ABI24.

Tests cover SD status errors, transport faults, busy timeout, root sticky errors,
no-media/unauthorized storage requests, malformed sync payloads, fd lifecycle,
readonly/duplicate/unlinked/directory handles, unchanged offsets, propagation
of device errors and old-ABI ENOSYS. The rootdisk integration test now releases
its completed hard-link scenario before later tests so growing executables do
not consume unrelated test scratch capacity. Marker FEATURE/TEST FS-SYNC164.

Hardware pending: updater/apps then normal firmware; sync and hello --sync.
Persistence: create s hi; sync; full reset; cat s; rm s; sync. Use a fresh name.
Expect Sync OK, application exit0 and hi after reset. No physical flashing or SD
writes performed by the agent. Sync is not a power-loss atomicity guarantee.

Image164 validation: all 50 host scripts passed, plus the expanded application
sync descriptor-lifecycle test rerun. Five clean builds passed: SD, updater,
RAM recovery, software-SPI and software-SPI updater. ELF sections/load segments
were inspected. Normal _iram_end=0x40374654, _iram_ext_end=0x4038c794,
_runtime_stack_end=0x3fce77f0 (2064-byte static margin). hello text is 0x3e6a
bytes, below its unchanged 16 KiB limit. No hardware success is inferred.

## Offline filesystem checker after image164

[x] Supplied image164 updater log confirms shell sync, hello --sync (exit0),
create/readback/remove and further sync calls. Capture:
docs/hardware/fs-sync-v164-pass.log. There is only one boot in the capture;
power-cycle persistence and a separate clean-image boot remain unverified.

[x] Read-only host checker implemented in tools/fsck_minix.py, corresponding to
MINIX2 commands/simple/fsck.c ownership/map/link reconciliation responsibilities.
It validates raw and primary-MBR V2 volumes, both byte orders, scaled zones,
sparse regular files, direct/single/double mappings, directory topology,
reachability, duplicate ownership and map/link consistency. It accepts offline
regular-file images only, never repairs/writes and provides text/JSON and exit
statuses. Unsupported formats/inode kinds are reported, never called clean.
Automatic repair, V1, 30-byte names, special inodes and mounted-device checking
remain outside this feature. See docs/fsck.md for the precise boundary.

This architecture-independent work runs on the host, avoiding additional ESP32
SRAM/stack usage. No kernel/application or hardware-visible behavior is changed;
image164 markers remain appropriate. make fsck defaults to the generated SD
image and accepts FSCK_IMAGE for existing offline media copies. No new hardware
command or firmware flash is required. No physical media were read or written.

Validation: make clean && make in src passed; make fsck reports the generated
SD image clean. All 51 test scripts passed, including eight checker test groups
with both-byte-order and corruption fixtures; generated raw/MBR images both
pass. CLI tests verify exit statuses and identical input bytes after checking.
No real-card consistency result is claimed from checking generated images.

## Image165 — explicit filesystem time APIs

Implemented MINIX2 fs/time.c TIME, STIME and UTIME behavior through application
ABI25 and the existing CLOCK task. Shell date [seconds] reads/sets the clock;
touch creates an empty file or updates existing timestamps without truncating.
stat now displays access, modification and change times. Owner/root checks and
current-time write permission mirror MINIX2; synchronous inode writes preserve
size, mode, links, ownership and file contents, including hardlink identity.

ESP32-S3 adaptation: use SYSTIMER-backed CLOCK seconds, with no RTC assumption.
Clock starts at epoch on each reboot; SD inode times persist. Automatic timestamps
for other file operations and complete ancestor-directory authorization remain
separate work. RAM recovery rejects inode updates as read-only. Seconds are
limited to signed 32-bit nonnegative range. No journal or power-loss atomicity
is implied by this 12-byte metadata write.

Markers: [FEATURE FS-TIME 165], [TEST FS-TIME 165], SD/ROOT V165.
Ordinary storage/CLOCK C uses -Os to preserve the existing heap/stack reservations.
Normal ELF: _iram_end=0x4037439c, _iram_ext_end=0x4038c730,
_runtime_stack_end=0x3fce7770 (2192 bytes static margin). Normal heap remains
192 KiB; the existing 8 KiB FS runtime stack remains allocated from it.

Clean builds passed for normal SD, updater, RAM, GPIO-SPI and GPIO-SPI updater.
Host integration covers both disk byte orders, app wrappers and production FS
broker, CLOCK dispatch and error replies, permissions, hardlinks, directories,
readonly media, short writes, request bounds, touch preserving contents and
clock overflow. Compiled stack checks include application UTIME and shell touch
across writable variants. Generated SD image passes make fsck.
Hardware validation pending: follow README's short create/date/touch/stat/cat/sync
sequence, reset, verify persisted contents/times, and clean up. No hardware flash,
SD reformat or physical-card writes were performed in this change.

Final regression: all 51 make tests scripts passed, including updated stat output
and compiled stack budgets. git diff --check passed. Hardware remains pending.

## Image166 — automatic file-data timestamps

[x] Image165 updater hardware acceptance: the user's two-boot transcript shows
inode15 /t, size2, all times1013 and contents hi surviving restart after sync.
Evidence excerpts: docs/hardware/fs-time-v165-pass.log. This confirms explicit
shell timestamps and persistence only; clean-image and application time-API
hardware results were not supplied.

Image166 implements automatic data timestamps, following MINIX2 inode.c
update_times (ATIME/MTIME/CTIME) and read.c read_write. Unlike MINIX's dirty
inodes, CP32 updates synchronous V2 records and uses the existing CLOCK service
through a serialized mounted-reader/writer binding. No IRQ or peripheral clock
access is introduced in FS. Creation initializes all times; reads including
nonzero EOF requests update atime; append/patch/write/resize update mtime/ctime.
Zero-byte reads/writes leave times unchanged. Shell, application and positional
I/O share the code; inode identity preserves hardlink/open-unlinked behavior.
Repeated reads in the same second avoid redundant writes. Read-only roots opt
out. Read timestamp failure preserves staged output and offset. Mutation errors
can follow partial disk changes; no rollback/journaling guarantee is added.

Directory enumeration and link/rename/unlink/chmod timestamp updates remain
separate work. Clock remains volatile at reboot; a read may move atime backwards
until date sets the clock. The ABI remains25 and image165 application payloads
remain compatible. [FEATURE FS-DATA-TIME 166], [TEST FS-DATA-TIME 166], SD/ROOT
V166 identify this image. The system-task C service now uses -Os to retain the
heap/stack reservations. Normal ELF boundaries: _iram_end=0x4037439c,
_iram_ext_end=0x4038c08c, _runtime_stack_end=0x3fce7090 (3952-byte margin).

Clean builds passed: normal SD, updater, RAM recovery, GPIO-SPI and its updater.
Host integration covers data/EOF/zero-count behavior, create/append/patch/resize,
hardlinks, positional I/O, sparse extension, open-unlinked files, clock/write
errors, disabled/read-only bindings and both byte orders. Compiled stack checks
include the nested read-to-CLOCK IPC path.
Hardware acceptance remains pending: README provides short date/create/stat/cat/
append/sync commands and a reboot check, with stat before cat to avoid changing
atime before inspecting persistence. No flash or physical SD writes were made.

Final validation: all 51 make tests scripts passed; make fsck reports the
generated SD image clean. ELF/segment and compiled stack checks passed.
Hardware remains pending for image166.

## 100 MiB development SD image (host tooling; firmware remains166)

The user's image166 df log reports Free KiB 0 / 57 and Free inodes 17 / 32:
data zones are exhausted on the 64KiB volume, not kernel RAM or inode slots.
The generated SD image now defaults to a 100MiB V2 partition and 4096 inodes,
with a 1MiB MBR prefix (101MiB total). SD_SIZE_MIB/SD_INODES configure builds.
The compact 64KiB recovery/parser fixture remains unchanged. No firmware code,
ABI, marker, heap or stack change is needed: the root driver already validates
MBR length and V2 32-bit zone addresses against the signed byte-offset limit.

The host builder validates the source, relocates direct/single/double-indirect
pointers and data, expands inode/zone maps, preserves inode numbers and all
file bytes, reserves padding/map bit0 and the diagnostic final block, and checks
the output before writing. A generated fresh image does not migrate files from
the physical card. No device was written. Installing it replaces partitions
and files; README and docs/sd-root.md describe backup and preparation.

Host tests cover both byte orders, directory and sparse/indirect relocation,
invalid geometries/corrupt input, a 100MiB MBR image through the production root
and FS code, allocation above inode32 and zone65535, read/patch/unlink. Compact
root-device fault tests retain their explicit64KiB fixture offsets.
Hardware acceptance of the larger volume remains pending: boot capacity must
be104857600; df should initially show102073/102127 freeKiB and4084/4096 inodes.
Then repeat create/read/append/sync/restart checks. Per-file write limit remains
263KiB; the larger volume provides capacity for many more files, not bigger
executable SRAM or expanded per-file mapping support.

Validation complete: make clean && make passed; all52 make tests scripts
passed; generated100MiB volume passes make fsck. Verified102073 freeKiB and
4084 free inodes. Hardware installation/acceptance remains pending.

[x] Image166 and 100MiB SD volume hardware acceptance for shell data timestamps
and restart persistence: docs/hardware/fs-data-time-v166-pass.log. Fresh df
reports102073/102127 KiB and4084/4096 inodes; create sets all times1016, read
changes atime to2009, append changes mtime/ctime to3017 and size to3. Second
boot preserves inode13, those times and contents hix. Both boots are updater
firmware; separate normal-image/application-path coverage remains unverified.
README consolidated into current feature/build/command/API/validation sections
for upstream publication; obsolete milestone-specific instructions removed.

## Image167 — directory and metadata timestamps

Implemented the remaining timestamp paths for supported namespace/permission
operations. Reference: MINIX2 path.c search_dir marks parent CTIME|MTIME;
link.c marks the linked/unlinked inode CTIME; protect.c chmod marks CTIME;
read.c marks ATIME for directory reads. CP32 retains synchronous V2 writes,
using the existing CLOCK callback from the serialized FS service, no hardware
register or ABI change. Same-inode rename remains a no-op. Cross-parent directory
moves mark child MTIME|CTIME because dot-dot changes. Parent raw inode updates
preserve newly stamped times when publishing an increased directory size.

Link/unlink/rename and chmod/fchmod update inode ctime while preserving atime
and regular-file mtime. Parent directory changes update mtime/ctime, including
reused slots and empty-directory removal. Directory enumeration updates atime;
lookup/stat remain observational. The iterator stages its entry and offset so
CLOCK/write errors cannot publish partial output or consume an entry. Repeated
times within one second do not add writes. Open-unlinked files remain supported;
RAM recovery opts out. Mutation failure can follow partial changes as before;
this does not introduce transactions or a full credential/search-access model.

Markers: [FEATURE FS-META-TIME 167], [TEST FS-META-TIME 167], ROOT/SD V167.
ABI remains25. No application update, filesystem reformat, heap/stack shrink or
new global buffer is required. Normal ELF boundaries: _iram_end=0x4037439c,
_iram_ext_end=0x4038c1f0, _runtime_stack_end=0x3fce71f0 (3600 bytes margin).

Clean builds passed for normal SD, updater, RAM recovery, GPIO-SPI and its
updater. Host tests cover parent versus inode masks, create/link/remove, rename
same/cross-directory and same-inode no-op, replacement of open files, directory
moves and rmdir, chmod/fchmod after unlink, readonly binding and directory-read
CLOCK/write failures with retry preserving entry/offset, in both byte orders.
Compiled stack checks include rename-to-CLOCK and readdir-to-CLOCK call chains.
Hardware acceptance remains pending; README provides short date/mkdir/create/
link/chmod/ls/stat/sync commands and a restart check. No board or card was flashed.

Final validation: all52 make tests scripts pass; make fsck reports the
generated100MiB image clean. ELF/segment/stack checks and git diff --check pass.
Hardware validation of image167 remains pending.


## Image168 — process slot lifecycle (priority 1 of revised plan)

MINIX kernel system.c do_fork uses NO_MAP until construction is complete;
do_xit retires the process after removing scheduling/IPC ownership. CP32 now
uses reserve/publish/release helpers for its foreground application. Xtensa
call0 register validation and flat D/S maps replace x86 segment assumptions.
No hardware registers, ABI25 applications, heap size or stacks were changed.
Reservations cannot run; failure releases the slot; queued/current processes
cannot be reset. The launcher and its service callbacks use the chosen endpoint.
This is lifecycle infrastructure, not completion of fork/wait or simultaneous
applications: CP32 still has one image region and one foreground FS broker.

The user’s image167 logs confirm shell metadata timestamps and reboot
persistence (docs/hardware/fs-meta-time-v167-pass.log). Broader hardware API
coverage remains unverified. Image168 hardware acceptance is pending.

Validation: all 52 host test scripts pass, including production launch and
slot lifecycle tests for alternate slots, exhaustion, duplicate PIDs, rejected
contexts/maps, queue/current-owner rejection, alias cleanup and failed FS setup.
Clean builds passed for normal SD, updater, RAM, GPIO-SPI and GPIO-SPI updater.
Normal ELF: _iram_end=0x4037439c, _iram_ext_end=0x4038c51c,
_runtime_stack_end=0x3fce7560 (2720 bytes static SRAM margin). Every variant
retains at least 2048 bytes margin; helpers use at most 32-byte stack frames.
ELF section/segment checks, make fsck (clean) and git diff --check pass.
Markers: [FEATURE PROC-SLOTS 168], [TEST PROC-SLOTS 168], ROOT/SD V168.
No board/card was flashed. ABI25 and on-card applications remain compatible.


## Image169 — process inspection for priority 1

Image168 normal-SD hardware log confirms PID100/101, exec preserving PID/files,
failed-exec recovery and PID104; no crash reported. Stored in
docs/hardware/proc-slots-v168-pass.log.

MINIX kernel/proc.h defines endpoint/PID, blocked flags, name and user/system
CPU ticks; zero flags means runnable. CP32 exposes these through a bounded
kernel-only row-copy API and `ps`, rather than copying architecture-dependent
registers or process pointers. Local interrupt masking provides row consistency
on the active core; no SMP guarantee is claimed. Name copying is bounded and
control characters sanitized. Printing/TTY IPC takes place outside the lock.
No scheduling policy, process layout, hardware register, application ABI,
heap or stack reservation changed. PID0/reserved boot roles remain explicit;
general fork/wait and concurrent application images remain pending.

Markers: [FEATURE PROC-INFO 169], [TEST PROC-INFO 169], ROOT/SD V169.
Hardware acceptance is pending; short ps/hello/ps sequence is in README.

Validation complete: all 53 host scripts pass, including snapshot bounds,
free-slot omission, copied-row stability, lock restoration, name sanitization
and ps state formatting. Clean builds pass for normal SD, updater, RAM, GPIO
SPI and GPIO SPI updater. Normal ELF: _iram_end=0x4037439c,
_iram_ext_end=0x4038c708, _runtime_stack_end=0x3fce77d0; static margin2096 bytes.
All variants retain >=2048 bytes static margin without shrinking heap/stacks.
Snapshot and ps stack frames are32 and64 bytes. ELF sections/segments and
compiled stack checks pass; make fsck reports clean. No hardware was flashed.


## Image170 — interrupted-process CPU accounting

Image169 hardware validates ps output and launch/exec/reap, but shows nearly
all ticks in HARDWARE. MINIX2 kernel/clock.c tests k_reenter!=0 because its
outer entry is zero. CP32 irq.S saves proc_ptr then increments k_reenter from
zero to one before dispatch; reusing the MINIX threshold misclassifies every
outer tick. Fixed by selecting the saved IRQ owner at depth1, HARDWARE above1,
and proc_ptr for a direct depth0 call. Accounting now precedes TTY wakeup.
The existing user/system billing semantics and lost-tick batching are retained.
No timer register, IRQ assembly, process layout or application ABI change.

Markers: [FEATURE PROC-TIME 170], [TEST PROC-TIME 170], ROOT/SD V170.
Hardware validation pending. Image169 capture is stored as
docs/hardware/proc-info-v169-pass.log; counter correctness is explicitly excluded
from its acceptance. This is a priority1 correctness fix, not fork/wait support.

Validation: all54 host test scripts pass. New production accounting tests
cover saved-owner selection despite a different scheduler pointer, outer versus
nested IRQ depth, idle exclusion, separate task/user billing, null fallback,
and batched ticks; integration checks enforce accounting before TTY wakeup.
Clean normal SD, updater, RAM, GPIO-SPI and GPIO-SPI updater builds pass.
Normal ELF boundaries: _iram_end=0x4037439c, _iram_ext_end=0x4038c71c,
_runtime_stack_end=0x3fce77f0 (2064 bytes static margin). All variants retain
at least2048 bytes margin. ELF section/segment and compiled stack checks pass;
make fsck reports clean. No hardware was flashed; image170 hardware validation
remains pending.


[x] Image170 hardware accounting check passed: sampled idle, TTY, disk and
clock time advances while HARDWARE remains zero. Foreground PID100 exits
normally. Capture: docs/hardware/proc-time-v170-pass.log.

### Priority 1: child usage on reap — image171 PROC-REAP

MINIX2 kernel/system.c do_xit adds a child's user/system and descendant totals
to its parent before releasing the descriptor. CP32 now does this for the
existing foreground shell broker. NO_MAP cancellation contributes nothing;
rejected/double releases cannot charge again. Billing returns to FS/shell
rather than the stopped LOW_USER boot placeholder. ps snapshots include the
existing child counters and print a children U/S line when either is nonzero.
No parent-tree, general fork/wait, background execution or new syscall is
claimed. These remain outstanding under priority1, before priorities2–4.

Application callbacks and the small C context initializer now use -Os to
retain internal SRAM headroom without reducing heap or stacks. Assembly and
process layout are unchanged. ABI25 and the SD applications remain compatible.
Hardware acceptance pending: ps, hello --pid, ps, hello --exec, ps. Child totals
should persist and be nondecreasing; short programs can finish between 60Hz
samples and contribute zero. No application row should remain after exit.

Image171 build validation: clean builds pass for normal SD, updater, RAM,
GPIO-SPI and GPIO-SPI updater. Explicit noinline boundaries retain measurable
exec-replacement and application-file dispatch stack frames with -Os. Compiled
stack checks pass for all five variants. Normal ELF: _iram_end=0x4037439c,
_iram_ext_end=0x4038c758, _runtime_stack_end=0x3fce7800 (2048 bytes margin).
All variants retain >=2048 bytes static margin without shrinking heap/stacks.
ELF section/segment inspection passes and make fsck reports clean. Markers:
[FEATURE PROC-REAP 171], [TEST PROC-REAP 171], ROOT/SD V171. No hardware flashed.

Final image171 host validation: all54 scripts pass. Lifecycle tests cover
repeated reaping with child/descendant totals, NO_MAP cancellation without
charging, rejected/double release without additional charging, and billing
transfer to the shell. Snapshot/ps tests verify child-total copying and display.
Hardware acceptance remains pending.


### Priority 1: kernel fork preparation — image172 PROC-FORK

SYS_FORK now accepts only MM and calls a locked kernel clone helper. Both
endpoints must be application slots; the parent must be receiving from MM with
a message buffer and saved context, the child must be free and detached, and
the new PID must be positive and unused. All rejection checks precede writes.
The child inherits the context, maps and virtual receive-buffer address, but
gets a zero call0 return value and fresh accounting, alarm, signal, IRQ and
queue-link state. The parent remains unchanged. NO_MAP|RECEIVING keeps the
child blocked for MM map installation and completion of its receive.

Reference: MINIX2 kernel/system.c do_fork. Xtensa differs in return register
a2 and the lack of virtual-address relocation/MMU isolation. This is the kernel
preparation boundary, not working application fork(): independent image storage,
MM fork/wait policy and per-child FS state remain necessary. Existing fixed
application images cannot simply execute this cloned map concurrently.

No process layout or application ABI change. Ordinary memory/environment
helpers in misc.c now use -Os; hardware timing loops and IRQ assembly are
unchanged. Shared PID validation and shorter panic labels retain SRAM space.
Images171 and172 remain hardware-unverified at the user's request to continue
without hardware. Later regression: ps, hello --pid, hello --exec, ps.
The new SYS_FORK branch is host-tested only; those commands do not exercise it.

Image172 validation: all54 host scripts pass; strengthened clone-state tests
also pass independently. Tests cover MM authorization/lock restoration, invalid
parent/endpoint/PID, duplicate PID, occupied/queued destinations, unchanged
parent and rejected target, child call0 return, blocked publication state and
clearing inherited alarm/signal/IRQ/queue/accounting ownership. Five clean build
variants pass, as do compiled stack budgets, ELF sections/segments, fsck and
git diff --check. Normal ELF: _iram_end=0x4037439c, _iram_ext_end=0x4038c78c,
_runtime_stack_end=0x3fce7800 (2048 bytes static margin); all variants retain
at least2048 bytes. Clone helper stack frame48 bytes. Markers:
[FEATURE PROC-FORK 172], [TEST PROC-FORK 172], ROOT/SD V172.
No hardware was flashed; no hardware clone/child-execution validation claimed.


### Priority 1: application fork/wait — image173 APP-FORK, ABI26

Implemented one outstanding child-first fork across the application ABI, FS
broker, kernel clone, MM image backing and wait-status collection. The fixed
Xtensa image region cannot host independent simultaneous absolute-address
programs: save all32KiB (text alias, data, heap and stack), clone context/FD state,
run only the child, then restore the parent image and reply with its child's PID.
The child receives0. Parent stays blocked until child exit, including after
child exec. Private FS cwd/mask/flags and shared file offsets are inherited;
parent cwd protection/rebasing includes its suspended record. Child usage is
accumulated in its actual parent before normal outer reap bills the shell.

waitpid supports a specific child or -1, status or NULL, and WNOHANG. Encoded
exit status is collected once; invalid pointers/options or wrong PID preserve
the record. Nested/uncollected-child forks return EAGAIN, MM exhaustion ENOMEM.
Resource failures unwind FD duplicates and backing memory without changing the
parent image. The one pending result is dropped if the parent exits without wait.
This is not general concurrent fork: no nested trees, signals, process groups,
background jobs or application fault recovery. MM owns the backing allocation;
the existing serialized FS broker coordinates lifecycle. MINIX2 forkexit.c
provides private image copy, shared-description inheritance and wait encoding;
CP32 adds child-first backing because the Xtensa setup lacks virtual remapping.

Added hello --fork and --fork-exec, ABI wrappers, production lifecycle tests
with fault/reuse coverage, FS suspended-cwd checks and compiled fork stack paths.
SRAM stays within existing heap/stack reservations by size-optimizing the pure
SD protocol and directory wrappers. Transport timing loops are unchanged. Hello
uses LTO with memcpy retained to keep all acceptance paths inside its16KiB text
slot. ABI26 hello must be updated using the on-device updater before testing.

Cumulative hardware instructions: docs/hardware/pending-tests.md. Hardware
acceptance remains pending for images171–173; no board or card was flashed.

Image173 final validation: all55 host scripts pass, including production fork
helpers, descriptor clone/rollback, private image restoration after simulated
child code/data/stack replacement, wait bounds/status/error preservation,
20 fork/reap cycles, ABI version/result/errno routing and suspended-cwd
remove/rename protection. Five clean build variants pass (normal SD, updater,
RAM, GPIO-SPI and GPIO-SPI updater). Compiled fork/exec/FS stack budgets pass.
Normal ELF: _iram_end=0x4037439c, _iram_ext_end=0x4038c734,
_runtime_stack_end=0x3fce77e0 (2080 bytes static margin). Every variant retains
at least2048 bytes; the RAM variant retains2368. Hello text is16250/16384 bytes.
ELF section/segment checks, make fsck (clean) and git diff --check pass.
No hardware was flashed. Actual Xtensa fork continuation and child-exec
restoration remain hardware acceptance items in docs/hardware/pending-tests.md.

The additional production-broker integration harness passes: launch parent,
reply0 to the cloned child, consume child exit, restore parent and reply with
child PID, collect encoded wait status, then reap the parent and verify shell
usage plus complete descriptor/MM cleanup. Physical RAM and IPC delivery are
modeled; actual Xtensa continuation remains a hardware check.


### Image174 — call0 compiler shifts / startup freeze fix (hardware pending)

Image173 hardware stopped after keyboard initialization, entering TTY/MM/CLOCK
before SD-root and timer initialization completed. The exact updater ELF has
CALL0 calls to __ashldi3/__lshrdi3 but both libgcc routines contain ENTRY/RETW:
they use the incompatible windowed ABI. The SDSC capacity calculation (the
user's 2GB card path) invokes __ashldi3 during SD initialization; optimized
clock arithmetic also references these helpers. This is a concrete ABI defect;
confirmation that it resolves the reported freeze awaits hardware.

MINIX kernel/main.c completes process initialization before restart(). CP32
must likewise preserve the boot continuation until its deliberate handoff;
Xtensa register windows are not part of CP32's call0 context contract. Added
call0 leaf shifts in klib32.S, preserving the low/high a2:a3 result convention,
a0 return address and callee-saved registers. No scheduler/FS/fork behavior,
heap size or stack reservation was changed. The image build now rejects
windowed function entry prologues in the linked ELF, using function symbols to
avoid treating literal-pool data as instructions.

Regression models the production leaf instructions for all counts0..63 on
boundary and deterministic random 64-bit inputs. A cross-assembled negative
fixture verifies rejection of ENTRY/RETW and acceptance of a call0 leaf.
The checker also rejected the original image173 updater's __ashldi3.
Five clean builds (SD, updater, RAM, GPIO-SPI, GPIO-SPI updater) pass ABI/image
checks. ELF placement: normal _iram_end=0x4037439c,
_iram_ext_end=0x4038c734, _runtime_stack_end=0x3fce77f0, margin2064 bytes.
Updater margin7632, RAM2368, GPIO3152, GPIO updater8720. FS/fork stack checks
and fsck pass. No flashing performed; image174 hardware result is pending.
Use docs/hardware/pending-tests.md for cold-boot and cumulative fork acceptance.

Image174 final host result: make tests passes all56 scripts; both replacement
helpers inspected in the updater ELF use RET.N and no ENTRY/RETW. All five
clean builds completed successfully. Hardware remains pending.


[x] Image174 hardware acceptance (2026-11-02): updater installed hello and
synced; normal image reached SD root and all CORE checks, ran ls/disk, passed
hello --fork and hello --fork-exec (both exit0), then ps showed no application
rows, shell children1/132 and HARDWARE0/0. Captures:
docs/hardware/call0-shift-v174-updater-pass.log and
 docs/hardware/app-fork-v174-pass.log. This validates the call0 shift startup
fix and the bounded fork/child-exec continuation. Repeated cycles, other service
checks and MM-origin SYS_FORK authorization are not established by these logs.

### Priority1: multiple waitable child results — image175 PROC-WAIT

MINIX mm/forkexit.c retains HANGING child records until waitpid cleanup and
excludes their PIDs from allocation. CP32 now keeps eight bounded result records
for the one foreground parent. Child image/FD resources are released at exit;
PID/status remain until collected. Further child-first forks can run before
older results are collected. waitpid accepts a specific PID or any child (-1),
NULL/valid status and options0/WNOHANG; no ordering of any-child results is
promised. Errors preserve results. Collection frees a slot; parent exit clears
all results. PID allocation skips retained PIDs even at wraparound. Child calls
cannot collect the suspended parent's other results. Full table and nested
fork return EAGAIN before MM/FS staging, and failed staging leaves records intact.

Xtensa fixed-address images still require child-first execution: this does not
provide concurrent parent progress, nested forks, signals or process-group waits.
Priority1 remains incomplete and priorities2–4 have not been advanced.
ABI26 remains compatible. New hello --wait must be installed using the updater.
It checks eight exits before wait, exhaustion, selective collection, reuse,
any-child draining and uncollected-status cleanup when run twice. Kernel tests
cover failed copyout/invalid options, duplicate PID retention, sibling isolation,
reset and allocation accounting; production broker integration now executes two
children before collecting in reverse order. PID wrap tests reserve a retained
PID. Hardware acceptance of image175 remains pending.

To retain the existing memory reservations, pure strtol conversion now uses -Os;
hello disables optional branch-target alignment padding with -mno-target-align.
No heap, image region or stack size changed. Hello text16162/16384 bytes.
Five clean builds pass: SD, updater, RAM, GPIO-SPI and GPIO-SPI updater.
Normal ELF _iram_end=0x4037439c, _iram_ext_end=0x4038c6d8,
_runtime_stack_end=0x3fce77d0, static margin2096 bytes. Other margins:
updater7728, RAM2224, GPIO3184, GPIO updater8816. All56 host scripts pass;
the added hardware-client harness also passes. ABI/image checks, FS/fork stack
budgets, ELF sections/segments and fsck pass. No board/card flashed here.
Cumulative hardware instructions: docs/hardware/pending-tests.md.


### Image175 hardware result — 2026-11-04

Normal SD boot and all CORE checks pass. hello --wait fails twice with exit107
(the test's fork-failed code during its initial eight-child loop, not errno107).
The serial output does not report the failing iteration or errno; cause remains
undetermined. Multiple-result wait acceptance is therefore failing, not complete.
Subsequent hello --fork and hello --fork-exec both pass with exit0. ps shows no
application rows and shell children0/147; the shell remains operational.
Capture: docs/hardware/proc-wait-v175-fail.log. README and pending checklist now
distinguish the passing fork regressions from this outstanding hardware issue.
Documentation-only update; no firmware change or new build claimed.


### Image176 WAIT-INIT — fix hello --wait exit107

The image175 command dispatcher omitted cp32_io_init(s) for --wait. The actual
runtime therefore returned -1/ENOSYS from the first cp32_fork, before any kernel
request, and wait_test returned107. This was an application test initialization
defect, not evidence of wait-table allocation failure. Added initialization to
the dispatcher (same contract as --fork). No fork/wait lifecycle policy changed.
The only kernel change is the image176 diagnostic identity.

Replaced the isolated wait_test/mock-wrapper harness with actual app_main plus
production io.c/heap.c and modeled kernel service callbacks. The pre-fix command
was reproduced separately: exit107, zero kernel callbacks. Fixed command passes
all eight-result checks through the real wrappers. Updating /boot/hello on SD
is mandatory; firmware-only flashing leaves the defect in the old executable.
Hardware acceptance of image176 remains pending; see the cumulative checklist.

Image176 validation: all56 scripts pass; five clean builds pass ABI/image checks.
FS/fork stack budgets and fsck pass. Normal _iram_end=0x4037439c,
_iram_ext_end=0x4038c6d8, _runtime_stack_end=0x3fce77d0 (2096-byte margin).
Other static margins: updater7776, RAM2224, GPIO3184, GPIO updater8848.
Hello text16122/16384 bytes. Hardware retest pending; no flashing performed.


[x] Image176 hardware acceptance: normal SD root (100MiB), all CORE checks,
two consecutive hello --wait runs, hello --fork and hello --fork-exec pass.
All application tests exit0. Final ps shows no application rows, shell
children0/186 and HARDWARE0/0. Capture: docs/hardware/proc-wait-v176-pass.log.
This confirms the image175 initialization fix and bounded eight-result wait
sequence, including parent-exit cleanup between invocations. The supplied log
contains one boot; cold-restart repetition and unrelated pending checks are not
claimed complete. README and cumulative checklist updated; no firmware changes.


### Priority1: nested child-first process trees — image177 PROC-TREE

MINIX mm/forkexit.c gives every child its own parent identity and private wait
state; fork can be called by a child. CP32 now supports two nested fork levels
(parent/child/grandchild) while preserving its fixed-address child-first model.
Each MM backing allocation saves the full32KiB image, filesystem record and
previous broker continuation/wait table. On exit, the immediate parent is
restored and receives the child PID. Each parent has eight private result slots;
PID allocation scans saved ancestor tables as well as the active table. A third
fork level returns EAGAIN before allocation. Allocation/FD/slot failures unwind
without damaging the suspended chain. Exiting a child discards its uncollected
already-exited descendant results; general INIT adoption is still missing.

FS saved records form a trusted ancestor chain. Directory removal/replacement
protect every ancestor cwd, and rename validates/rebases them all. Cloning an
active FS record clears its ancestor link. Nested exit/reap accounts descendant
CPU usage once to the immediate parent and ultimately the shell. Existing
child-first policy, no concurrent parent progress, no fault recovery and no
arbitrary-depth tree remain limitations. Priority1 is not complete.

Hardware command: hello --tree twice, then hello --wait, hello --fork,
hello --fork-exec, ps, mm, disk; repeat after cold restart. Update hello via the
updater first. Expect Fork tree OK and Hello exit=0 for each tree invocation.
ABI26 remains unchanged. Image177 hardware acceptance is pending.

Host validation covers two full image restores, private ancestor wait tables,
ancestor PID reservation, depth rejection, nested MM/FD/process-slot rollback,
parent-exit result cleanup, all-ancestor cwd protection, and production broker
reply routing with descendant accounting. Command-entry tests use real io.c
and exercise root, child and grandchild branches through modeled services.
All56 scripts pass. Five clean builds pass ABI/image checks, compiled FS/fork
stack budgets and fsck. Hello text16298/16384 bytes. Normal ELF:
_iram_end=0x4037439c, _iram_ext_end=0x4038c3a4,
_runtime_stack_end=0x3fce74a0 (2912-byte static margin). Other margins:
updater8384, RAM2064, GPIO3856, GPIO updater9328.

To retain heap/stack/image reservations, sdcard.c uses -Os (poll delays remain
CCOUNT-based), and FS compilation omits optional branch-target padding using
-mno-target-align, already used for hello. Peripheral accesses remain volatile
and transport deadlines remain bounded. No board/card flashed here. Record
actual hardware results separately in docs/hardware/pending-tests.md.


[x] Image177 hardware: updater Apps update OK and sync; normal boot passes
hello --tree twice, --wait, --fork, --fork-exec, ps, mm and disk. Cold restart
passes tree twice, wait, fork, ps, mm and disk; fork-exec was not entered in the
cold log. All entered application tests exit0. Shell child totals1/162 and1/78.
Captures: docs/hardware/proc-tree-v177-updater-pass.log, proc-tree-v177-pass.log,
proc-tree-v177-cold-pass.log. Nested fork continuation and repeatability accepted.

### Priority1: MINIX process groups — image178 PROC-GROUP / ABI27

Ported MINIX2 mm/getset.c GETPGRP/SETSID group semantics and forkexit.c group
selection in waitpid. Foreground launches inherit bootstrap shell group1;
setsid sets the caller's group to its PID unless already a group leader (EPERM).
Groups inherit on fork, survive exec, and restore independently with each
parent's saved continuation. Exit records retain group IDs. waitpid(0) selects
only the caller's group; pid<-1 selects that explicit group, -1 still any child.
No matching child returns ECHILD without consuming status. INT_MIN is rejected
before negation. PID allocation excludes retained group IDs as well as PIDs.

CP32 has no controlling-terminal/session object: signals, terminal job control,
setpgid and full POSIX sessions remain missing. Child-first scheduling, two-level
nesting and per-parent eight-result bounds remain. Priority1 remains incomplete.
The next acceptance uses the short hello --tree command: each child starts a new
group; its parent rejects a current-group wait then collects by explicit group.
Existing fork/wait regressions remain in the cumulative checklist. ABI27 requires
updating hello on SD; no hardware acceptance of image178 is claimed.

Image178 validation: five clean variants pass ABI/image checks, ELF placement,
compiled FS/fork stack budgets and fsck. Normal _iram_end=0x4037439c,
_iram_ext_end=0x4038c274, _runtime_stack_end=0x3fce7390 (3184-byte margin).
Other margins: updater8704, RAM2080, GPIO4128, GPIO updater9648. Hello text is
16382/16384 bytes; future acceptance additions will need further factoring or
another application. The optional target-alignment padding is disabled for
application/process/shell C objects to retain the original memory reservations.
Group lifecycle tests cover inheritance, nested creation, EPERM for leaders,
restored parent identity, current/explicit/any-child selection, missing groups,
invalid status pointer retention, INT_MIN and group1-vs-any distinction. ABI
wrapper and production broker tests pass. Hardware acceptance remains pending;
no firmware/card was flashed here.

Final image178 host validation: all56 scripts pass against the final builds.
No hardware result is claimed for the new process-group feature.


[x] Image178 hardware acceptance: two tree/group runs, wait, fork and fork-exec
all exit0; ps has no application rows and shell children0/169. SD root100MiB,
all CORE checks, mm0 and disk0. One boot supplied; no image178 cold restart
claimed. Capture: docs/hardware/proc-group-v178-pass.log.

### Priority1: process accounting API and smaller acceptance app — image179 PROC-TIMES

MINIX2 FS/time.c do_tims and kernel/system.c SYS_TIMES expose five accounting
values. CP32 now provides ABI28 cp32_times: a20-byte copied record of user,
system, child user/system and uptime ticks. The broker selects the actual caller,
locks the snapshot and validates the full writable-image range before copying.
Wrong size/descriptor returns EINVAL, invalid buffer EFAULT, old ABI ENOSYS.
Unsigned32-bit60Hz counters wrap modulo2^32. Child totals accrue on exit and
are not added again by wait; exec/fork accounting policy remains unchanged.
Xtensa flat addressing requires explicit copyout bounds; no MMU or concurrent
application execution is claimed. This completes the accounting exposure slice
of priority1; general concurrent process images, signals, fault recovery and
INIT adoption remain unfinished. Priorities2–4 have not been declared complete.

Removed retired filesystem/allocator/duplicate I/O demonstration code from
shipped hello; retained historical host fixture and production regressions.
Current process tests, exec recovery, line input, PID/PPID/env/exit remain.
Hello text4038 bytes versus16382 (75% smaller); updater embeds the smaller ELF.
New short hardware test: hello --time twice, then existing tree/wait/fork/exec,
ps, mm and disk; repeat after cold restart. Requires apps updater for ABI28.
Hardware acceptance pending; see docs/hardware/pending-tests.md.

Five clean builds pass: normal SD, updater, RAM, GPIO-SPI and GPIO-SPI updater.
Normal ELF _iram_end=0x4037439c, _iram_ext_end=0x4038c308,
_runtime_stack_end=0x3fce7430 (3024-byte static margin). Other margins:
updater21760, RAM5568, GPIO3968, GPIO updater22704. Heap and stack reservations
unchanged. ABI/image checks, ELF inspection, compiled stack budgets and fsck
(clean) pass. Marker [TEST PROC-TIMES 179] immediately precedes idle entry;
FEATURE PROC-TIMES179, ROOT/SD V179 and UPDATER179 identify this image.
No firmware/card flashed here. Full host-suite result is recorded below.

Final image179 validation: make tests passes all57 scripts. Coverage includes
production snapshot locking/ranges/unsigned wrap, runtime ABI/error mapping,
actual hello --time parent/child/timeout paths, and production broker copyout
of restored descendant totals plus non-destructive invalid-buffer rejection.
Historical filesystem and heap demos remain host-tested using the archived
fixture. Five clean builds, ELF/stack checks, fsck and git diff --check pass.
Hardware acceptance of image179 remains pending; no board/card was flashed.


[x] Image179 updater hardware: apps installed hello and sync passed; two
hello --time runs, tree, wait, fork and fork-exec all exit0. ps shows no app
rows, shell children6/175, MM0/disk0, root100MiB and all CORE checks. Capture:
docs/hardware/proc-times-v179-updater-pass.log. No normal-image or cold-restart
result was supplied for179; these remain in the regression checklist.

### Priority1: application fault termination — image180 APP-FAULT

MINIX2 kernel/exception.c routes user faults to signals; mm/signal.c's default
action terminates and forkexit.c reports signal death to wait. CP32 implements
this default-termination lifecycle for supported ESP32-S3 application faults:
EXCCAUSE0/6/9/28/29 -> SIGILL4/SIGFPE8/SIGBUS10/SIGSEGV11. The constants follow
Espressif ESP32-S3 core.h/corebits.h; no ESP-IDF runtime introduced.

Assembly checks application EPC bounds before stack writes, establishes a fresh
stack inside the dying app's fixed slot, and asks the C policy to validate the
active endpoint, owner, runnable state, cause and outer exception state. RFE
enters a reset call0 exit context; it never resumes the faulting instruction.
Normal broker exit cleanup releases files/MM/process state and restores a fork
parent, which collects a low-bit signal wait status. Foreground shell reports
128+signal. Normal exit encoding remains unchanged. The fault record is consumed
before parent restoration to prevent stale reasons affecting later exits.
Diagnostics are normal-path, removable and rate-limited: CTX V180, first4/64th.

ABI28 unchanged. New hello --fault checks four child faults, including invalid
SP, parent memory and inherited file offset; --crash checks foreground SIGILL
(exit132). Update hello via apps; repeat after normal and cold boots. No SD
format or heap/stack reservation changes. Hardware acceptance pending.
Kernel/callback faults, unsupported exceptions, out-of-slot fetch PC, double/
nested exceptions and arbitrary RAM corruption remain terminal. No signal
handlers, kill, memory isolation or concurrent application images are claimed.
Priority1 remains incomplete, before priorities2–4. See pending-tests.md.

Image180 final build validation: five clean variants pass (SD, updater, RAM,
GPIO-SPI and GPIO-SPI updater), including call0/image checks. Normal ELF:
_iram_end=0x403743e0, _iram_ext_end=0x4038c4a8,
_runtime_stack_end=0x3fce7600 (2560-byte static margin). Other margins:
updater20928, RAM4720, GPIO3504, GPIO updater21872. Hello text4374 bytes.
No heap/stack reservation was reduced. Fault classifier/reset uses144 bytes
of the512-byte budget; the conservative exit/IPC chain uses528 of3072 bytes.
Compiled FS/fork stack budgets, ELF sections/segments and fsck(clean) pass.
The linked hello fault instructions were inspected: ILL, null L32I/S32I, and
SP=0 followed by ILL. No hardware execution is claimed. Diagnostic identity:
[FEATURE APP-FAULT 180], [TEST APP-FAULT 180], SD/ROOT V180, UPDATER180 and
rate-limited [CTX V180 fault ...]. No board/card was flashed.

Final image180 host suite: all58 scripts pass against the final five builds.
Tests cover default signal mapping, owner/exception rejection gates, actual
assembly dispatch from both vectors with invalid original SP, full RFE context,
fatal fallbacks, nested fault exit/wait and MM/FD/PID/accounting cleanup, normal
exit preservation, real hello command/runtime paths and bounded stack use.
Hardware validation remains pending; follow docs/hardware/pending-tests.md.


### Image181 PROC-YIELD — cooperative application image exchange (ABI29)

[x] Image180 updater hardware acceptance: three fault-recovery runs, foreground
crash status132, time/tree/wait/fork-exec, ps, MM and disk passed. See
`docs/hardware/app-fault-v180-updater-pass.log`. No normal-image or cold-restart
capture was supplied.

Implemented `cp32_yield()` for one first-level parent/child pair. The FS broker
swaps the complete32KiB fixed-address image with its MM backing while both
processes are blocked receiving FS. Only the restored image receives a reply.
Private stacks, heap breaks, cwd/umask, process groups and wait state survive;
inherited open-file descriptions retain shared offsets. No memory protection
is required or introduced. MINIX forkexit.c supplies the live-child wait and
exit semantics; the fixed-address Xtensa image requires cooperative exchange.

A matching live-child WNOHANG returns0 without changing status. Blocking wait
resumes the child and completes after exit. Parent exec retains the parked child.
Parent exit/fatal termination drains that child before completing parent exit;
a nonterminating child can delay this. This is not INIT orphan adoption.
Nested child-first forks remain supported, but only the first-level pair exchanges.
A further parent fork while a live child is parked returns EAGAIN. Yield without
an eligible peer returns0. Timer preemption, multiple independent runnable pairs,
general process trees, MM-owned lifecycle and signals remain pending in item1.

Host tests cover production image/FS state exchange, private memory and heap,
shared offsets, live waits, exact IPC reply ownership/order, parent exit/fault,
cleanup and real hello yield/exit/exec command paths. Hardware is unverified.
New commands: `hello --yield`, `hello --yexit`, `hello --yexec`.

Five clean builds pass: SD, updater, RAM, GPIO-SPI and GPIO-SPI updater. Normal
ELF: _iram_end=0x403743e0, _iram_ext_end=0x4038c3f0,
_runtime_stack_end=0x3fce7580 (2688-byte static margin). Other margins are
20064,3856,3632,21008 bytes respectively. Read-only boot/process invariant
validators use Os to retain SRAM headroom; scheduler policy is unchanged and
heap/stack reservations are unchanged. ELF sections/segments, compiled stack
budgets and fsck(clean) pass. Marker: [TEST PROC-YIELD 181], feature181,
SD/ROOT V181 and UPDATER181. No board or card was flashed.

Final image181 validation: all59 host test scripts pass against the five clean
builds. Hardware acceptance remains pending; use docs/hardware/pending-tests.md.


### Image182 PROC-YTREE — nested cooperative process exchange

[x] Image181 updater hardware acceptance: apps/sync, three --yield runs,
--yexit, --yexec, ps with no application rows, MM and disk all pass. All CORE
checks pass and the SD root is100MiB. Capture:
`docs/hardware/proc-yield-v181-updater-pass.log`. No normal-image or cold-restart
capture was supplied, and the older regression commands were not in this log.

Image182 extends image181's cooperative exchange to the second supported fork
level. A child and grandchild can exchange private images and perform live waits
while the original parent stays blocked. After the grandchild exits, the child
can yield to its own parent. The broker's existing exit/fault/exec routing applies
at either level. PID/group reservation now scans both the parked child and all
suspended ancestors, without following the child's back-pointer in a cycle.

MINIX2 mm/forkexit.c keeps parent-child wait relationships regardless of tree
level. CP32 preserves those relationships using fixed-address image backing,
not address relocation or memory protection. Both participants must be blocked
receiving FS during exchange; only the restored image receives a reply. FS
ownership, private stacks/heap/cwd, shared file descriptions and accounting remain
intact. No allocation or disk I/O occurs in the locked image swap.

The new `hello --ytree` exercises nested private stack/data/heap and cwd/group
state, shared offsets, live WNOHANG, repeated yields and blocking wait, then
returns execution to the original parent and reaps the child. Expected output:
`Yield pair OK`, `Yield tree OK`, `Hello exit=0`. ABI29 is unchanged, but update
hello on SD. Markers: FEATURE/TEST PROC-YTREE182, SD/ROOT V182, UPDATER182.

This remains a bounded two-level tree with one deepest exchanging pair at a
time. A process with a parked live child yields toward that child, not its own
parent. Third-level forks and another fork by a parent with a parked child are
rejected. Parent exit drains descendants; no INIT adoption, timer-driven app
preemption or general independent process images are added. Plan item1 remains
incomplete. Hardware acceptance of182 is pending; no board/card was flashed.

Image182 final validation: all59 host test scripts pass, including repeated
nested exchanges, ancestor group reservations, live waits, exact broker reply
ownership, grandchild fault cleanup and all three real --ytree app branches.
Five clean builds pass (SD, updater, RAM, GPIO-SPI, GPIO-SPI updater). Normal
ELF: _iram_end=0x403743e0, _iram_ext_end=0x4038c400,
_runtime_stack_end=0x3fce7590; static margin2672 bytes. Other margins respectively:
19808,3600,3616,20752 bytes. No heap/stack reservations changed. Handoff frame
remains288 bytes; all compiled stack-budget checks pass. ELF sections/segments,
fsck(clean) and git diff --check pass. Hardware182 remains unverified.


### Image183 PROC-KILL — bounded default signal delivery (ABI30)

[x] Image182 updater hardware acceptance: application update, two --ytree runs,
--yield, ps with no remaining application rows, MM and disk pass. SD100MiB and
all CORE checks pass. Capture: docs/hardware/proc-ytree-v182-updater-pass.log.
The mistyped --ytre command was an ordinary hello invocation, not an acceptance
test. No normal-image/cold-restart capture or other regressions were supplied.

Implemented cp32_kill(pid,signal), positive PIDs only. Signal0 probes live
applications and the caller's retained, unreaped child results. SIGKILL9 and
SIGTERM15 terminate self or a parked direct child, at either supported fork
level. Other signals, nonpositive PIDs and pointer payloads return EINVAL;
missing targets return ESRCH. Terminating ancestors/other processes or probing
kernel/server slots returns EPERM. This is a bounded lifecycle policy, not full
MINIX UID-based signal permission or group selection. Retained exited children
can be probed but not signalled again; wait consumes their record.

MINIX2 mm/signal.c check_sig supplies the signal0, target selection and no-reply
on self-death behavior; forkexit.c supplies signal-status wait cleanup. CP32's
fixed-address parked child is restored solely for cleanup, never replied to or
made runnable. Parent memory/FS ownership are restored before its kill reply.
Self termination uses the existing exit/drain path; a parent with a live child
still drains that child before completing exit. Thus a nonterminating descendant
can delay parent termination, including SIGKILL: this remains a limitation of
the bounded broker, not general asynchronous signal delivery. No memory
protection, pending masks, handlers, signal return, group delivery or blocked-I/O
interruption is added. Item1 remains incomplete.

New hardware command: hello --kill. It probes self, rejects an invalid target,
terminates two parked children with SIGKILL/SIGTERM, tests child self-SIGTERM,
collects each signal wait status, checks ESRCH after reap, and verifies inherited
shared file offsets survive cleanup. Expected: Kill wait OK and Hello exit=0.
ABI30 requires an updated hello on SD. Existing older hello rejects newer ABI;
run the updater's apps command before application tests. No reformat is needed.
Markers: FEATURE/TEST PROC-KILL183, SD/ROOT V183, UPDATER183.
Hardware183 remains unverified. No board/card was flashed.

Image183 final validation: all60 host scripts pass. Tests exercise production
broker self/direct-child/nested-child termination, no reply to a dead process,
signal wait statuses, retained-child probes, reap/FD/MM/accounting cleanup,
invalid payload/PID/signal rejection, ancestor/service protection and ABI/runtime
command branches. Five clean builds pass: SD, updater, RAM, GPIO-SPI and
GPIO-SPI updater. Normal ELF: _iram_end=0x403743e0,
_iram_ext_end=0x4038c538, _runtime_stack_end=0x3fce76d0; margin2352 bytes.
Other margins respectively19072,2864,3296,20016 bytes. No heap/stack reservations
changed. Compiled stack budgets, ELF sections/segments, fsck(clean) and
git diff --check pass. Hardware183 acceptance remains pending.


### Image184 PROC-MASK — SIGTERM masking and pending delivery (ABI31)

[x] Image183 updater hardware acceptance: apps update, two --kill runs, --ytree,
--yield, ps without application rows, MM and disk pass. All CORE checks pass.
Capture: docs/hardware/proc-kill-v183-updater-pass.log. Normal-image and cold
restart, and regressions not shown in this capture, remain unverified.

Added cp32_sigprocmask(how,set,old) and cp32_sigpending(set). BLOCK, UNBLOCK,
SETMASK and null-set inquiry follow MINIX2 mm/signal.c do_sigprocmask and
do_sigpending. Mask values are transferred by value over IPC, so no application
pointer is dereferenced by the broker. Only SIGTERM has a blocked/pending
implementation; its bit is1<<14. SIGKILL's bit1<<8 is accepted but removed from
the mask. Other bits/operations are rejected with EINVAL without mutation.

Blocked SIGTERM to self or a parked direct child records one coalesced pending
bit and returns success. A child remains live/waitable until delivery. UNBLOCK
or SETMASK exposing pending SIGTERM enters normal signal termination cleanup
without replying to the application. SIGKILL remains immediate within the
existing bounded delivery policy. Each private process state owns mask/pending;
fork inherits the mask and clears child pending, image exchange preserves both,
and exec leaves them intact. A fresh foreground launch clears both. Existing
parent-exit descendant draining remains unchanged.

hello --mask tests mask inheritance, SIGKILL exclusion, repeated TERM requests,
live WNOHANG, pending inquiry and unblocking termination. Host tests additionally
cover KILL bypass and clearing pending signals in forked children. Expected: Signal mask OK,
Hello exit=0. Update hello on SD before tests: ABI31 rejects the previous hello.
Markers: FEATURE/TEST PROC-MASK184, SD/ROOT V184, UPDATER184.

This is not general asynchronous signal delivery: handlers, sigreturn,
sigsuspend, group targeting, signals interrupting blocked I/O, independently
scheduled images and timer-driven application preemption remain pending. No
memory protection was added. Plan item1 remains incomplete. Hardware184 is
unverified; no board/card was flashed.

Image184 final validation: all61 host test scripts pass. Production tests cover
mask inquiry/BLOCK/UNBLOCK/SETMASK, invalid input without mutation, coalesced
self/parked-child TERM, inheritance with pending reset, private image state,
SIGKILL exclusion, no reply on unblocking termination, correct wait status and
resource cleanup. Runtime tests cover version gating and unchanged output on
errors; real hello command tests cover parent/child and legacy-ABI rejection.

Five clean builds pass. Normal ELF: _iram_end=0x403743e0,
_iram_ext_end=0x4038c62c, _runtime_stack_end=0x3fce77e0; margin2080 bytes.
Updater/RAM/GPIO/GPIO-updater margins:18272/2048/3024/19216 bytes. The initial
RAM build was below the2048-byte threshold; compacting only the new hardware
test and keeping it out of line restored the margin. Additional fork/pending
cases remain in host tests. Hello text6966 bytes. No heap/stack reservation or
kernel functionality was removed. Handoff frame remains288 bytes. Compiled
stack checks, ELF section/segment inspection, fsck(clean) and git diff --check
pass. Hardware184 acceptance remains pending.


### Image185 PROC-IGNORE — default/ignore SIGTERM disposition (ABI32)

[x] Image184 updater hardware acceptance: two --mask runs, --kill, --ytree,
ps without application rows, MM and disk pass after updating apps. Capture:
docs/hardware/proc-mask-v184-updater-pass.log. Normal-image/cold-restart and
other regressions not present in this capture remain pending.

Added cp32_signal(signal,disposition), returning the previous disposition or -1.
Only SIGTERM and CP32_SIG_DFL/CP32_SIG_IGN are supported; SIGKILL, other signals,
handler addresses and invalid pointer payloads are rejected with EINVAL without
state mutation. This is a bounded disposition API, not POSIX signal handlers.
Following MINIX2 mm/signal.c do_sigaction, setting IGN discards pending TERM;
subsequent TERM is discarded even when masked. Fork inherits the disposition,
private image exchanges preserve it, exec keeps it, and a fresh foreground
launch resets it. SIGKILL remains unblockable/unignorable. Selecting DFL restores
the existing default termination behavior. General handlers, sigreturn, group
signals, asynchronous delivery and blocked-I/O interruption remain pending.

The hardware command hello --ignore creates pending TERM, discards it by setting
IGN, verifies empty pending state, forks, tests ignored self/direct-child TERM
and live WNOHANG, then execs hello --igexec in the child to check preservation.
The parent waits for normal exit and restores DFL. Expected: Signal ignore OK,
Hello exit=0. --igexec is an internal acceptance helper, not a standalone test
from the shell. Install updated hello: ABI32 requires updating the prior hello.
Markers: FEATURE/TEST PROC-IGNORE185, SD/ROOT V185, UPDATER185.

The broker now shares its existing reply path for signal operations instead of
duplicating send/continue blocks. To retain the RAM image margin, only ordinary
TTY character-processing routines (in_process, echo, rawecho, back_over, reprint,
out_process) use Os. Blocking task entry/resumption, hardware transport, IRQ
assembly, heap and stack reservations remain unchanged. This optimization needs
hardware line editing/echo regression alongside the signal test. No memory
protection or kernel functionality was removed. Item1 remains incomplete;
hardware185 is unverified and no board/card was flashed.

Image185 final validation: all62 host scripts pass, including disposition
validation, pending discard, mask/ignore interaction, private fork state,
SIGKILL bypass, shared signal reply routing, cleanup, runtime ABI gating and
real hello parent/child/exec-entry paths. TTY canonical/read/write regressions
and compiled stack budgets pass. Optimized TTY frames are16–32 bytes.

Five clean builds pass. Normal ELF: _iram_end=0x403743e0,
_iram_ext_end=0x4038c3f0, _runtime_stack_end=0x3fce7590; margin2672 bytes.
Updater/RAM/GPIO/GPIO-updater margins:18384/2160/3616/19328 bytes. Heap and stack
reservations unchanged. ELF sections/segments, fsck(clean), and git diff --check
pass. Tests of exec routing/entry are host modeled; the full on-card exec
inheritance acceptance is hello --ignore on hardware. Hardware185 is pending.


### Image186 APP-TEST — one-command hardware acceptance

[x] Image185 updater capture passes apps/sync, two --ignore runs, --mask, --kill,
--ytree, --time, line input, ps with no applications, MM and disk. Capture:
docs/hardware/proc-ignore-v185-updater-pass.log. The entered line was sdf; this
confirms input/echo but not the requested Backspace sequence. No normal-image
or cold-restart capture was supplied.

Added hello --t. The app explicitly requests the launcher suite; the launcher
loads a fresh foreground image for every case, preserving both fork levels.
A fork-based supervisor would consume one of those levels and invalidate tree
tests. Every case gets fresh BSS, runtime/FS/process state and normal cleanup.
The kernel and MM application lifecycle are unchanged. The same open executable
reader is reused with offset-based reads, then closed on success or failure.

The removable cp32_shell_app_tests cases list is the single place to update for
future feature acceptance. Current order: --ignore twice, --mask, --kill,
--ytree, --yield, --yexit, --yexec, --fault, --time, --tree, --wait, --fork-exec,
--exec-fail. Then ps prints, MM alloc/release and disk checks run automatically.
Each case prints [TEST option]; a load error/nonzero exit/service error stops
immediately with [TEST FAIL] and no all-pass marker. Only complete success
prints [TEST ALL PASS] followed by Hello exit=0. Stale hello without the explicit
request reports update hello, rather than pretending its generic greeting was
a test. Redirection is rejected. run /boot/hello --t is also supported.

Interactive --line remains manual; it cannot be a hands-free check. Foreground
--crash is omitted; --fault covers supported child faults without deliberately
terminating the test invocation. --igexec remains an internal --ignore helper.
ABI32 is unchanged; install updated hello before using --t. Markers:
FEATURE/TEST APP-TEST186, SD/ROOT V186, UPDATER186. No board/card was flashed;
hardware acceptance of the aggregate runner is pending.

To retain the existing RAM recovery margin, removable IPC/MM/TTY trace printers
and ordinary TTY transfer/attribute helpers use Os. Trace content/rate limits,
MM and TTY task entry loops, IRQ assembly and hardware transports are unchanged.
Heap and stack reservations are unchanged. These C helpers retain the same
MINIX line-discipline/transfer semantics; host TTY and compiled stack checks
cover them. Include line editing in hardware acceptance. No functionality was
removed. This is test-workflow work; plan item1 is still incomplete.

Image186 final validation: all62 host scripts pass. Production launcher tests
cover the full14-case sequence, stop at every individual failure, load failure,
stale app detection, MM/disk errors, direct run invocation, redirection rejection
and balanced executable closure. The real hello --t returns the explicit request;
individual application cases retain their existing host coverage. All cases
remain foreground launches rather than an extra application fork.

Five clean builds pass. Normal ELF: _iram_end=0x403743e0,
_iram_ext_end=0x4038c358, _runtime_stack_end=0x3fce75d0; margin2608 bytes.
Updater/RAM/GPIO/GPIO-updater margins:18336/2096/3552/19280 bytes. Launcher frame
is512 bytes, including the inlined runner; compiled FS/exec/fork stack budgets
pass. MM task remains O0 with a64-byte frame; its separate trace is16 bytes.
No heap/stack reservations changed. ELF section/segment inspection, fsck(clean)
and git diff --check pass. Aggregate hardware acceptance remains pending.


### Image187 PROC-SIGNALS — independent MINIX signal sets and USB-only suite

[x] Image186 updater hardware acceptance: apps/sync and the complete hello --t
sequence passed, including all14 application cases, ps with no application rows,
MM and disk, ending [TEST ALL PASS] / Hello exit=0. Capture:
docs/hardware/app-test-v186-updater-pass.log. Normal-image/cold restart remain
unverified; this capture does not add manual line-editing acceptance.

hello --t now suppresses LCD output during application tests, process listing,
service checks and the exit summary. Those messages remain on USB. Buffered
normal output is flushed before suppression; normal routing is restored on
success and failure. The display receives only the final [TEST ALL PASS] or
[TEST FAIL], followed by the normal shell prompt. A failed suite never displays
a pass marker. Standalone application/shell output is unchanged.

ABI33 extends explicit kill/default-ignore/mask/pending handling to MINIX2
signals1..15: HUP, INT, QUIT, ILL, TRAP, ABRT, EMT, FPE, KILL, USR1, SEGV, USR2,
PIPE, ALRM and TERM. SIGBUS10 is MINIX2's historical alias of SIGUSR1; the existing
Xtensa unaligned-fault mapping remains unchanged. Each signal has its own bit,
1U<<(signal-1). Independent ignore dispositions discard only that pending bit;
blocked delivery coalesces only that signal. Unblocking delivers the lowest
numbered pending signal first, matching MINIX2 mm/signal.c check_pending.
SIGKILL cannot be blocked or ignored. Fork/exec/private-image/reset behavior
extends to the full set. Out-of-range bits/signals remain EINVAL.

These are default fatal/ignore dispositions through the existing bounded self/
parked-direct-child delivery policy. No core dumps, user handlers, automatic
alarm/pipe/terminal producers, group selection, stop/continue, asynchronous
blocked-I/O interruption or timer-preempted images are claimed. Hardware faults
still force the supported default termination path rather than returning to a
faulting instruction. Plan item1 remains incomplete.

Added hello --signals at the start of --t. It queues USR1 and USR2 independently,
ignores just USR2, checks the remaining pending bit, unblocks USR1 and verifies
its wait status. Host tests cover default/ignore/mask behavior for every signal
1..15. Expected USB: Signals OK.
Update hello for ABI33 before tests. Markers: FEATURE/TEST PROC-SIGNALS187,
SD/ROOT V187, UPDATER187. No board/card was flashed; hardware187 is pending.

To retain RAM-recovery headroom without reducing heap/stacks, ordinary TTY
request handlers do_read/do_write/do_ioctl, handle_events and tty_init use Os.
Task entry/resumption loops and IRQ/hardware transport code remain unchanged.
Host TTY canonical/read/write/ioctl and compiled stack tests cover these helpers;
manual editing remains a hardware regression check.

Image187 final validation: all64 host scripts pass. Production signal helpers
cover every signal1..15, per-bit masks/ignore, selective pending discard,
coalescing, lowest-numbered delivery, KILL exclusion and fork/reset invariants.
Broker tests verify non-TERM self termination and status138 for SIGUSR1. The real
hello --signals paths are tested. Production output-routing tests verify USB-only
progress/application output, a single final LCD marker and normal output after
the suite; launcher tests cover success, every case failure, stale apps and MM/
disk failures with routing restored. TTY read/write/ioctl and stack tests pass.

Five final clean builds pass. Normal ELF: _iram_end=0x403743e0,
_iram_ext_end=0x4038c23c, _runtime_stack_end=0x3fce74d0; margin2864 bytes.
Updater/RAM/GPIO/GPIO-updater margins:18288/2048/3808/19232 bytes. A small
non-inlined hardware test keeps RAM recovery above its2048-byte threshold;
all-signal cases remain in host coverage. No heap/stack reservations changed.
ELF sections/segments, fsck(clean) and git diff --check pass. Hardware187 remains
pending; use updated apps and hello --t, capturing the USB output.


### Image188 TEST-DOTS — display progress for hello --t

[x] Image187 updater capture reaches [TEST ALL PASS] and Hello exit=0 after
hello --t, including the signals case and MM/disk checks. Capture:
docs/hardware/proc-signals-v187-updater-pass.log. Serial output confirms success;
it cannot independently prove the LCD appearance. No cold-restart capture supplied.

The suite starts a new LCD line and writes one dot immediately after each
successful check:15 application tests plus MM and disk,17 dots currently. ps is
informational and has no dot. Failure stops the dots at the last successful
check. The final pass/fail marker starts on the next line. Detailed progress,
application output and diagnostics remain USB-only. Normal shell output and
prompt resume afterward. The existing TTY DEV_WRITE path owns every dot; no
direct LCD hardware access is introduced. Failed TTY writes use the existing
panic policy. Host tests check exact dot counts, partial failure rows, USB
separation and routing restoration.

ABI33 and hello are unchanged; firmware update alone is sufficient from187.
Markers: FEATURE/TEST TEST-DOTS188, SD/ROOT V188, UPDATER188. Hardware188 pending.
The nonblocking MM source validation/allocator request dispatcher uses Os to
retain RAM recovery headroom. The MM receive/reply task loop remains O0;
allocator semantics, heap and stack reservations are unchanged. This is ordinary
MINIX-style dispatch C, without IRQ-frame or hardware-register responsibilities.

The ordinary TTY open/close/cancel request helpers also use Os to preserve
RAM-recovery margin. TTY task entry/resumption and IRQ code remain unchanged.

Image188 validation: all64 host scripts pass, including exact17-dot success
output, partial dot rows at every application failure, USB-only detail output
and immediate TTY writes for dots. Five clean builds and fsck(clean) pass.
Normal ELF: _iram_end=0x403743e0, _iram_ext_end=0x4038c220,
_runtime_stack_end=0x3fce74b0; margin2896 bytes. Updater/RAM/GPIO/GPIO-updater
margins:18304/2080/3840/19248 bytes. ELF sections/segments, compiled stack checks
and git diff --check pass. No heap/stack reservations reduced. Hardware188
acceptance remains pending; flash normal firmware and run hello --t.


### Image190 PROC-GSIG — application-family group signal delivery

Implemented ABI34 kill selectors (PID, caller group, negative group ID and
family broadcast), signal0 zombie probes, and pending delivery to saved ancestors.
Recipients are queued before tree mutation; fatal pending signals are checked
before restored continuations receive replies. Group self/child termination
uses existing resource cleanup and encoded wait statuses. Kernel/services are
excluded. INT_MIN is EINVAL; unmatched groups are ESRCH. Dispositions and masks
remain private to each image. No asynchronous preemption, handlers or blocked-I/O
interruption is claimed. Priority1 remains incomplete.

hello --groups is part of hello --t (18 success dots); ABI34 apps must be installed
with updater/apps/sync before normal firmware. Capture normal boot and cold
restart logs; expect Group signals OK and [TEST ALL PASS]. Hardware pending.
The scheduling draft's expiry flag no longer bypasses the context-handoff gate;
its original concurrent-application claim is corrected in plan.md.

Image190 validation: all65 host scripts pass. Production broker tests cover
caller-group and negative-group selection, ignored broadcast recipients,
masked saved ancestors, delivery after yield, cascading ancestor termination,
and simultaneous self/parked-child termination. Helper tests include zombie
probes, missing groups, INT_MIN, private masks and MM/FS reference cleanup.
The actual hello command is exercised for success, ABI rejection and detection
of an incorrectly resumed parent. Existing suite tests cover18-dot success and
partial failure rows with normal output routing restored.

Five clean builds (normal SD, updater, RAM recovery, GPIO-SPI and GPIO updater)
pass, along with ELF section/segment/layout and compiled stack checks. Normal
ELF: _iram_end=0x403743e0, _iram_ext_end=0x4038c3d4,
_runtime_stack_end=0x3fce7680; static margin2432 bytes. Other static margins:
updater17280, RAM1056, GPIO3376, GPIO-updater18224 bytes. RAM recovery has less
headroom because its embedded test application grew; no heap/stack reservations
were reduced. make fsck reports clean; git diff --check and local doc links pass.
Hardware190 remains unverified. No firmware/card was flashed.

[x] Image190 updater hardware acceptance: apps/sync and the complete hello --t
suite passed, including Group signals OK, Signals OK, every remaining test,
MM/disk and [TEST ALL PASS] / Hello exit=0. ps has no application rows left.
Capture: docs/hardware/proc-gsig-v190-updater-pass.log. This records one updater
boot, not normal-image/cold-restart or independent LCD appearance acceptance.


### Priority1: resource-bounded fork nesting — image191 PROC-DEPTH

Removed the fixed two-level fork/handoff limit. The process table supplies the
structural upper bound; available MM backing storage and file references determine
whether a fork can succeed. Eight retained wait results per parent and the rule
against another fork while a live direct child is parked remain unchanged.
ENOMEM/EAGAIN and descriptor-clone failure leave the caller's image/state intact.
The deepest pair may exchange at any allocated depth. Restoration, group signals,
waits and descendant accounting follow the existing saved-state chain.

MINIX2 reference: mm/forkexit.c do_fork checks process-table capacity and allocates
an independent image. CP32 still uses fixed-address Xtensa shadow copies: only
the restored image is runnable, and the FS broker owns the lifecycle. This removes
a nesting limit, not the single-resident-image restriction. General independent
scheduling, branching runnable families and INIT orphan adoption remain pending;
plan item1 is not complete.

ABI35 identifies the new nesting behavior. hello --depth exhausts resources,
yields at the deepest level, waits/unwinds each private continuation and repeats
to check reuse. At least three levels must succeed; the exact depth depends on
build and available memory. It is first in hello --t (19 success dots). The old
--tree test retains its two-level/group checks without expecting a third fork to
fail. Update applications using updater/apps/sync, then flash normal firmware.
Markers: FEATURE/TEST PROC-DEPTH191, ROOT/SD V191, UPDATER191. No hardware flashed;
image191 hardware acceptance is pending.

Image191 validation: all66 host scripts pass. New production-helper tests exercise
five levels with MM/descriptor failures injected at every depth, process-table
exhaustion, every-level cooperative exchange, live waits, private images and FS
ownership, masked group signals across the full chain, descendant accounting,
and15 complete allocation/unwind cycles. Actual hello --depth/runtime tests
cover parent/child paths, deepest yield, wait completion, stale ABI, early
exhaustion and unequal depths on reuse. Existing suite tests verify19 dots.

Five clean build variants pass. Normal ELF: _iram_end=0x403743e0,
_iram_ext_end=0x4038c3d0, _runtime_stack_end=0x3fce7680; margin2432 bytes.
Updater/RAM/GPIO/GPIO-updater static margins:16912/688/3376/17856 bytes.
RAM recovery headroom is small because it embeds the larger hello payload;
heap and stack reservations are unchanged. ELF sections/segments/layout,
compiled stack budgets, make fsck(clean), documentation links and diff checks
pass. Image191 remains build/host-tested only; no hardware was flashed.

[x] Image191 updater hardware acceptance. Two consecutive hello --t runs printed
Fork depth OK, [TEST ALL PASS] and Hello exit=0. Later the applications and
/readme were removed and apps successfully reinstalled the six executables.
Capture in docs/hardware/proc-depth-v191-updater-pass.log.

### Image192 PROC-WAIT

Applications can call cp32_wait(status) to collect any direct child through
the existing waitpid path. MINIX2 mm/forkexit.c do_waitpid uses selector -1 and
options 0 for WAIT. On Xtensa the broker restores the waiting parent's image
before copying status. A null status pointer discards the result. Both normal
and signal exit encoding follow waitpid. Priority 1 remains in progress.

hello --wait collects retained results through wait and checks ECHILD. The
depth case blocks in wait for a live child. File-offset checks now read the
installed /boot/hello ELF. Exec recovery checks EACCES on the /boot directory.
These checks work after the user deletes the demo readme. ABI36 identifies
the updated firmware/application pair. Confirm [TEST PROC-WAIT 192] and run
hello --t with the updated applications. Expect 19 dots and [TEST ALL PASS].
Hardware192 pending.

Image192 passed all 66 host scripts and five clean firmware builds. Host fsck
reported MINIX V2 clean. The normal ELF retains 2432 bytes of static margin.

[x] Image 192 updater hardware acceptance. The supplied capture shows Apps update OK,
Wait children OK, [TEST ALL PASS] and Hello exit=0. See
docs/hardware/proc-wait-v192-updater-pass.log.

### Image 193 PROC-SIGSET

Ported the five application signal-set operations declared in MINIX 2 signal.h.
CP32 validates signals 1 through 15 before shifting. Invalid numbers return
EINVAL and a null set returns EFAULT. The operations use the existing ABI 36
mask representation. The --signals case builds the mask, forks, examines the
child's pending set and checks its eventual signal exit status. Install the
updated hello and look for Signal sets OK over USB during hello --t. The
suite still produces 19 dots. Hardware acceptance for image 193 is pending.

Image 193 passed all 66 host test scripts and five clean firmware builds.
The generated MINIX V2 filesystem passed fsck.

[x] Image193 updater hardware acceptance: supplied capture reports Signal sets OK,
[TEST ALL PASS] and Hello exit=0. Archived in
 docs/hardware/proc-sigset-v193-updater-pass.log. Normal/cold-boot and LCD checks
are not established by this capture.

### Image194 PROC-REAP — retained child process capacity

MINIX2 mm/forkexit.c keeps HANGING children in procs_in_use until cleanup.
CP32's fixed-address Xtensa image model releases the child's image and kernel
slot on exit, so retained PID/status records now reserve equivalent logical
capacity across saved ancestors and a parked child. Fork returns EAGAIN before
MM allocation or file cloning when free kernel slots are covered by retained
results. Successful wait releases the reservation; failed status copyout keeps
it. Parent termination discards its own retained results, restoring capacity.
No general orphan adoption or independent application scheduling is claimed.
Priority 1 remains incomplete.

Retired hello process tests moved to tests/mm/process_hello.c and remain in
host regressions. The shipped hello keeps --slots and basic interactive/demo
options. hello --t runs --slots and an MM check, with two LCD dots and USB-only
details. Its image-specific handshake rejects old SD applications. ABI36 is
unchanged. Install via make updater / make flash-updater, apps, sync; then
make / make flash. Run hello --t twice and again after a cold restart; expect
Process slots OK, [TEST ALL PASS], Hello exit=0. Hardware194 is pending.
Markers: FEATURE/TEST PROC-REAP194, SD/ROOT V194, UPDATER194.

Image194 validation: all67 host scripts pass, including production-helper tests
for ancestor/parked-child reservations, EAGAIN before allocation, failed-copyout
retention, wait/parent-exit reuse and ten full cleanup cycles. The actual hello
entry/runtime is tested for root/leaf paths, capacity reuse, old service ABI,
ENOMEM and wait errors. The launcher rejects the previous suite handshake.
Five clean builds pass: SD, updater, RAM, GPIO-SPI and GPIO-SPI updater.
ELF sections/segments inspected; normal _iram_end=0x403743e0,
_iram_ext_end=0x4038c42c, _runtime_stack_end=0x3fce7610 (2544-byte margin).
Updater/RAM/GPIO/GPIO-updater margins:23968/7808/3488/24912 bytes.
Heap and stack reservations are unchanged. hello.elf shrank from9200 to2208
bytes. Host fsck reports MINIX V2 clean; git diff --check passes.
No hardware was flashed; image194 acceptance remains pending.

### Image195 PROC-STATE

MINIX2 src/mm/mproc.h owns per-process identity and memory information. CP32
now stores parent PID, heap floor and heap break in each proc entry, outside
fixed-address application images. Fields are appended so existing assembly
field offsets remain stable. Fork inherits bounds and sets parent identity;
handoff selects the target record; successful exec commits new bounds and
failed exec preserves them. Release zeros the fields. The saved fork metadata
no longer duplicates these values. Heap/stack reservations are unchanged.

This completes persistent ownership of these three fields, not the full MM
process manager or concurrent/preemptive application scheduling. FS still
brokers the foreground family. hello --state exercises two creation/swap/exec/
wait cycles; hello --t runs it plus MM with two LCD dots. Detailed logs stay on
USB. Install the new hello via updater/apps/sync; suite handshake195 rejects
stale applications. Service ABI36 is unchanged. Hardware195 remains pending.
FEATURE/TEST PROC-STATE195, SD/ROOT V195, UPDATER195 identify this image.

Image194 updater hardware passed: Process slots OK, [TEST ALL PASS], exit0.
Capture: docs/hardware/proc-reap-v194-updater-pass.log. No normal/cold-boot or
LCD result is inferred from that single USB capture.

Validation: all68 host scripts and five clean builds pass (SD, updater, RAM,
GPIO-SPI, GPIO-SPI updater). Production tests cover independent records,
failed clone, exchange, exec preservation/reset and cleared slot reuse;
the focused hello test covers parent/child/exec paths and failure reporting.
ELF sections/segments checked: normal _iram_end=0x403743e0,
_iram_ext_end=0x4038c334, _runtime_stack_end=0x3fce76f0 (2320-byte margin).
Updater/RAM/GPIO/GPIO-updater margins:23168/7008/3264/24112 bytes.
Existing assembly field offsets are preserved; heap/stack reservations are
unchanged. hello.elf is2788 bytes. Host fsck and diff checks pass.
No hardware flashed; image195 hardware acceptance remains pending.

### Image196 PROC-SIGOWN

MINIX2 mproc.h/forkexit.c keeps group and signal state per process, with pending
signals cleared in the new child. CP32 now uses appended process fields for
these values instead of copying them with the shadow image. Existing assembly
field offsets stay unchanged. Saved family metadata identifies its owner.
Fork inherits masks/dispositions/group; handoff uses the owner's record; exec
preserves that record; release zeros it and waits retain the exited group.
Full asynchronous handlers and independent scheduling are not implemented.

The focused hello --owner test replaces --state on device; previous tests stay
in host-only fixtures. hello --t produces two dots and USB Signal ownership OK.
Suite handshake196 requires updated hello; application service ABI36 remains.
Update via updater/apps/sync and test normal/cold boots. Hardware196 pending.
FEATURE/TEST PROC-SIGOWN196, SD/ROOT V196, UPDATER196 identify the build.

Image195 updater hardware passed apps, sync, Process state OK, ALL PASS and
exit0: docs/hardware/proc-state-v195-updater-pass.log. No normal/cold/LCD result
is inferred from this single USB capture.

Image196 validation: all69 host scripts and five clean builds pass (SD,
updater, RAM, GPIO-SPI, GPIO-SPI updater). New production tests cover persistent
signal ownership, fork inheritance, separate pending/group state, handoff,
retained exit group and20 cleanup/reuse cycles. Actual hello parent/child/exec
paths and lost-pending failure reporting pass. Exec tests verify preserved
signal/group fields on both commit and rollback.

The initial 32-bit fields failed the normal SD 2KiB headroom regression. Bounded
16-bit fields (PID<=30000, signals1..15) and direct internal call0 calls in fork
and process helpers restore the budget. These helpers already use -Os; their
calls stay in linked internal IRAM and pass linker displacement checks. ELF
sections/segments and helper disassembly were inspected. Normal _iram_end is
0x403743e0, _iram_ext_end0x4038c2a4, _runtime_stack_end0x3fce77b0:2128 bytes
static margin. Updater/RAM/GPIO/GPIO-updater margins:22864/6704/3072/23808 bytes.
Existing assembly field offsets, heap and stack reservations are unchanged.
Host fsck reports clean; diff checks pass. Hardware196 remains pending.

### Image197 PROC-IMAGE

MINIX system.c uses p_shadow/mkshadow for saved images. CP32 now records the MM
click base of each full saved image in its owning process rather than duplicate
base/live_base fields in family metadata. Zero denotes residency. Ownership is
committed only after allocation/FD cloning succeeds, transferred during locked
swaps, and cleared on restore before freeing. A process with a saved image
cannot be cloned, published or released through the lifecycle helpers.
CP32 copies text/data/stack plus FS/family metadata; MINIX M68000's data-only
shadow translation is not enabled. MM requests remain owned by the FS broker.

The focused --image test replaces --owner; previous device tests remain host
fixtures. hello --t performs nested repeated exchanges, private memory checks,
deepest-child exec and two reuse cycles, followed by MM. Expect two dots and
USB Image ownership OK. Handshake197 rejects stale hello; service ABI36 is
unchanged. FEATURE/TEST PROC-IMAGE197, ROOT/SD V197 and UPDATER197 identify it.
No hardware flashed; normal/cold/LCD acceptance for197 remains pending.

Image196 updater hardware passed Signal ownership OK, ALL PASS and exit0:
docs/hardware/proc-sigown-v196-updater-pass.log. That capture does not establish
normal/cold-boot or LCD appearance.

Image197 validation: all70 host scripts and five clean builds pass (SD,
updater, RAM, GPIO-SPI, GPIO-SPI updater). Production tests cover rollback,
process-owned backing, nested exchanges, parked clone/publish/release rejection,
restoration and20 cleanup cycles. Actual hello tests cover nested child exec,
parent exchange/reuse, stale ABI, allocation/wait failures and memory corruption.
ELF sections/segments inspected; normal _iram_end=0x403743e0,
_iram_ext_end=0x4038c2f4, _runtime_stack_end=0x3fce77f0 (2064-byte margin).
Updater/RAM/GPIO/GPIO-updater margins:23168/7008/3008/24112 bytes.
Heap/stack reservations and assembly field offsets are unchanged. Shared
ownership-failure diagnostics keep normal headroom above the required2KiB.
hello.elf is2532 bytes. Host fsck is clean; git diff --check passes.
No hardware flashed; image197 hardware acceptance remains pending.

### Image198 PROC-ZOMBIE

MINIX2 forkexit.c retains HANGING children until cleanup. CP32 now retains a
P_ZOMBIE proc slot with PID/parent/group/status after releasing the child's
image and files. Wait validates copyout before collecting the record. Real
slot occupancy replaces private eight-entry wait arrays and logical capacity
reservations. Kernel flags/context/map checks recognize zombies, scheduler
ready insertion and IPC reject them, and ps labels them ZOM. Collection does
not double-charge CPU accounting. Parent exit preserves the existing discard
policy for uncollected children; INIT adoption remains unimplemented.

Parent PID and encoded exit status use16-bit fields within the existing layout;
process PID allocation/clone validation enforces the existing30000 ceiling.
Status copyout promotes to an int before copying, preserving the application
ABI. The focused --zombie test fills the table, checks >8 retained exits,
EFAULT retention, selective collection, reuse and full drain. Handshake198
requires updated hello; service ABI36 remains unchanged. Detailed output is
USB-only; hello --t produces two dots and Zombie wait OK. Markers are
FEATURE/TEST PROC-ZOMBIE198, ROOT/SD V198, UPDATER198. Hardware198 is pending.

Image197 updater passed Image ownership OK, ALL PASS and exit0; capture in
docs/hardware/proc-image-v197-updater-pass.log. No normal/cold/LCD acceptance
is inferred from that single capture.

Image198 validation: all71 host scripts and five clean builds pass (SD,
updater, RAM, GPIO-SPI, GPIO-SPI updater). Production tests retain16 children,
exhaust actual slots, reject sibling collection, preserve EFAULT results,
collect normal/signal status and reuse slots without duplicate CPU accounting
or resource leaks across10 cycles. IPC tests reject zombie send/receive and
ready insertion. Historical nested/fault/signal/exec regressions still pass;
actual hello tests cover capacity, child exit, collection and failure reporting.

ELF sections/segments inspected. Normal _iram_end=0x403743e4,
_iram_ext_end=0x4038c368, _runtime_stack_end=0x3fce7800:2048-byte static margin.
Updater/RAM/GPIO/GPIO-updater margins:23312/7152/2992/24256 bytes. Parent/status
packing and shared lifecycle-failure strings preserve the required headroom;
heap/stack reservations and assembly-visible offsets remain unchanged.
hello.elf is2376 bytes. Host fsck is clean; diff checks pass.
No hardware flashed; image198 hardware acceptance remains pending.

[x] Image198 updater hardware acceptance: supplied capture shows the application
update followed by Zombie wait OK, [TEST ALL PASS] and Hello exit=0. Archived at
docs/hardware/proc-zombie-v198-updater-pass.log. Normal-firmware/cold-restart
acceptance and LCD appearance remain unconfirmed. This validates the focused
exited-child test, not completion of priority1 or the broader lifecycle milestone.

### Image199 PROC-FAULT

MINIX2 kernel/exception.c associates user exceptions with the affected process
through cause_sig. CP32 retains its terminal-fault policy for supported Xtensa
application exceptions, but replaces global fault metadata with process-owned
signal/cause/PC. After committing the exit frame, the terminal process no longer
needs heap bounds; a union reuses that storage without changing struct size or
assembly offsets. p_exitstatus holds the pending fault signal until broker
consumption, then later the encoded zombie status. Normal exits preserve heap
state; fault consumption is scoped to the exiting process. Clone/publication
reject terminal records. No allocation or diagnostic output occurs in the
exception classifier; the normal broker emits bounded CTX V199 diagnostics.

hello --t now runs --fault-owner plus MM (two dots): illegal/null-load child
faults, parent heap preservation and normal child reuse. Historical zombie tests
remain host fixtures. Handshake199 requires updating hello; service ABI36 is
unchanged. FEATURE/TEST PROC-FAULT199, SD/ROOT V199 and UPDATER199 identify it.
Hardware acceptance remains pending; no firmware was flashed.

Remaining to close the broader lifecycle milestone: persistent per-process
filesystem ownership and live-wait/wakeup continuations; moving creation,
execution and termination orchestration from the foreground FS broker into
MM/process services; independent child lifetime and INIT orphan adoption.
Broader priority1 also still needs independent images, timer-driven application
preemption and general asynchronous signal handlers/return/I/O interruption.

Image199 validation: all72 host scripts and five clean builds pass (SD,
updater, RAM, GPIO-SPI, GPIO-SPI updater). Tests cover independent fault records,
rejected transitions, parent heap preservation, slot reuse and existing nested
fault/exec/signal regressions. Fault classification uses128/512 stack bytes;
exit IPC uses528/3072 in every variant. ELF sections/segments inspected;
normal _iram_end=0x403743e4, _iram_ext_end=0x4038c354,
_runtime_stack_end=0x3fce77e0 (2080-byte margin). Updater/RAM/GPIO/GPIO-updater
margins:23552/7392/3024/24496 bytes. Heap/stack reservations are unchanged.
hello.elf is2160 bytes. Host fsck reports MINIX V2 clean. Hardware199 pending.

[x] Image199 updater hardware acceptance: apps and sync succeeded, both expected
SIGILL/SIGSEGV children terminated, Fault ownership OK, [TEST ALL PASS] and
Hello exit=0. Capture: docs/hardware/proc-fault-v199-updater-pass.log.
Normal/cold/LCD acceptance is not established by this USB capture.

### Image200 PROC-CONTEXT — persistent filesystem and wait records

MINIX2 FS misc.c do_fork gives each process a distinct fproc and shares open
file descriptions by reference; MM mproc retains wait/lifecycle state. CP32
now binds each application to a stable FS record and lifecycle continuation.
Fork clones descriptors once; image handoff selects those records rather than
copying descriptor arrays, namespace state or wait messages into global slots.
Ancestor signal traversal uses the process-owned continuation. Nested cleanup
releases child resources once and keeps the parent's record at its original
address. Failed clones roll back descriptor references without changing the
parent. Successful root startup binds after FS cloning, so cloning cannot
clear the continuation pointer.

ESP32-S3 still uses the fixed execution window and cooperative image exchange.
The existing task-stack-guard pointer slot is a union: tasks retain the guard
field; application entries use p_files. No assembly offsets or process-table
size change. A lifecycle pointer in the FS record identifies the stable
continuation in the fork allocation; the root has permanent static storage.
Backing allocations still have foreground-family lifetimes. This is persistent
state ownership, NOT independent process scheduling or MM-owned orchestration.

hello --t runs --fs-owner plus MM (two dots). The child changes cwd/umask,
reads an inherited descriptor, yields, and closes it; the parent verifies its
own namespace and shared offset, waits, then reads and closes its own handle.
Two rounds check slot reuse. Expect FS ownership OK, [TEST ALL PASS], exit0.
Handshake200 requires updating hello; ABI36 is unchanged. Image199 fault and
image198 zombie tests remain host fixtures. Hardware200 is pending.

Priority1 remains incomplete. Remaining implementation: independently runnable
images and timer-driven application preemption; MM/process-service dispatch for
fork/exec/exit; independent siblings, parent exit and INIT orphan adoption;
general blocking/wakeup and interruption of I/O; user signal handlers and
sigreturn/asynchronous delivery; concurrent fairness/exhaustion/leak validation.
Persistent continuations alone do not establish general live-child wakeups.

Image200 validation: all74 host scripts and five clean builds pass (SD,
updater, RAM, GPIO-SPI, GPIO-SPI updater). The new context regression verifies
stable per-process FS/continuation addresses through nested handoffs, rollback
and slot reuse using production helpers with undefined-behavior sanitization.
The actual hello test covers parent/child branches and error reporting; prior
fault, zombie, signal, exec and five-level fork regressions remain passing.
ELF sections/segments inspected; normal _iram_end=0x403743e4,
_iram_ext_end=0x4038c338, _runtime_stack_end=0x3fce77e0:2080-byte margin.
Updater/RAM/GPIO/GPIO-updater margins:23280/7136/3024/24224 bytes.
Heap/stack reservations are unchanged. hello.elf is2452 bytes. Host fsck reports
MINIX V2 clean. No firmware flashed; image200 hardware acceptance is pending.

### Image201 — FS ownership test prerequisite and diagnostic

Image200 updater hardware reached the shell, installed apps and synced, then
hello --t returned232 while opening /readme. No fork occurred and no kernel
exception was reported. The capture does not contain errno, so missing media
content versus other open failures cannot be distinguished. Image200's new
ownership behavior has not yet passed hardware acceptance.

The focused test now reads /boot/hello, the executable the shell just loaded,
instead of relying on optional /readme content. No disk mutation is added.
If opening still fails, the removable application diagnostic prints
[FS V201 open errno] followed by the numeric errno over USB during --t, before
returning232. The LCD retains the existing dots/final-result behavior.
The actual application host regression verifies the selected path and errno2
output. Firmware/handshake201 requires updating hello through apps; ABI36 is
unchanged. Hardware201 remains pending.

### Image202 — apps restores missing /readme

The user confirmed /readme was deliberately deleted, explaining image200's
exit232. The optional apps command now creates a missing /readme with short
CP32 filesystem documentation and mode0644 after updating executables. Existing
regular files are preserved without writes, including custom contents and hard
links; a non-regular /readme or disk failure stops the updater with its existing
FS error report. The bounded create path verifies writes before publication.
Normal firmware still excludes updater payloads and this maintenance helper.

The FS ownership test continues to read /boot/hello, so deleting documentation
does not invalidate a process test. Open failure diagnostics now identify V202.
Install updater202, run apps (expect /readme installed), sync, cat /readme, and
hello --t. A second apps run must report /readme unchanged. No reformat is needed.
Hardware202 acceptance remains pending.

Image202 validation: all74 host scripts and five clean builds pass. Updater
regressions cover create-only restoration, verified contents/mode, unchanged
custom files and hard links, non-regular-path rejection and write failure.
ELF sections/segments inspected; normal static headroom remains2080 bytes.
Host fsck is clean; diff checks pass. Hardware202 remains pending.

[x] Image202 updater hardware acceptance: apps recreated /readme, cat printed
its expected contents, and hello --t reported FS ownership OK, [TEST ALL PASS]
and Hello exit=0. Capture: docs/hardware/proc-context-v202-updater-pass.log.
This verifies the focused filesystem/continuation test on updater firmware;
normal/cold-start and LCD appearance are not established by the serial capture.
It does not validate independent scheduling or the other remaining priority1
features. Those items remain pending.

### Image203 APP-BOUNDARY — exception stack and image ownership boundaries

MINIX kernel save/restart switches to a kernel stack; the CP32 level1 IRQ,
syscall and terminal-application-fault C paths now use a linker-named16KiB
exception window in the existing lower boot-stack reservation. Entry never
stores through the interrupted application SP. Task stacks start at the named
upper boundary, preserving all reservations and process offsets. EXCM excludes
normal level1 nesting; illegal nested entry is terminal. Bounded production
CTX V203 diagnostics report actual C SP: kinds1/2 task IRQ/IPC and4/8 app IRQ/IPC.

MINIX shadow-aware copies are adapted to CP32's full32KiB saved images. numap
and ESP32 umap resolve saved application data/stack into validated MM backing;
IPC payload plus trusted source-header copying holds the scheduler lock.
Invalid spans, zombie slots, nonidentity saved maps and unowned backings fail.
Raw FS/TTY pointers pin the resident window across validation and synchronous
I/O, including failure paths; image activation rejects a pinned window. Times
copyout and heap zeroing hold the lock; exec keeps the window pinned while
staging/committing. This protects today's serialized broker; a future ANY-source
broker must atomically select its caller before acquiring the window pin.

Each process now owns its backing allocation for its full lifetime. Root bind
allocates32KiB and can fail cleanly; each child allocation owns that child's
image, FS record and continuation. Handoff never transfers allocation ownership;
exit frees the child's allocation and root exit frees root backing. The new
cp32_image_activate boundary is used by production handoff/exit, and changes
image residency only: no allocation, FS selection, wait-state or ready-queue
changes. It requires the scheduler lock and a kernel stack. Initial root/child
images are snapshotted, and fresh FS metadata is explicitly cleared.

This adds32KiB root backing compared with image202, lowering the RAM-bounded
maximum fork depth. Synthetic deep-fork tests do not establish device capacity.
Heap and stack reservations are unchanged. Direct internal call0 calls for
application/system helpers keep static headroom above2KiB; linker placement
and call ranges were checked by the clean builds.

hello --t now runs --irq-stack, --fs-owner and MM (three dots). The first test
holds stack canaries during CPU work for at least12 ticks and checks a
repeatable integer sequence. Expect IRQ stack OK, FS ownership OK, ALL PASS,
exit0, plus app stack kinds4/8 ok=1 over USB. Install apps for handshake203;
service ABI36 is unchanged. Image203 hardware acceptance is pending.

Validation: all77 host scripts and five clean variants pass. Assembly modeling
covers register/special-state preservation, invalid SP, no application-stack
stores and destructive replacement of app memory during dispatch. Image tests
cover independent saved sender/receiver buffers at identical virtual addresses,
owned allocation identity, rollback, pin rejection and repeated cleanup.
ELF sections/segments and host fsck pass. Normal static margin2144 bytes;
updater/RAM/GPIO/GPIO-updater22448/6560/3088/23392. hello.elf3072 bytes.

Priority1 is not complete: independent runnable scheduling/preemption, MM-owned
lifecycle orchestration, independent children and INIT adoption, general wait/
wakeup and interruptible I/O, user signal handlers/sigreturn/asynchronous delivery,
and concurrent fairness/cleanup validation remain pending. These prerequisites
are integrated into current cooperative paths; no new preemptive policy is
silently enabled or claimed tested.

[x] Image203 updater hardware acceptance: application update and sync followed
by IRQ stack OK, FS ownership OK, application exception-stack kinds4/8 ok=1,
[TEST ALL PASS] and Hello exit=0. Capture:
docs/hardware/app-boundary-v203-updater-pass.log. Normal/cold boot and LCD
appearance are not established by this USB capture.

### Image204 APP-PROCESS — integrated priority-1 process runtime

MINIX2 mm/forkexit.c, mm/exec.c, mm/signal.c and kernel save/restart establish
MM lifecycle policy, independently runnable process contexts, orphan adoption,
interruptible waits and signal return. CP32 adapts those contracts to single-core
Xtensa call0 without hardware memory protection: a private32KiB backing plus
stable FS/lifecycle metadata belongs to every live process, and final exception
return selects the resident SRAM image from the kernel exception stack.
The assembly frame layout and heap/stack reservations are unchanged.

The timer schedules competing applications without yield. FS accepts requests
from any live application, atomically selects/pins its image and releases the
pin after copying/servicing borrowed buffers. Other application images cannot
replace that window during FS/device IPC. Saved-image IPC translates both
sender and receiver buffers under the scheduler lock. Invalid resident ownership
fails closed. Generic allocator changes are also locked against return-time
ownership validation. The obsolete cooperative fork broker is excluded from
production, while its historical regressions remain explicit host fixtures.

MM now owns launch, fork, exec, exit, zombie collection, heap and accounting
requests. Clone/close/exec-staging requests are serialized by FS. Exec uses a
separate temporary image; errors preserve the caller and successful staging
closes CLOEXEC files immediately before the guaranteed commit. Parent/child
returns no longer imply child-first execution. Live and zombie orphans move to
PID1 INIT; it waits and reaps them independently. The shell uses PID2 and resumes
after the foreground root and adopted descendants finish and INIT collects every
adopted zombie. The final reap completes the job even when no live process
remains to generate MM ticks. PID allocation also
reserves the root job identity until all descendants drain.

Blocked reads and child waits retain MM-owned continuations. Clock notifications
retry nonblocking terminal reads without retaining application pointers or
blocking FS for keyboard input. A coalesced MM notification cannot be hidden by
an always-nonempty application queue. Signal delivery and transition to a wait
are checked atomically, avoiding lost interrupts; interrupted operations return
EINTR through ABI37. TTY cursor blink follows MM read waits between polls.

Signal handlers, exact full-register signal return, pending masks, asynchronous
safe-boundary injection, fork/exec inheritance, PID/group selectors and MINIX
real/effective UID checks are implemented. Zombie probes retain credentials
without extending the process layout. MM owns the authoritative handler frame;
fork inside a handler inherits it. Caught signals defer during a handler;
SIGKILL/default termination can proceed. Exec resets caught handlers while
preserving ignores, masks and pending state. Hardware faults retain terminal
process cleanup; unsupported kernel/nested faults remain terminal.

hello --t runs --process, --signals, --orphan, --io-exec and the MM check. Five
LCD dots precede [TEST ALL PASS]; detailed logs stay on USB. Tests cover CPU
progress/private state, independent siblings, repeated capacity exhaustion and
reuse, interruptible reads/waits, handlers, adoption, concurrent buffers/cwd,
shared file offsets and failed/successful exec. hello.elf is5656 bytes. Update
apps for ABI37/handshake204. Markers: FEATURE/TEST APP-PROCESS204, SD/ROOT V204,
UPDATER204. No hardware flashed; image204 hardware acceptance is pending.

Validation: all82 host scripts pass, including production MM lifecycle/rollback,
image ownership, real timer ready-queue fairness/pinning, MM wakeup priority,
signal context/credentials and FS registry/staging tests. Legacy cooperative
fixtures are retained as historical regressions, not proof of the new runtime.
Five clean variants pass: SD, updater, RAM, GPIO-SPI and GPIO-SPI updater. ELF
sections, segments, frame offsets and targeted FS/MM/IRQ/INIT stack budgets are
checked; fsck reports MINIX V2: clean. Normal _iram_end=0x40374440,
_iram_ext_end=0x4038c0e0 and _runtime_stack_end=0x3fce7630 leave2512 bytes.
Updater/RAM/GPIO/GPIO-updater margins are20208/3888/3456/21152 bytes.
Targeted peak FS/MM/IRQ/INIT call-chain budgets are3952/912/480/112 bytes,
within their reserved stacks. git diff --check passes.

Priority1 implementation is integrated; closure remains hardware acceptance:
updater apps/sync, two hello --t runs, normal firmware repetition, cold restart,
and responsive ps/mm/disk plus hello --line/cursor. Do not mark priority1 [x]
from build/host results. Background shell jobs, separate user-space services,
full POSIX sigaction/job control and memory protection are outside this scoped
process milestone and are not claimed implemented.

### Image 204 stops during the first `hello --t` launch

The updater reported `Apps update OK` and `Sync OK`. The last message,
`[MM V44 received=2 op=2100 source=1 resumed=1]`, records FS asking MM to
launch the suite request. The capture ends before the first test case or an
exception report. [Hardware log](docs/hardware/app-process-v204-launch-stall.log).

MM marked the initial image resident, skipping the instruction synchronization
normally performed on image exchange. Image 205 executes `memw` and `isync`
before publication. It also sends clock notifications to MM only for outstanding
terminal input, with one poll in flight at a time. USB now records the first two
launches through MM publication, user return, exit and FS job completion. A
timer sample identifies the interrupted PC during a prolonged handoff, and a
kernel panic prints its reason and optional signed code. The image 204 log
does not identify which stage froze. Image 205 hardware reproduction is pending.
[Hardware checklist](docs/hardware/pending-tests.md).

Image 205 passed all 82 host scripts and clean SD, updater, RAM, software SPI
and software SPI updater builds. Trace regressions check the selected return
PC, the timer sample, bounded USB output and diagnostic suppression after
completion. The hardware milestone remains open.

### Image 205 panics at the first return to PID 100

Updater hardware reported this sequence before any test case ran.

```text
[CTX V205 launch=1 alloc=0x0003FCAB]
[CTX V205 launch=1 slot=0x00000003]
[CTX V205 launch=1 files=0x00000000]
[CTX V205 launch=1 publish=0x00000064]

[PANIC V205 reason=return image]
```

The updater ELF used `loop` at `0x40389bf7` to search the allocator table in
`cp32_mem_owned`. The exception return holds `PS.EXCM` set. The CPU checks the
first allocation (the FS stack), skips the loopback and returns false before
checking MM's allocation. The same instruction selection occurred in signal
return. Image 206 compiles kernel-linked C with branch loops and checks the
linked ELF. An activation error now includes its numeric result in the panic.
[Exception-stack contract and ISA reference](docs/exception-stack.md).

The Cardputer retest is pending. Look for `[TEST EXCM-LOOPS 206]`, followed by
`rfe=0x403D8000`, `done=0x000000CC` and the individual USB test cases.

A generic Xtensa QEMU run using the ESP32-S3 compiler reproduced the lookup
with the production allocator. With EXCM clear, both builds found both owners.
With EXCM set, the image 205 build missed the MM allocation and the image 206
build found it. Both rejected wrong ownership and a range beyond the block.
All 82 host scripts and five clean builds pass, including the kernel ELF check.

## Image 206 first-fork stall — image 207 APP-SLICE

The updater completed `hello --t` launch 1 and returned its suite-request code
204. The last timer sample during `--process` showed child slot 4 at
`0x4037447F` with MM and FS in RECEIVE. The matching updater ELF identifies
that PC as the `ret.n` immediately following `syscall` in `cp32_ipc_trap`.
One sample does not determine how long the board took to exchange images.
[Hardware capture](docs/hardware/excm-loops-v206-process-stall.log).

The old scheduler could switch users on each timer interrupt. If two full image
copies consumed a tick, the selected process could take another interrupt
before executing its first instruction. Image 207 rotates users after six
charged ticks and copies images in aligned word groups. A host regression
simulates an immediate interrupt after every swap and checks both users make
progress while ready-queue invariants hold. USB now measures the first swap
with SYSTIMER and records both sides of the fork if the suite stalls again.
The first Cardputer retest passed on the image 207 updater. USB recorded the
first full image swap at 49,270 timer counts (3.08 ms), followed by signal
delivery, signal return and `Concurrent process OK`. The suite finished with
`[TEST ALL PASS]` and `Hello exit=0`. Repeat updater, normal firmware and
cold-restart runs remain pending. [USB capture](docs/hardware/app-slice-v207-updater-pass.log).

All 82 host scripts and five clean firmware variants passed. With a full
timer period per swap in the scheduler regression, both siblings executed in
250 intervals apiece across 600 timer periods. The old scheduling policy failed
the same regression. The matching SD applications can be reused for the retest.

## Image 208 USB input for hardware acceptance

Image 207 accepted shell input only from the Cardputer keyboard. The second
updater run passed after the command was entered locally.
[Image 207 USB capture](docs/hardware/app-slice-v207-updater-repeat.log).

Image 208 reads USB Serial/JTAG EP1 when bit 2 of its configuration register
indicates OUT data. The TTY task passes the bytes to the existing line
discipline. The flashed updater reported `[TEST USB-TTY 208]`, accepted
`apps` and `sync` over USB and passed two consecutive `hello --t` runs.

The normal build also passed both suites and the service and editing checks.
[Updater capture](docs/hardware/usb-tty-v208-updater.log) ·
[Normal capture](docs/hardware/usb-tty-v208-normal.log).

After disconnect and reconnect, the original host reader opened the CDC
port and the ROM reported `rst:0x15 (USB_UART_CHIP_RESET)`. The suite and
interactive checks passed on that reset. A POSIX reader using `O_NOCTTY`
and `TCSANOW` then reattached to the same shell without changing modem
lines. Its `ps` retained the accumulated child accounting.
[USB reset capture](docs/hardware/usb-tty-v208-usb-reset.log).

The passive reader captured `0x0000F041` on a subsequent cold boot. Its low
six bits are CPU0 reset cause 1 (power-on). The first shell command was
`hello --t`. It passed, followed by service and editing checks. The operator
saw the cursor blink at `Line:`, and did not see the five dots in that run.
[Cold boot capture](docs/hardware/usb-tty-v208-power-on.log).

An isolated repeat left `[TEST ALL PASS]` on screen. The operator confirmed
all five dots on the row above it. The earlier `ps` command printed more than
the LCD's 12 rows and scrolled the progress line off screen. For visual
acceptance, inspect the result before sending `ps`.
[Isolated suite capture](docs/hardware/usb-tty-v208-lcd-recheck.log).

## Image 209 process credentials

`[TEST PROC-IDS 209]` identifies the first application UID/GID query build.
The host tests cover distinct real/effective values and erroneous request
fields. The live shell launches applications with root credentials.

The updater installed hello and verified its contents. Both images returned
the four expected root IDs, exit 0 and a passing process suite.
[Updater capture](docs/hardware/proc-ids-v209-updater.log) ·
[Normal capture](docs/hardware/proc-ids-v209-normal.log).

## Image 210 signal waits

`[TEST SIGNAL-WAIT 210]` identifies the MM changes for pause and sigsuspend.
Blocking, waking and return use the same test for a deliverable signal.
The host tests include a signal already pending before the wait and a second
handler explicitly admitted by sigsuspend within the first handler.

Both signal wait tests, the credential query and the five-case process suite
passed on image 210 updater and normal firmware.
[Updater capture](docs/hardware/signal-wait-v210-updater.log) ·
[Normal capture](docs/hardware/signal-wait-v210-normal.log).

## Image 211 per-process alarms and absolute heap break

`[TEST ALARM-BRK 211]` identifies the updated MM and clock paths. The old
clock alarm signal message had no receiving handler in the active MM runtime.
Application deadlines now use its existing signal queue and coalesced timer
notifications. Absolute brk validates the requested address before modifying
the heap and shares the same commit path as relative growth.

The updater, normal SD and RAM recovery all passed alarm delivery, absolute
brk and the process suite on hardware.
[Updater](docs/hardware/alarm-brk-v211-updater.log) ·
[Normal](docs/hardware/alarm-brk-v211-normal.log) ·
[RAM recovery](docs/hardware/alarm-brk-v211-ram.log).

## Image 212 sigaction and recovery image size

`[TEST SIGACTION 212]` identifies the action query/set and delivery changes.
Image 211 had 1,648 bytes below the application window in RAM recovery.
Packing the initial disk provides room for the growing application binaries
while keeping the full 64 KiB volume and its reset behavior.

The Cardputer recovered its full 65,536-byte RAM filesystem and ran the new
action test, the alarm check and the complete process suite with exit 0.
[RAM capture](docs/hardware/sigaction-v212-ram.log).

Normal and updater SD firmware also passed sigaction, sigsuspend and the
process suite on the Cardputer.
[Updater](docs/hardware/sigaction-v212-updater.log) ·
[Normal](docs/hardware/sigaction-v212-normal.log).

## Image 213 caller-supplied exec environment

`[TEST EXEC-ENV 213]` identifies execve support. FS validates both packed
vectors before committing the new process image. Host tests exercise a
nonresident caller, malformed inputs, rollback and maximum-size stacks.

Image 213 passed two consecutive exec replacements, sigaction and the process
suite on both the updater and normal SD firmware. The normal image also
answered the process table, memory and disk queries.
[Updater](docs/hardware/exec-env-v213-updater.log) · [Normal SD](docs/hardware/exec-env-v213-normal.log).

## Image 214 filesystem access checks

`[TEST FS-ACCESS 214]` exercises real-ID path search and final permission
selection. Host fixtures use different owner, group, real and effective IDs
and assert zero disk writes. On RAM recovery the hardware returned EROFS
for a write check and passed alarm delivery and the process suite.
[RAM capture](docs/hardware/fs-access-v214-ram.log).

Both SD builds passed the writable access test and process suite on hardware.
[Updater](docs/hardware/fs-access-v214-updater.log) ·
[Normal SD](docs/hardware/fs-access-v214-normal.log).

## Image 215 effective filesystem permissions and image layout

`[TEST FS-EFFECTIVE 215]` identifies permission checks on opens, directory
reads and executable lookup, and initialization of new inode ownership. The
previous layout check compared the low IRAM end to the end of extended IRAM.
The build now reports the actual loader boundary and the kernel stack margin
below the application window. It also checks ELF load bytes at their runtime
addresses in the ESP image.

Image 215 passed effective open permissions, real-ID access, exec environment
replacement and the process suite on the updater and normal SD firmware.
Non-root creation ownership has separate host coverage.
[Updater](docs/hardware/fs-effective-v215-updater.log) ·
[Normal SD](docs/hardware/fs-effective-v215-normal.log).

## Image 216 namespace and metadata permissions

`[TEST FS-PROTECT 216]` identifies checks on namespace modifications,
owner/group changes and inode timestamps. New hardware checks are
`hello --ns` and `hello --meta`. The latter creates its scratch file with
O_EXCL and removes it after the check. The ELF places both timer IRQ
dispatchers in boot IRAM and preserves the existing process and task stacks.

RAM recovery passed both targeted checks, alarm delivery and the process
suite after moving the IRQ entries. [RAM capture](docs/hardware/fs-protect-v216-ram.log).

Image 216 passed namespace checks, writable inode metadata, alarm and the
process suite on both SD builds. The next boot independently found the
updater’s scratch file absent. The RAM build passed the read-only case.
[Updater](docs/hardware/fs-protect-v216-updater.log) ·
[Normal SD](docs/hardware/fs-protect-v216-normal.log) ·
[RAM recovery](docs/hardware/fs-protect-v216-ram.log).

## Image 217 changing process credentials

`[TEST PROC-SETID 217]` identifies setuid and setgid. The physical test drops
the child's group before its user ID, checks rejected changes and a protected
parent directory, and returns to a parent that verifies and cleans its own
exclusively created scratch directory. RAM recovery also checks rejected
writes. The 16-bit IDs are validated before any process fields change.

RAM recovery passed child credential checks and preserved root IDs in the
parent. [RAM capture](docs/hardware/proc-setid-v217-ram.log).

Image 217 passed child setuid/setgid and verified created file/directory
ownership, masked mode, and parent permissions on both SD builds. The
parent retained root IDs. Free space stayed at 102,094 KiB and 4,084 free
inodes before and after the scratch-directory test on each build. Both
completed the process suite. RAM recovery passed the read-only case.
[Updater](docs/hardware/proc-setid-v217-updater.log) ·
[Normal SD](docs/hardware/proc-setid-v217-normal.log) ·
[RAM recovery](docs/hardware/proc-setid-v217-ram.log).

## Image 218 set-ID executable metadata

`[TEST EXEC-SETID 218]` identifies the shell-launch and exec-commit changes.
The hardware command is `hello --setexec`. On writable SD, the child checks
execute-only loading, effective owner/group inheritance on an ordinary exec
and the distinction between real-ID access and effective-owner chmod. The
root parent checks its child's exit status and unlinks its own scratch file.

## Image 219 terminal ioctl

`[TEST TTY-IOCTL 219]` identifies the device-control path and console
geometry defaults. `hello --tty` reads the window dimensions, round-trips
the current termios settings, and probes regular and closed descriptors.
With `hello --tty < /readme`, stdin must report ENOTTY and the other
standard streams must still reach the console.

## Image 220 process root and cwd inode references

`[TEST FS-CHROOT 220]` identifies inode-based namespace handling and
privileged chroot. The caller’s working directory may be outside its new
root until it changes directory. GETCWD reports ENOENT in that case.
The non-mutating hardware command is `hello --chroot`. Host fixtures also
exercise active root/cwd lifetime and interrupted namespace writes.

## Image 221 general standard descriptors

`[TEST STD-FD 221]` identifies ordinary descriptor semantics for 0, 1 and
2 and the optional v37 capability query. The writable storage check uses an
exclusive `/.cp32stdfd` scratch file. The interactive alias check prints
`fd 6 ready`, then expects the line `alias`. Redirecting the check from
`/readme` exercises the inode-backed alias.

## Image 222 privileged synchronized reboot

`[TEST SYS-REBOOT 222]` identifies the FS-to-reset path. The dry check tries
unsupported modes as root and a non-root child. The explicit orphan reboot
creates one exclusive scratch file and unlinks it while the descriptor is
open. A successful reset should leave no directory entry and preserve the
pre-test free space and free inode counts. RAM reports a read-only result
without requesting this orphan reboot.
