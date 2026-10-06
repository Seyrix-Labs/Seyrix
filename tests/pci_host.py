import ctypes
from pathlib import Path

library = ctypes.CDLL(str(Path(__file__).resolve().parents[1] / 'build' / 'pci_host.dll'))
library.validate_pci.restype = ctypes.c_int
line = library.validate_pci()
if line:
    raise SystemExit(f'PCI host validation failed at pci_host.c:{line}')
print('PASS: production PCI MSI-X page-crossing programming, dual dispatch, mapping/function-mask rollback and vector recovery.')
