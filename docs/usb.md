# Phase 6A USB keyboard path

PCI discovery selects xHCI; controller initialization installs resident DMA
rings; each connected USB2 root port is reset and assigned a device slot. The
device is addressed through xHCI Address Device (which performs SET_ADDRESS).
EP0 reads eight descriptor bytes, evaluates a changed EP0 max packet size,
reads the full device descriptor, reads the configuration header and bounded
configuration body, then selects a HID boot keyboard interface. USB requests
select the configuration, Boot protocol and idle duration zero. Configure
Endpoint installs interrupt IN, after which one report TD stays outstanding.

Only the first configuration and first matching alternate-zero boot keyboard
interface are selected per device. Full/low/high-speed USB2 root-port keyboards
are supported. No strings or generic report descriptor parser are needed.
Two controllers and eight boot-connected root devices per controller are fixed
limits. Unsupported devices fail cleanly and release device DMA after a confirmed
Disable Slot. Port events acknowledge changes but do not enumerate new devices.

Parsing checks device size/type and speed-specific EP0 packet sizes. The
configuration body is at most 4096 bytes, its returned length must equal
wTotalLength, and every descriptor must fit the remaining body with nonzero
length. Interface and endpoint fixed lengths, endpoint counts, endpoint number,
reserved address bits, packet size, transfer type and interval are checked.
HID descriptor subdescriptor counts must fit its length. A malformed descriptor
anywhere in the configuration rejects it; unsupported interfaces do not acquire
a keyboard endpoint. No device-supplied length controls an unbounded copy.

Hubs are identified by device class and reported on serial/framebuffer; no hub
driver is implemented without evidence that the physical test topology needs it.
Use a keyboard connected directly to a built-in port for the initial hardware
test. A physical port can still contain an internal hub: the diagnostic must be
checked before assuming the keyboard is root-attached.
Windows host inspection finds the present 320F:5000 keyboard directly beneath
the AMD 1022:149C root hub. This is topology evidence on the development host,
not a confirmed Seyrix physical boot result or identification of the user's
intended test machine.

Ownership: static USB records remain resident. EP0 buffers, input/output contexts,
EP0 and interrupt rings and report buffers are PMM frames owned by the controller.
Only confirmed controller halt/reset or successful Disable Slot permits freeing
referenced frames. A timed-out request quarantines its ring; it cannot be reused
for a subsequent request. Failed quiescence retains a measured fixed DMA pool.
No DMA allocation/free, blocking or shell work happens in the ISR.

USB mouse, mass storage, generic HID, broad hotplug, other USB controllers and
all broader Phase 6 subsystems remain deferred.
