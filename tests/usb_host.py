import ctypes
from pathlib import Path

library = ctypes.CDLL(str(Path(__file__).resolve().parents[1] / 'build' / 'usb_host.dll'))
library.validate_usb.restype = ctypes.c_int
line = library.validate_usb()
if line:
    raise SystemExit(f'USB production parser validation failed at usb_host.c:{line}')
print('PASS: production USB composite selection, descriptor boundaries, hub limits and nested route rejection.')

library.validate_xhci_topology.restype = ctypes.c_int
line = library.validate_xhci_topology()
if line:
    raise SystemExit(f'xHCI topology host validation failed at xhci_topology_host.c:{line}')
print('PASS: production xHCI nested contexts/TT ancestry, reset timeout, disappearing child, pending report suppression, recursive detach, quarantine and DMA pool reuse.')
library.validate_usb_storage.restype = ctypes.c_int
line = library.validate_usb_storage()
if line:
    raise SystemExit(f'USB storage production validation failed at usb_storage_host.c:{line}')
print('PASS: USB BOT descriptors, CBW/CSW ownership/residue, SCSI sense/readiness/capacity 512/4096, READ10/16 overflow, prohibited opcodes, timeout/disconnect and stall recovery.')
library.validate_usb_mbr.restype = ctypes.c_int
line = library.validate_usb_mbr()
if line:
    raise SystemExit(f'USB MBR production validation failed at usb_storage_host.c:{line}')
print('PASS: read-only MBR primary partition parsing, 512/4096 sector conversion, bounds, overlap and publication rollback.')
library.validate_xhci_storage.restype = ctypes.c_int
line = library.validate_xhci_storage()
if line:
    raise SystemExit(f'xHCI storage production adapter validation failed at xhci_topology_host.c:{line}')
print('PASS: production xHCI storage bounce/split/partition reads, busy serialization, retained mount/root removal, disconnect, timeout quarantine, reset order and partial initialization cleanup.')

line=library.validate_mouse()
if line:
    raise SystemExit(f'USB boot mouse parser validation failed at usb_host.c:{line}')
print('PASS: production USB boot mouse selection, minimum packet, protocol and truncated/malformed descriptor rejection.')

line=library.validate_xhci_mouse()
if line:
    raise SystemExit(f'xHCI boot mouse transport validation failed at xhci_topology_host.c:{line}')
print('PASS: production xHCI mouse enumeration, endpoint-sized TDs, 3/4/8-byte boot reports, signed movement, buttons, malformed/short/residual reports, singleton rejection and DMA retirement/reuse.')
