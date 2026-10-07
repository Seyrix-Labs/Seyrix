# Bounded USB2 hubs

The hub class path requires a device-class-nine USB2 hub with a valid alternate-zero
hub interface and interrupt IN endpoint. GET_DESCRIPTOR(HUB) first reads seven
bytes, then reads the advertised length, bounded to 32 bytes. The parser requires
7 + 2 * ceil((ports + 1) / 8) bytes: header, DeviceRemovable and PortPwrCtrlMask.
Port count is 1–8. Descriptor lengths, characteristic encoding and interrupt packet
capacity must agree. Full-speed and high-speed upstream hubs are supported;
low-speed or SuperSpeed hubs are rejected.

SET_CONFIGURATION precedes hub requests. SET_FEATURE(PORT_POWER) is issued for
switchable hubs and bPwrOn2PwrGood determines a bounded settling wait. Each port
uses class GET_STATUS, CLEAR_FEATURE for its five USB2 change bits and
SET_FEATURE(PORT_RESET). Reset checks connection, enable, reset completion and
overcurrent at most 50 times separated by one timer tick. A disappeared child
cannot be addressed after a failed reset. Root ports have a separate bounded
USB2 reset path with proper PORTSC W1C writes and connection rechecks.

Configure Endpoint installs the Hub, Number of Ports and high-speed TT Think Time
fields along with the hub interrupt endpoint. Evaluate Context is not used to
configure hub fields. Each hub has one outstanding change bitmap TD. The ISR
marks completed hub work and does not rearm it until the worker clears changes,
avoiding an interrupt storm on an uncleared bitmap. Bit zero requests hub GET_STATUS
and CLEAR_FEATURE for hub-level changes. Every 250ms the separate sleeping worker
also scans ports as a bounded fallback. Control/command completions remain IRQ-driven.

A root device has route zero and hub depth zero. A child appends its parent port
in the next four-bit route tier: port 3 below a root hub gives 0x3; port 2 below
that nested hub gives 0x23. The original physical root port is retained separately.
A third hub or a child beyond depth two is rejected; missing tiers, already occupied
route tiers and out-of-range downstream ports fail closed. Parent object pointers
and downstream port numbers identify children independently of the route string.

Low/full-speed children below a high-speed hub carry that hub slot ID and its
physical downstream port in the xHCI TT fields. A full-speed nested hub propagates
its inherited TT ancestry to children. High-speed children have zero TT fields.
Multi-TT-capable hubs use their mandatory alternate-zero single-TT mode; MTT stays
clear. Selecting the optional multi-TT alternate is not implemented. This limits
throughput, which is acceptable for keyboards. The QEMU hub is full-speed and does
not emulate real split scheduling, so physical high-speed TT validation is pending.

A root connection event disables its entire tree immediately. A hub bitmap
suppresses descendant keyboard reports until each immediate parent port has been
checked; this prevents queued reports from crossing an observed topology change.
Detach disables producers first, recursively retires descendants, stops each Running
interrupt endpoint with Stop Endpoint and consumes forced stopped events before
Disable Slot before removing DCBAA ownership and resetting object metadata. The
six pages remain accounted in the static pool. If disable completion is uncertain,
the object, slot and pages remain quarantined. No descendant points to a reusable
parent until its own retirement succeeds; controller failure prevents new attaches.

QEMU's eight-port hub in the installed build advertises a short power-mask bitmap.
It is rejected rather than accommodated by a controller/vendor quirk. Positive
QEMU tests explicitly use four-port hubs. Correctly sized eight-port descriptors
are supported by the production parser; physical eight-port testing is pending.
USB3 hub interfaces, optional multi-TT alternates and broader USB classes are deferred.
USB mouse remains deferred until desktop/windowing.
