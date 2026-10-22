import ctypes
import sys

library = ctypes.CDLL(sys.argv[1])
library.validate_pci_mapping.restype = ctypes.c_int
line = library.validate_pci_mapping()
if line:
    raise SystemExit(f'PCI mapping host validation failed at pci_mapping_host.c:{line}')
print('PASS: PCI mapping bounds, RAM/physical/virtual overlap, borrowed-handle lifetime, rollback and uncertain-map quarantine.')
