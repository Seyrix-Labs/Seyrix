# ACPI AML routing subset

Phase 6B.3 uses a bounded, read-only routing evaluator. It does not implement a
complete AML interpreter, execute initialization/power methods, touch operation
regions, or program interrupt links. DSDT and up to 16 SSDTs come from validated
FADT/root-table references; their checksums and signatures are checked before
loading. Bytes are copied before temporary firmware mappings are released.

Limits: 128 KiB aggregate AML, 2048 namespace nodes, 96-byte canonical paths,
32 nested parse/evaluation frames, 16 roots, 1024 routing entries. There is no
heap or PMM allocation for the namespace, values or route tables. Any bound,
unsupported top-level declaration, malformed evaluated object or conflict makes
the routing namespace unavailable. MADT/MCFG and message IRQ services remain usable.

## Supported declaration and name forms

* `NameOp` (08), `AliasOp` (06), `ScopeOp` (10), `MethodOp` (14).
* `DeviceOp` (5B82), `ProcessorOp` (5B83), `PowerResourceOp` (5B84),
  `ThermalZoneOp` (5B85): only namespace envelopes are traversed. No processor,
  thermal or power functionality is executed.
* `ExternalOp` (15), `MutexOp` (5B01), `EventOp` (5B02): syntactic declarations
  only. External declarations do not supply evaluable values.
* `OperationRegionOp` (5B80) is skipped after bounded static operands;
  `FieldOp` (5B81), `IndexFieldOp` (5B86), `BankFieldOp` (5B87) are skipped by
  their checked package length. Field access is unsupported.
* `NoopOp` (A3).
* RootChar, ParentPrefixChar, NameSeg, DualNamePrefix, MultiNamePrefix and
  NullName, with validated NameSeg characters and bounded ancestor lookup.
  Duplicate objects are rejected; reopening an existing scope is allowed.

Uncalled methods are opaque checked envelopes, so unrelated firmware methods
may contain other opcodes. This is not permission to execute those opcodes.
No scanning for opcode bytes or guessing where an unsupported object ends occurs.

## Evaluable routing expressions

* Zero (00), One (01), Ones (FF); Byte/Word/DWord/QWord constants
  (0A/0B/0C/0E), StringPrefix (0D), BufferOp (11), fixed PackageOp (12).
* Named values/aliases, bounded reference chains, zero-argument methods.
* `ReturnOp` (A4), `IfOp` (A0), optional `ElseOp` (A1), `LEqualOp` (93),
  `LNotOp` (92), and Noop. Conditions require integer operands. Selected method
  bodies must terminate in a supported return; other side effects are rejected.
* The optional root `_PIC(1)` accepts only a one-argument method consisting of
  `StoreOp` (70), `Arg0` (68), an existing integer Name target, and optional
  Noops. Its validated store changes the private namespace value to APIC mode.
  Hardware stores and broader `_PIC` methods make routing unavailable.

Package lengths include their encoding bytes and are checked against enclosing
bounds. Resource Buffers require an exact constant declared size. VarPackage,
locals, arithmetic, dynamic buffer fields, loops, method arguments/calls other
than the narrow `_PIC`, hardware region reads/writes and dynamic namespace
construction are unsupported. Reference cycles terminate at the evaluation bound.

## Routing and resource objects

`_HID` accepts string or encoded EISA IDs for PNP0A03/PNP0A08 roots and PNP0C0F
links. `_SEG`, `_BBN`, `_ADR`, `_PRT` and required `_CRS` must be supported values.
Link `_CRS` accepts an assigned single IRQ small descriptor (length 2 or 3) or
Extended Interrupt descriptor (one consumer interrupt, no ResourceSource tail).
Descriptor bounds, reserved IRQ flags, EndTag position/checksum, SourceIndex,
nonempty single IRQ assignment, trigger, polarity and sharing are checked.
Dependent alternatives, multiple/conflicting interrupt descriptors and unassigned
links are rejected. Root `_CRS` reads one fixed Word/DWord/QWord bus address
range with zero translation/granularity; other resources are traversed by length.

`_SRS`, `_PRS`, `_DIS`, `_STA`, `_INI` and power methods are never executed.
A usable current `_CRS` is required; unsupported or unassigned links fail closed.
These limits cover q35's APIC-mode GSI link devices, constant direct routes and
static/return-only assigned links. Firmware requiring PIRQ operation-region
reads or resource-building methods remains unsupported, including i440fx's
dynamic IQCR links. Physical firmware support beyond this subset is unverified.
