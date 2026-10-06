# Shell

/bin/sh is a separate static Ring 3 ELF, loaded through VFS. It uses only native
syscalls/libc, never framebuffer memory or keyboard ports. The prompt is `$ `.

Commands: help, clear, echo, pwd, ls, cat, info, exit. pwd prints `/`. ls lists an
absolute directory using opendir/readdir; info reports file size or directory entry byte sizes. cat streams
one or more absolute filenames through open/read/close. Unknown executable names
receive a fixed `/bin/` prefix; absolute executable paths also work. Spawn creates
a private address space and wait suspends the shell until child termination.

Lines hold at most 255 characters, arguments at most 16. Repeated spaces and tabs
are accepted. Empty input prints another prompt. Argument overflow is rejected.
There is no quoting, variable expansion, pipes, redirection, fork, background job,
chdir, signals or job control. Executable arguments are not passed to children.

The archive also includes /bin/ttytest, /bin/ttyfault and /bin/ttyprogress for
native negative, fault and concurrent progress verification. ttytest requires
an `ok` line when it announces its stdin blocking test. These diagnostic programs
are independent ELF files; their source assertions are not shell built-ins.

