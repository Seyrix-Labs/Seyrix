import ctypes
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
if len(sys.argv) == 1:
    library = ctypes.CDLL(str(root / "build/virtio_gpu_driver_host.dll"))
    result = library.virtio_gpu_driver_host_validate()
    assert result == 0, f"virtio_gpu_driver_host.c:{result}"
    print("PASS: production VirtIO-GPU lifecycle, allocation rollback, fragmentation, reset-timeout quarantine, and backend resource teardown.")
elif len(sys.argv) == 3 and sys.argv[1] == "display-core":
    scenarios = {
        "normal-teardown": 0,
        "held-late-completion": 1,
        "bad-fence": 2,
        "bad-used-id": 3,
        "double-completion": 4,
        "process-exit-during-attach": 5,
    }
    scenario_name = sys.argv[2]
    assert scenario_name in scenarios, f"unknown display-core scenario: {scenario_name}"
    library = ctypes.CDLL(str(root / "build/virtio_gpu_display_host.dll"))
    library.virtio_gpu_display_host_validate.argtypes = [ctypes.c_uint32]
    result = library.virtio_gpu_display_host_validate(scenarios[scenario_name])
    assert result == 0, f"virtio_gpu_driver_host.c:{result} ({scenario_name})"
    print(f"PASS: production Display Core process teardown and VirtIO-GPU {scenario_name} fault path.")
elif len(sys.argv) == 2 and sys.argv[1] == "atomic-registration":
    library = ctypes.CDLL(str(root / "build/virtio_gpu_display_host.dll"))
    result = library.virtio_gpu_display_host_registration_atomic_validate()
    assert result == 0, f"virtio_gpu_driver_host.c:{result} (atomic-registration)"
    print("PASS: full output capacity rejects VirtIO-GPU device/output publication atomically.")
else:
    raise SystemExit("usage: virtio_gpu_driver_host.py [display-core <scenario>|atomic-registration]")
