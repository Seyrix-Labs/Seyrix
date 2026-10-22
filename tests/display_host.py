import ctypes
import json
from pathlib import Path

root = Path(__file__).resolve().parents[1]
library = ctypes.CDLL(str(root / "build/display_host.dll"))
result = library.display_host_test()
assert result == 0, f"display host assertion failed at C line {result}"
output = root / "build/verification/phase9g1"
output.mkdir(parents=True, exist_ok=True)
(output / "display-host-results.json").write_text(
    json.dumps({"status": "PASS", "suite": "Display Core host"}, indent=2) + "\n",
    encoding="utf-8",
)
print("PASS: Display Core ABI validation, capability denial, handles, leases, limits, copy faults, lifecycle, events, overflow, reset, teardown, and PMM recovery")
