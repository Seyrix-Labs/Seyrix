# Native IPC API

Phase 8G is COMPLETE within the verified single-vCPU QEMU scope. Acceptance is recorded in
[IPC design](phase8g-design.md).

Include `<seyrix/ipc.h>` from `userland/libc/include`. Wrappers return signed
64-bit results directly; no errno global exists. ABI version 1 uses syscall 23
for IPC and syscall 24 for explicit capability inheritance at spawn.

```c
struct ipc_pair pair;
if (ipc_pair_create(&pair)) return 1;
const char *args[] = {"ipcclient", "exchange"};
int64_t child = spawn_ipc("/bin/ipcclient", 2, args, pair.side[1]);
// On success only the child owns side[1]; failure leaves the parent owning it.
struct ipc_message message = {.version=IPC_VERSION, .type=7, .length=3,
                              .data={'h','i','!'}};
if (child > 0) {
    ipc_send(pair.side[0], &message, 0);
    ipc_receive(pair.side[0], &message, 0);
    wait(child);
}
ipc_close(pair.side[0]);
```

The child calls `ipc_inherited()` for its moved handle. Existing `spawn` and
`spawn_args` inherit no IPC handles, even if a live handle value is in argv.
`spawn_ipc` moves only the requested endpoint and grants the child no graphics
capability; the child cannot acquire display ownership through that spawn.
There is no operation that opens an endpoint by PID, public ID or token value.
Handles are caller-owned, non-reused generation values; knowing one never grants
access to another process's table. Spawn moves one side; it does not duplicate
it. A child may explicitly move its inherited side to its own child later.

| Wrapper | Successful result / semantics |
|---|---|
| `ipc_pair_create(struct ipc_pair *)` | 0; writes two process-owned handles |
| `ipc_inherited()` | positive handle, or BADF when none |
| `spawn_ipc(path, argc, argv, handle)` | child PID; moves exactly one handle atomically |
| `ipc_send(handle, const struct ipc_message *, flags)` | 0; one copied message enqueued |
| `ipc_receive(handle, struct ipc_message *, flags)` | 0; one complete message copied and consumed |
| `ipc_send_batch(handle, messages, count, flags)` | count; atomically enqueue 1–8 complete messages |
| `ipc_receive_batch(handle, messages, capacity, flags)` | 1–8; consume available messages, up to capacity |
| `ipc_close(handle)` | 0; side revoked and waiters woken |
| `ipc_get_stats(struct ipc_stats *)` | 0; bounded global resource/traffic counters |

Graphics applications that need one blocking loop for both inputs can call
`gfx_wait_any(graphics_token, ipc_handle, GFX_WAIT_SOURCES)` from
`<seyrix/graphics.h>`. It returns the ready-source bitmask and leaves both
queues untouched; use `GFX_EVENT` and `IPC_RECEIVE` to consume data. The legacy
form supports one IPC handle. `gfx_wait_any_set` uses the same syscall to
atomically wait on graphics and up to three IPC handles; set-mode readiness
bits identify each handle, and a disconnected drained channel is reported
ready for cleanup. Existing two-handle callers remain compatible. Validation
and errors are documented in [the native graphics API](native-graphics-api.md).

Both send and receive block by default. `IPC_NONBLOCK` (1) returns -AGAIN (11)
on full/empty queues; other flag bits return -INVAL (22). A send source is copied
before sleeping. A receive destination is revalidated when a message is ready.
Invalid output memory does not consume a queued message.

Messages are 272 bytes: four 32-bit fields `version`, `type`, `length`, `reserved`
and a 256-byte payload. `version` must equal `IPC_VERSION` (1), `reserved` must be
zero, and `length` may be 0 through 256. Type and payload are opaque to the kernel.
Unused payload bytes are returned as zero. Always supply a full message record,
even for a zero-length payload. No user pointers are passed as transport-owned
storage. Pointer-valued application payloads confer no mapping or access rights.

Batch operations are additive syscall 23 operations 6 and 7. Send copies and
validates the complete bounded source array before queue mutation; it enqueues
all records together when enough slots are available, otherwise it blocks or
returns `-AGAIN` without enqueuing a prefix. Receive copies up to the requested
capacity and consumes records only after all selected records copy successfully;
an invalid later destination can leave earlier destination bytes written, but
the queued messages remain available. The operations do not change the legacy
single-message calls or record ABI. `IPC_NONBLOCK` applies to the whole batch.

Limits: 16 global connected pairs, eight owned handles per process, eight queued
messages per direction, eight blocked sender/receiver slots per side. Pool memory
is static. Per-process capacity returns -MFILE (24), global endpoint exhaustion
-NOSPC (28), generation exhaustion -OVERFLOW (75), malformed records -INVAL,
bad spans -FAULT (14), stale/foreign handles -BADF (9).

Closing or terminating one owner makes sends fail with -PIPE (32). The remaining
peer drains any incoming messages already queued, then receive returns -PIPE.
Messages destined for the closed side are discarded. Closing the final side
reclaims the pair. Blocked operations whose own handle is closed or moved return
-BADF if the owning thread survives. Process cancellation retires its blocked
threads; peer waits wake and observe disconnection. A wait set treats a
disconnected, drained endpoint as ready so a service can drop that handle and
keep waiting on remaining channels.

Low-level syscall 23 arguments are `(operation, handle, record, flags, 0, 0)`.
PAIR and STATS use the record pointer; INHERITED takes no arguments. CLOSE uses
the handle. SEND/RECEIVE use handle, record and flags. Syscall 24 arguments are
`(path, argc, argv, handle, 0, 0)`. Existing spawn argument limits and errors apply.

Build and package the independent examples:

```powershell
./scripts/Build.ps1
./scripts/Build-App.ps1 -Source userland/apps/ipcserver/main.c -Output build/ipcserver.elf
./scripts/Build-App.ps1 -Source userland/apps/ipcclient/main.c -Output build/ipcclient.elf
./scripts/New-Image.ps1 -Phase8G
./tests/Phase8G.ps1 -HostOnly
./tests/Phase8G.ps1 -Qemu
```

The complete runner rebuilds apps, tests 64/128/256 MiB native sessions and
isolated lifecycle fixtures, executes configured regressions, saves hashes and
restores the ordinary image. `-SkipRegression` cannot establish full acceptance.
No physical disk, SMP or shared-memory transport is included. Phase 9B's
capability-negotiated Aero window protocol is described in
[Aero compositor](aero-compositor.md).
