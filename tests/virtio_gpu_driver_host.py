import ctypes
import subprocess
import sys
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

root = Path(__file__).resolve().parents[1]


def run_two_output_execution_suite(library: ctypes.CDLL) -> None:
    drain = library.virtio_gpu_driver_host_ack_drain_fixture
    drain.argtypes = [ctypes.c_uint32]
    drain.restype = ctypes.c_int
    assert drain(0xFFFFFFFF) == 1, "quiet COMMIT drain rejected empty serial input"
    assert drain(4) == 0, "COMMIT drain accepted a duplicate arriving within the guard"
    assert drain(10) == 0, "COMMIT drain missed a duplicate arriving on its deadline yield"

    execution = library.virtio_gpu_driver_host_two_output_execution_validate
    execution.argtypes = [ctypes.c_uint32] * 9
    execution.restype = ctypes.c_int

    def run_execution_case(name: str, command0: int = 0, fault0: int = 0,
                           occurrence0: int = 0, command1: int = 0, fault1: int = 0,
                           occurrence1: int = 0, auth_flags: int = 15,
                           age_ms: int = 0, reset_timeout: int = 0) -> None:
        result = execution(command0, fault0, occurrence0, command1, fault1,
                           occurrence1, auth_flags, age_ms, reset_timeout)
        assert result == 0, f"virtio_gpu_driver_host.c:{result} (two-output {name})"

    # Host-only production-driver fixture. It seeds synthetic verified claims and
    # never receives, creates, or issues a signed operation-5 frame.
    run_execution_case("success", age_ms=0)
    run_execution_case("stale-grant", age_ms=30001)
    run_execution_case("preflight-denied", auth_flags=14)
    run_execution_case("same-run-mismatch", auth_flags=13)
    run_execution_case("missing-cleanup-ack", auth_flags=11)
    run_execution_case("missing-start-ack", auth_flags=7)
    run_execution_case("wrong-challenge-start-ack", auth_flags=31)
    run_execution_case("duplicate-start-used-as-commit", auth_flags=47)
    run_execution_case("forged-start-signature", auth_flags=79)
    run_execution_case("grant-expired-after-start-acceptance", auth_flags=143)
    run_execution_case("missing-commit-ack", auth_flags=271)
    run_execution_case("duplicate-commit-frames", auth_flags=527)

    VGPU_CMD_RESOURCE_CREATE_2D = 0x0101
    VGPU_CMD_RESOURCE_UNREF = 0x0102
    VGPU_CMD_SET_SCANOUT = 0x0103
    VGPU_CMD_RESOURCE_FLUSH = 0x0104
    VGPU_CMD_TRANSFER_TO_HOST_2D = 0x0105
    VGPU_CMD_RESOURCE_ATTACH_BACKING = 0x0106
    VGPU_CMD_RESOURCE_DETACH_BACKING = 0x0107
    FAULT_DEVICE_ERROR = 1
    FAULT_BAD_FENCE = 2
    FAULT_BAD_USED_ID = 3
    FAULT_DOUBLE_USED = 4
    FAULT_BAD_USED_LENGTH = 5
    FAULT_BAD_RESPONSE_TYPE = 6
    FAULT_MALFORMED_HEADER = 7
    FAULT_TIMEOUT = 8
    FAULT_QUEUE_CORRUPTION = 9

    # Exercise each operation boundary on both independently scoped outputs.
    for name, command, occurrence in (
        ("create-output-0", VGPU_CMD_RESOURCE_CREATE_2D, 1),
        ("create-output-1", VGPU_CMD_RESOURCE_CREATE_2D, 2),
        ("attach-output-0", VGPU_CMD_RESOURCE_ATTACH_BACKING, 1),
        ("attach-output-1", VGPU_CMD_RESOURCE_ATTACH_BACKING, 2),
        ("transfer-output-0", VGPU_CMD_TRANSFER_TO_HOST_2D, 1),
        ("transfer-output-1", VGPU_CMD_TRANSFER_TO_HOST_2D, 2),
        ("select-output-0", VGPU_CMD_SET_SCANOUT, 1),
        ("select-output-1", VGPU_CMD_SET_SCANOUT, 2),
        ("flush-output-0", VGPU_CMD_RESOURCE_FLUSH, 1),
        ("flush-output-1", VGPU_CMD_RESOURCE_FLUSH, 2),
        ("clear-output-0", VGPU_CMD_SET_SCANOUT, 3),
        ("clear-output-1", VGPU_CMD_SET_SCANOUT, 4),
        ("detach-output-0", VGPU_CMD_RESOURCE_DETACH_BACKING, 1),
        ("detach-output-1", VGPU_CMD_RESOURCE_DETACH_BACKING, 2),
        ("unref-output-0", VGPU_CMD_RESOURCE_UNREF, 1),
        ("unref-output-1", VGPU_CMD_RESOURCE_UNREF, 2),
    ):
        run_execution_case(name, command, FAULT_DEVICE_ERROR, occurrence)

    # Malformed completions at the attachment boundary fail closed.
    for name, kind in (
        ("bad-fence", FAULT_BAD_FENCE),
        ("bad-used-id", FAULT_BAD_USED_ID),
        ("double-used", FAULT_DOUBLE_USED),
        ("bad-used-length", FAULT_BAD_USED_LENGTH),
        ("bad-response-type", FAULT_BAD_RESPONSE_TYPE),
        ("malformed-response-header", FAULT_MALFORMED_HEADER),
    ):
        run_execution_case(name, VGPU_CMD_RESOURCE_ATTACH_BACKING, kind, 1)
    run_execution_case("timeout-reset", VGPU_CMD_RESOURCE_ATTACH_BACKING,
                       FAULT_TIMEOUT, 1)
    run_execution_case("device-wide-reset", VGPU_CMD_TRANSFER_TO_HOST_2D,
                       FAULT_QUEUE_CORRUPTION, 1)
    run_execution_case("partial-cleanup", VGPU_CMD_RESOURCE_FLUSH,
                       FAULT_DEVICE_ERROR, 1, VGPU_CMD_RESOURCE_UNREF,
                       FAULT_DEVICE_ERROR, 1)
    print("PASS: bounded two-output host execution order, per-output attribution, exact 64x64 resources, authorization and duplicate START/COMMIT rejection, command-boundary faults, malformed completions, timeout quarantine, partial cleanup, and device-wide reset.")

    # Quarantined DMA is intentionally retained when reset itself times out;
    # exercise this last, then exit this isolated process without resetting PMM.
    run_execution_case("timeout-quarantine", VGPU_CMD_RESOURCE_ATTACH_BACKING,
                       FAULT_TIMEOUT, 1, reset_timeout=1)


