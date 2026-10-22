import json
import ctypes
from pathlib import Path

root = Path(__file__).resolve().parents[1]
library = ctypes.CDLL(str(root / "build/virtio_gpu_protocol_host.dll"))
result = library.virtio_gpu_protocol_host_test()
assert result == 0, f"VirtIO-GPU protocol host assertion failed at C line {result}"
output = root / "build/verification/phase9g2"
output.mkdir(parents=True, exist_ok=True)
(output / "virtio-gpu-protocol-host-results.json").write_text(
    json.dumps({"status": "PASS", "suite": "VirtIO-GPU OASIS 1.4 host protocol"}, indent=2) + "\n",
    encoding="utf-8",
)
print("PASS: VirtIO-GPU 1.4 wire layouts, PCI capability selection, queue rules, responses, EDID and format mapping")
