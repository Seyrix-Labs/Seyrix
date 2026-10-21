import ctypes
from pathlib import Path

root = Path(__file__).resolve().parents[1]
library = ctypes.CDLL(str(root / "build/phase9e_host.dll"))
result = library.phase9e_host_validate()
if result:
    raise SystemExit(f"Aero UI production framework host assertion {result}")
print("PASS: Aero UI production framework lifecycle, IPC validation, widget ownership, layout geometry, pointer capture, text editing, Inter/Noto rendering, canvas clipping/blending, allocation failure and resource cleanup.")
