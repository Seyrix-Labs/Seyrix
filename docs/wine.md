# Long-term Wine compatibility strategy

Status: planned, outside Phase 0. No Wine source or Windows binary loader exists.

Wine will be ported as a user-space compatibility subsystem, with its libraries
and supporting server processes. Seyrix kernel will supply general-purpose
facilities; it will not contain Wine, Win32 APIs, or PE application execution
policy. Wine can implement Windows behavior over Seyrix libc/POSIX facilities.

Prerequisites include protected processes, threads and TLS, robust synchronization,
virtual mappings and protection changes, signals/exception delivery, descriptors,
VFS, IPC, sockets, ELF dynamic loading, and a usable C runtime. Graphical programs
also need windowing, graphics presentation, input and audio. These must work for
native software first. Architecture compatibility alone is insufficient.

Later feasibility work should select a specific upstream Wine version, audit its
Unix interfaces, create a porting matrix, and test console programs before GUI
programs. Plan separate work for x86/32-bit processes, Windows exception semantics,
address-space constraints, executable-memory policy, and graphics APIs. No promise
of universal compatibility or Linux binary compatibility is made.

Do not implement kernel special cases merely because Wine might need them.
Require concrete porting evidence and document any unavoidable ABI extensions.
