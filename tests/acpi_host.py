import ctypes
from pathlib import Path

library = ctypes.CDLL(str(Path(__file__).resolve().parents[1] / 'build' / 'acpi_host.dll'))
library.validate_all.restype = ctypes.c_int
line = library.validate_all()
if line:
    raise SystemExit(f'ACPI validation failed at acpi_host.c:{line}')
line = library.validate_hardening()
if line:
    raise SystemExit(f'ACPI hardening failed at acpi_host.c:{line}')
print('PASS: ACPI discovery, checksums, bounds, overrides, MCFG, transactional rejection and RSDT/XSDT preference.')
