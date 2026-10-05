# POSIX compatibility strategy

Status: planned. `libc/` and `userland/` are empty scaffolding.

Native Seyrix syscalls are the kernel contract. Seyrix libc supplies C runtime,
startup/termination, allocation, standard I/O, strings, TLS, errno, and POSIX
wrappers. Implement compatibility in user space wherever possible. Kernel
facilities must nevertheless provide real isolation and correct underlying
semantics; wrappers cannot emulate missing security guarantees.

Develop support in measured groups: minimal C runtime and ELF startup; files and
descriptors through a VFS; process execution and waits; clocks and pthreads;
signals and mmap; sockets, poll and IPC. Define descriptor duplication,
close-on-exec, shared file offsets, interrupted calls, partial I/O, permissions,
and unlink lifetime explicitly. Use conformance tests and real small Unix-source
ports as evidence. Do not advertise POSIX conformance before it is measured.

The shell, services and native applications will be separate user-space programs.
Package/repository policy, networking, dynamic libraries and desktop are later
work. ELF format support does not imply Linux executable ABI compatibility.
