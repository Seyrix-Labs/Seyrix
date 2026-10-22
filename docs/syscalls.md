# Native Seyrix syscall ABI

ABI version 1 is a Seyrix native interface. It does not claim Linux syscall or
POSIX compatibility. Stable constants live in `kernel/include/seyrix/abi.h`; user
programs include the corresponding syscall wrapper declaration from
`userland/include/seyrix/syscall.h`. Kernel process, thread, and page-table
structures are private.

## Register contract

| Register | Meaning |
| --- | --- |
| RAX | syscall number on entry; result on return |
| RDI, RSI, RDX, R10, R8, R9 | arguments 0 through 5 |
| RCX, R11 | clobbered by the architectural SYSCALL/SYSRET contract |

Results are signed 64-bit values. Errors are negative Seyrix error numbers in
RAX. The first table is version 1:

| Number | Name | Behavior |
| ---: | --- | --- |
| 0 | `SEYRIX_SYS_EXIT` | Terminate the process with arg0 as its status; never returns |
| 1 | `SEYRIX_SYS_WRITE_DEBUG` | Copy up to 256 bytes from arg0, arg1 length, and write diagnostic text; returns byte count |
| 2 | `SEYRIX_SYS_GETPID` | Return the calling process PID |
| 3 | `SEYRIX_SYS_OPEN` | arg0 NUL-terminated absolute path, arg1 flags (must be zero); return descriptor |
| 4 | `SEYRIX_SYS_CLOSE` | arg0 descriptor; return zero |
| 5 | `SEYRIX_SYS_READ` | arg0 descriptor, arg1 destination, arg2 requested byte length; return delivered bytes or zero at EOF |
| 6 | `SEYRIX_SYS_SEEK` | arg0 descriptor, arg1 signed 64-bit offset, arg2 whence; return new absolute offset |
| 7 | `SEYRIX_SYS_WRITE` | arg0 descriptor, arg1 source, arg2 byte length; return bytes written |
| 11 | `SEYRIX_SYS_SPAWN` | arg0 absolute executable path, arg1 argc, arg2 user argv pointer vector; return child PID |
| 12 | `SEYRIX_SYS_WAIT` | arg0 owned child PID; return signed exit status |

Phase 8E defines spawn's previously unused arguments. Path-only callers pass
zero argc/argv, as the existing wrapper does. At most 16 arguments and 1,024
aggregate NUL-terminated bytes are copied before process creation. Oversized
vectors return -2BIG (7), invalid pointers -FAULT (14), executable-policy denial
-ACCESS (13), and malformed/unsupported ELF -NOEXEC (8). The complete current
number/error list remains in `kernel/include/seyrix/abi.h`.

Errors currently defined are `SEYRIX_ERR_NOSYS` (38), `SEYRIX_ERR_FAULT` (14),
`SEYRIX_ERR_INVAL` (22), and `SEYRIX_ERR_NOMEM` (12). Unknown numbers return
`-SEYRIX_ERR_NOSYS` without terminating the caller. `write_debug` is temporary
diagnostic output, not stdout, a descriptor, or a file operation. Lengths over
256 return `-SEYRIX_ERR_INVAL`.

## Entry and return

The x86-64 architecture layer enables EFER.SCE and programs STAR, LSTAR, and
FMASK. FMASK clears IF and DF. SYSCALL does not change RSP, so assembly first
uses `swapgs` to reach the kernel GS record, saves user RSP there without
dereferencing it, and immediately switches to the TSS.RSP0 stack for the current
thread. `IA32_KERNEL_GS_BASE` names `{stack_top, saved_user_rsp}` and is updated
with TSS.RSP0 during every scheduler switch. There is no per-CPU GS data beyond
this record. Phase 5A requires user GS_BASE to be zero because TLS is not
supported; entry rejects a nonzero user base and process exit clears active
kernel GS state before scheduling away. User GS data is never trusted as a
kernel pointer.

Interrupts stay disabled through frame capture, validation, dispatch, and return
setup. PIT preemption occurs in userspace; the syscall body is non-preemptible except for explicit atomic blocking in stdin/wait.
The entry checks CPL0, frame bounds on the trusted stack, the active process CR3,
TSS.RSP0, canonical userspace RIP/RSP, and permitted RFLAGS. SYSRETQ is used for
validated ordinary state. IRETQ handles flag combinations that need it. Invalid
return state terminates the offending process; a broken kernel entry invariant
panics. Deferred reaping excludes the currently executing stack and inactive
CR3 is required before process page tables are freed.

SYSRET uses dedicated GDT user selectors CS=0x33 and SS=0x2b because its STAR
selector arithmetic places SS eight bytes below CS. Phase 4's IRET test selectors
remain CS=0x1b and SS=0x23. Kernel selectors remain 0x08/0x10; the TSS is at
selector 0x38.

## User memory

Userspace occupies `[SEYRIX_USER_MIN, SEYRIX_USER_END)` (`0x400000` through
`0x80000000`). Zero-length copies succeed for pointers from USER_MIN through
USER_END inclusive and do not dereference memory. Non-empty copies reject
overflow, noncanonical/out-of-range addresses, kernel addresses, unmapped pages,
supervisor mappings, and nonwritable destinations. Each page in a range is
checked through the process's existing page tables. Data is copied via the
supervisor HHDM alias only after those checks. `write_debug` copies to a bounded
kernel buffer before logging, so malformed pointers return FAULT instead of
faulting the kernel.

