# Coding conventions

Kernel code uses C17, four-space indentation, braces on their own lines, and
`snake_case`. Prefix exported kernel interfaces by owning subsystem; `arch_`
denotes the architecture seam. Headers use guards and include their own required
types. Keep files small and focused.

Use fixed-width types for hardware fields, `size_t` for sizes, and explicit units
for quantities. Check arithmetic overflow before pointer/length operations.
Document ownership, lifetime, interrupt context, locking, and failure semantics
when those concepts become relevant. Avoid packed structures except where a
specified wire/hardware ABI requires them.

Freestanding means no host OS headers, startup files, system libraries, allocation,
or hosted runtime. Clang's freestanding integer headers are permitted. Compiler
generated runtime helpers must be implemented locally before code needs them;
Phase 0 links without such helpers. No floating point or SIMD in early kernel
code. Volatile is for hardware/protocol observation, not thread synchronization.

Architecture instructions belong under `arch/`. Warning-clean builds are required;
do not silence warnings globally to hide bugs. Tests must check observable
behavior. Record untested targets explicitly. Distinguish plans from working code
in documentation and review descriptions.