if len(sys.argv) == 1:
    library = ctypes.CDLL(str(root / "build/virtio_gpu_driver_host.dll"))
    result = library.virtio_gpu_driver_host_validate()
    assert result == 0, f"virtio_gpu_driver_host.c:{result}"
    print("PASS: production VirtIO-GPU lifecycle, allocation rollback, fragmentation, reset-timeout quarantine, and backend resource teardown.")
    print("PASS: malformed second-output EDID aborts discovery; shared device reset releases DMA safely.")
    fault_result = library.virtio_gpu_driver_host_phase9g5e_fault_validate()
    assert fault_result == 0, f"virtio_gpu_driver_host.c:{fault_result} (Phase 9G.5E fault injection)"
    gate_result = library.virtio_gpu_driver_host_two_output_gate_validate()
    assert gate_result == 0, f"virtio_gpu.c:{gate_result} (two-output authorization lifecycle gate)"
    print("PASS: two-output selection requires a successful transfer, permits post-selection flush, enforces one selection, and reserves bounded clear retries.")
    print("PASS Phase 9G.5E invalid resource ID is fenced and contained to its output")
    print("PASS Phase 9G.5E malformed response type, length, and header are rejected")
    print("PASS Phase 9G.5E resource exhaustion and malformed DMA inputs fail closed")
    print("PASS Phase 9G.5E queue used-ring corruption triggers reset and retirement")
    print("PASS Phase 9G.5E reset timeout and late completions remain quarantined by existing tests")
    print("PASS Phase 9G.5E repeated resource create/attach/transfer/flush/detach/destroy lifecycle (16 submits)")
    subprocess.run(
        [sys.executable, str(Path(__file__).resolve()), "two-output-execution"],
        cwd=root,
        check=True,
    )

    display_library = ctypes.CDLL(str(root / "build/virtio_gpu_display_host.dll"))
    display_library.virtio_gpu_display_host_two_output_prepare.restype = ctypes.c_int
    display_library.virtio_gpu_display_host_two_output_submit.argtypes = [ctypes.c_uint32]
    display_library.virtio_gpu_display_host_two_output_submit.restype = ctypes.c_int64
    display_library.virtio_gpu_display_host_two_output_finish.restype = ctypes.c_int
    prepared = display_library.virtio_gpu_display_host_two_output_prepare()
    assert prepared == 0, f"virtio_gpu_driver_host.c:{prepared} (two-output prepare)"
    start_gate = threading.Barrier(2)

    def concurrent_submit(output_index: int) -> int:
        start_gate.wait(timeout=10)
        return display_library.virtio_gpu_display_host_two_output_submit(output_index)

    with ThreadPoolExecutor(max_workers=2) as pool:
        futures = [pool.submit(concurrent_submit, index) for index in range(2)]
        results = [future.result(timeout=30) for future in futures]
    assert results == [0, 0], f"two-output concurrent presents: {results}"
    two_output_result = display_library.virtio_gpu_display_host_two_output_finish()
    assert two_output_result == 0, f"virtio_gpu_driver_host.c:{two_output_result} (two-output finish)"
    print("PASS: two-output isolation, independent accounting, shared-queue contention/fences, local and device-wide failures, and teardown/re-setup.")
elif len(sys.argv) == 2 and sys.argv[1] == "two-output-execution":
    library = ctypes.CDLL(str(root / "build/virtio_gpu_driver_host.dll"))
    run_two_output_execution_suite(library)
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
    raise SystemExit("usage: virtio_gpu_driver_host.py [two-output-execution|display-core <scenario>|atomic-registration]")
