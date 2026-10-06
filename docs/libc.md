# Native libc and CRT

libseyrix.o is a reusable relocatable ELF library, linked with the existing
Windows-native Clang/LLD tools. No archive tool, hosted runtime or dynamic loader
is required. All sources rebuild each invocation; a failed build invalidates
executables, the library, archive and ISO.

The deliberately small native API lives in userland/libc/include/seyrix/libc.h.
Wrappers return signed syscall results directly; no errno global is provided.
String/memory helpers include strlen, strcmp, strncmp, memcpy, memmove and memset.
print, puts, putchar and bounded integer output use stdout. There is no printf,
allocator, environment, TLS, constructor machinery or ISO/POSIX compatibility
claim.

Reusable assembly _start clears RBP and DF, aligns RSP to 16 bytes before calling
int main(void), then calls exit(main_result). Initial argc/argv are unspecified
and unused. Stacks remain private, zero-filled, guarded and non-executable.
Hello and the shell use libc. Filetest retains its low-level ABI assertions while
using the common startup object. abihello preserves the original Phase5A test
application and all its production SYSCALL/user-copy assertions.
