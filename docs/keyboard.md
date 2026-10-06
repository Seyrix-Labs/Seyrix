# Keyboard

The initial backend uses the legacy i8042 first port, IRQ1, controller translation
and set-1 scancodes. Initialization has bounded controller waits. Port I/O is
confined to ps2_keyboard.c. QEMU q35 is the verified target.

Presses translate basic US letters, digits, whitespace and punctuation. Left and
right Shift are independent; Caps Lock affects letters. Releases update modifier
state but generate no text. Extended keys are ignored. No Ctrl+C semantics,
mouse or virtual terminals are implemented. Phase6A adds a USB HID Boot keyboard
backend using xHCI interrupt IN. Both backends share `keyboard_translate` and
the same character queue, worker and TTY. See [HID keyboard](hid-keyboard.md).
USB Caps Lock and key repeat are deferred. Missing PS/2 no longer prevents a
USB-only machine from reaching the shell.

The IRQ producer writes a fixed 128-byte FIFO. Overflow drops the newest character
and increments a counter, preserving queued order. It wakes a permanent kernel
worker. The worker removes bytes with interrupts disabled and calls the TTY with
interrupts restored. Neither IRQ handling nor translation executes shell code.

The automated FIFO overflow proof fills and drains the queue before the input
worker starts, checks all 128 bytes in order, checks one dropped byte and resets
state before hardware is enabled. Interactive acceptance separately uses actual
QEMU keyboard IRQ delivery. Diagnostic user IRQ counts observed while stdin is
blocked prove a second Ring 3 process is scheduled during a waiting read.
