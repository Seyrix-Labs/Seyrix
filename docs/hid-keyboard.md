# HID Boot keyboard

The interface must be class 3, subclass 1, protocol 1, alternate setting zero,
with an interrupt IN endpoint. Class SET_PROTOCOL value zero selects Boot mode.
SET_IDLE duration zero is requested; generic HID report-descriptor parsing,
mouse reports, output LED reports and Caps Lock are outside this phase.

An eight-byte report has modifier byte, reserved byte and six key usage IDs.
Only exact eight-byte reports with a zero reserved byte are accepted. Rollover,
POST-failure and undefined error usages reject the entire report and retain
previous state. Up to six simultaneous keys are compared against the prior
array. Duplicate slots and held keys emit no repeated press; release reports
update state. Left/right Shift translate letters, digits and common punctuation
using the same `keyboard_translate` function as PS/2. Enter, Backspace, Tab and
Space feed the existing character queue. Ctrl/Alt shortcuts and deliberate
key-repeat generation are not implemented.

The xHCI ISR validates event slot, endpoint, physical TD pointer, completion
code and report transfer length before parsing. It feeds `keyboard_push`, which
wakes the existing keyboard worker. The worker calls the existing TTY; Ring 3
stdin blocking and shell command dispatch are unchanged. The shell does not
identify the backend. The first actual emitted USB key produces one milestone
from worker context; normal reports are otherwise silent.

Tests exercise invalid lengths, modifiers, simultaneous keys, error reports,
one thousand repeated held reports, hardware transfer-ring wrap and real shell
commands with the emulated PS/2 controller absent.

Phase 6B.4 scans up to eight configurations and all bounded interface/endpoint
records. Vendor, nonboot HID and other composite interfaces may precede the
selected keyboard. Each device has independent endpoint ring, report buffer,
previous-key array and active ownership. Detach clears producer eligibility before
retiring the slot; pool reuse starts from a zeroed HID state. Multiple keyboards
feed the same existing queue without sharing their held-key history. Tests remove
each keyboard in turn and demonstrate input through the survivor. Mouse interfaces
are not selected; USB mouse remains deferred until desktop/windowing.
