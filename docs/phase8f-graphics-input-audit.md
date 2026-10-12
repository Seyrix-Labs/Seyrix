# Phase 8F graphics and input audit

Audited 2026-10-11 before implementation. Phase 8D and 8E audit, design,
engineering and acceptance documents were read. Existing dirty work is retained.

* Limine discovery in `framebuffer.c` validates descriptor mappings, reserved
  framebuffer aperture, dimensions, pitch, mask overlap and 16/24/32-bit RGB.
  The owned device mapping is supervisor-only. `fb_pack` converts RGB channels.
* The terminal has reserved PMM backing, a retained cell model, dirty rows and
  a console spinlock with IRQ exclusion. Other boot/checkpoint pixel writers
  bypass that lock. There is no display lease or user presentation interface.
  All pixel stores must respect a graphics gate, including console clearing.
* USB descriptor parsing accepts boot keyboards only. xHCI uses fixed device
  and DMA pools, one interrupt report per device, matched completion pointers,
  bounded topology workers, Stop Endpoint/Disable Slot retirement and DMA
  quarantine on uncertain teardown. Boot mouse protocol and short reports need
  distinct validation; do not reinterpret mouse bytes as keyboard reports.
* Keyboard input is translated to characters and navigation, losing releases.
  The 128-character terminal queue drops newest. Raw HID transitions need a
  separate bounded owner queue. PS/2 remains a terminal fallback; graphics
  keyboard acceptance will use USB boot keyboard, with fallback limitations
  explicitly documented.
* PCI routing already owns MSI-X/MSI/INTx setup, vector registration, ACPI
  routing and polling fallback. Mouse transport can share this controller path.
* Phase 8D private processes own at most 1024 RAM pages, 32 regions and guarded
  one-page user stacks. W^X and complete-span usercopy are enforced. Do not
  expose device mappings or enlarge the budget for a full-screen buffer.
* Native syscalls use RAX number and RDI/RSI/RDX/R10/R8/R9 arguments. Dispatch
  runs with IF clear on one CPU. Small nonblocking graphics calls can use that
  exclusion, without allocating or waiting while a spinlock is held.
* ELF applications are independently linked and VFS-loaded. Process termination
  is deferred while worker references exist; completed termination must revoke
  graphics resources before parent wait/reap, including faults and cancellation.
* Firmware power first syncs/fences storage and quiesces controllers. xHCI DMA
  retirement must retain those contracts. Graphics owns no storage resources.

Missing interfaces: display query, exclusive lease, bounded surfaces, validated
presentation and ordered pointer/key events. Unsafe assumptions: terminal is
always sole pixel writer; all HID interrupt packets are eight-byte keyboards;
character input can stand in for press/release; a full-screen 32-bit buffer fits
every process. Initial solution uses private user tiles, kernel staging and
explicit lease/handle generation, with no GPU or general IPC.
