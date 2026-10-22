import ctypes
from pathlib import Path

root = Path(__file__).resolve().parents[1]
library = ctypes.CDLL(str(root / "build/virtio_gpu_driver_host.dll"))
result = library.virtio_gpu_driver_host_validate()
assert result == 0, f"virtio_gpu_driver_host.c:{result}"
print("PASS: production VirtIO-GPU lifecycle, partial DMA allocation rollback, reset-timeout quarantine, and backend resource teardown.")