SMEP and SMAP are deferred. Phase5C supplies shell/libc and spawn/wait. There is no fork/exec replacement, signals, networking, dynamic linker or POSIX layer. Phase 8G adds bounded capability IPC below.

## Phase 5B files

The additive calls retain ABI version 1 and numbers 0–2 unchanged. Flags zero
means read-only; all other flags return ROFS. Paths are copied byte-by-byte into
a 128-byte kernel buffer before central VFS parsing. Missing NUL in the first
128 bytes returns NAMETOOLONG; a fault before NUL returns FAULT. Paths must be
absolute and obey [VFS path rules](vfs.md). No cwd is available.

SEEK_SET=0, SEEK_CUR=1, SEEK_END=2. Offsets are signed; absolute results must
be between zero and file size inclusive. Negative results or positions past EOF
return INVAL. Signed positive addition overflow returns OVERFLOW. INT64_MIN
is handled without signed negation overflow. Failed seeks preserve position.
Reads advance only after successful delivery; they never alter file contents.
A zero-length read checks the descriptor and returns zero regardless of buffer.
Nonzero reads validate the entire requested buffer even at EOF. Invalid buffer
ranges return FAULT without changing destination or position. Regular file
reads may return fewer bytes than requested at EOF. Every open has its own offset.

Additional native errors: NOENT=2, BADF=9, NOTDIR=20, ISDIR=21, MFILE=24,
ROFS=30, NAMETOOLONG=36, OVERFLOW=75. These values are Seyrix constants;
they do not constitute Linux errno compatibility. There is no file write,
fstat, dup, stdin/stdout/stderr, public exec or POSIX compatibility claim.

## Phase 5C native additions

ABI version remains 1; syscall numbers 0–6 retain their exact meanings and
write_debug regression coverage. New calls use RAX number, RDI/RSI/RDX arguments,
signed RAX result; RCX/R11 are clobbered by SYSCALL. No POSIX claim is made.

| Number | Call | Result |
|---|---|---|
| 7 | write(fd, buffer, length) | bytes or negative error |
| 8 | tty_clear() | 0 or BADF |
| 9 | opendir(absolute_path) | fd >= 3 or negative error |
| 10 | readdir(fd, destination) | 1 entry, 0 end, negative error |
| 11 | spawn(absolute_path) | child PID or negative error |
| 12 | wait(child_pid) | child status or CHILD |

write accepts fd 1/2 and rejects fd 0 or absent descriptors with BADF. Regular
initramfs handles return ROFS. Maximum request is 65536 bytes; larger requests
return INVAL. A zero-byte TTY write returns 0 even with a null buffer after fd
validation. The entire nonzero range is checked before output. Staging is 256
bytes; successful calls return the full count, and a later copy failure returns
the prefix already written. No raw user pointer reaches the renderer.

TTY reads validate writable destination mappings before sleeping. They return
completed-line prefixes, preserving any unread suffix. Seek and close on stdio
return BADF. Directory opens deliberately use opendir so ordinary open retains
Phase5B ISDIR behavior. readdir returns this fixed 144-byte structure:
uint64 size; uint32 type (0 file, 1 directory); uint32 reserved (0); char name[128].
Names are NUL terminated and zero padded. Only successful copy increments the
per-open entry index. EOF is stable and separate opens have independent indices.

spawn copies a bounded 128-byte path, resolves VFS, validates ELF and creates a
private process/user stack/kernel thread stack. Missing files return NOENT,
directories ISDIR, invalid ELF NOEXEC, exhausted resources NOMEM, invalid user
paths FAULT. No fork, exec replacement, arguments or environment are supported.
wait accepts only a direct child and consumes its status once. A fault produces
128 + exception vector; normal exit returns its signed status. Reaped/nonchild
PIDs return CHILD. Parent death orphans retained children for deferred cleanup.

## Graphics and input (Phase 8F)

Syscall 22 uses RDI=operation, RSI=display lease and RDX=argument. It supports
query, acquire/release, create/destroy surface, bounded presentation and event
polling. User buffers remain private RAM; no framebuffer physical address is
exposed. See [the native graphics ABI](native-graphics-api.md) for exact layouts,
limits, errors and lifetime rules. Existing syscall numbers remain unchanged.

## Phase 8G IPC

ABI version 1 is extended additively with syscall 23 (`SEYRIX_SYS_IPC`) and 24
(`SEYRIX_SYS_SPAWN_IPC`). IPC arguments are operation, owned handle, record
pointer and flags. IPC spawn arguments are path, argc, argv and one owned handle
to move. The dispatch table has 27 entries. All existing numbers remain intact.
Both send and receive can suspend through the existing IF-clear GS-aware atomic
block. See [native IPC API](native-ipc-api.md) for exact operations and errors.

Syscall 26 uses RDI=display operation, RSI=primary opaque handle, and
RDX=versioned request/response pointer. ABI version remains 1. The Display Core
requires the separate PROCESS_CAP_DISPLAY grant; Phase 9G.1 grants it to no
normal process. See [native display API](native-display-api.md) for layouts,
limits, lifecycle, and errors.
