import copy
import hashlib
import json
import tempfile
import unittest
from datetime import timedelta
from pathlib import Path

from phase9g5b_ownership import (
    CALLBACK_ATTRIBUTION_PROOF,
    PINNED_QEMU_SHA256,
    PINNED_QEMU_PACKAGE,
    PINNED_QEMU_VERSION,
    REQUIRED_EVIDENCE,
    REQUIRED_TRACE_EVENTS,
    SCHEMA,
    VerificationError,
    normalize_qmp_pci,
    parse_guest_serial,
    timestamp,
    utc_now,
    verify_bundle,
    verify_observations,
    write_json,
)


RUN_ID = "0123456789abcdef0123456789abcdef"
VGA_BASE = 0xE0000000
FB_BYTES = 64 * 64 * 4
VIRTIO_BAR1 = 0xF0000000
VIRTIO_BAR4 = 0xF1000000
PRELAUNCH_TRACE = (
    "memory_region_ops_write cpu -1 mr 0000000000000001 addr 0xfee00000 value 0x0 size 4 name 'apic-msi'\n"
    "virtio_set_status vdev 0000000000001234 val 0\n"
    "virtio_gpu_features virgl 0\n"
)


def qmp_device(slot, vendor, device, pci_class, qdev_id, regions=None):
    value = {
        "slot": slot,
        "function": 0,
        "class_info": {"class": pci_class, "desc": "Display controller" if pci_class == 3 else "Bridge"},
        "id": {"vendor": vendor, "device": device},
        "qdev_id": qdev_id,
        "regions": regions or [],
    }
    return value


def region(index, address, size, kind="memory", prefetch=False, wide=False):
    return {"bar": index, "address": address, "size": size, "type": kind, "prefetch": prefetch, "mem_type_64": wide}


def fixture():
    initial_pci = [
        {
            "bus": 0,
            "devices": [
                qmp_device(0, 0x8086, 0x29C0, 6, "pcie-root"),
                qmp_device(2, 0x1234, 0x1111, 3, "seyrix-standard-vga", [region(0, -1, 16 * 1024 * 1024, prefetch=True)]),
                qmp_device(3, 0x1AF4, 0x1050, 3, "seyrix-virtio-gpu", [
                    region(1, -1, 0x1000), region(4, -1, 0x4000, prefetch=True, wide=True),
                ]),
            ],
        }
    ]
    live_pci = copy.deepcopy(initial_pci)
    live_pci[0]["devices"][1]["regions"][0]["address"] = VGA_BASE
    live_pci[0]["devices"][2]["regions"][0]["address"] = VIRTIO_BAR1
    live_pci[0]["devices"][2]["regions"][1]["address"] = VIRTIO_BAR4
    virtio_path = "/machine/peripheral/seyrix-virtio-gpu/virtio-backend"

    def status_snapshot():
        return {
            "name": "virtio-gpu", "started": False, "vhost-started": False,
            "num-vqs": 2,
            "guest-features": {"dev-features": [], "transports": []},
            "status": {"statuses": []},
        }

    def queues_snapshot():
        return [
            {"queue-index": 0, "vring-desc": 0, "vring-avail": 0, "vring-used": 0, "inuse": 0, "vring-num": 64},
            {"queue-index": 1, "vring-desc": 0, "vring-avail": 0, "vring-used": 0, "inuse": 0, "vring-num": 16},
        ]

    qmp_initial = {
        "query-version": {"qemu": {"major": 11, "minor": 0, "micro": 50}, "package": PINNED_QEMU_PACKAGE},
        "query-status": {"status": "prelaunch", "running": False},
        "query-pci": initial_pci,
        "query-virtio": [{"name": "virtio-gpu", "path": virtio_path}],
        "query-virtio-status": status_snapshot(),
        "query-virtio-queues": queues_snapshot(),
        "run_id": RUN_ID,
    }
    qmp_live = {
        "query-version": copy.deepcopy(qmp_initial["query-version"]),
        "query-status": {"status": "running", "running": True},
        "query-pci": live_pci,
        "query-virtio": copy.deepcopy(qmp_initial["query-virtio"]),
        "query-virtio-status": status_snapshot(),
        "query-virtio-queues": queues_snapshot(),
        "runtime-samples": [{
            "run_id": RUN_ID,
            "query-virtio": [{"name": "virtio-gpu", "path": virtio_path}],
            "query-virtio-status": status_snapshot(),
            "query-virtio-queues": queues_snapshot(),
            "elapsed_ms": 25,
        }],
        "run_id": RUN_ID,
    }
    qmp_final = copy.deepcopy(qmp_live)
    qmp_final["query-status"] = {"status": "paused", "running": False}
    qmp_final["stop-result"] = {}
    normalized = {
        "initial": normalize_qmp_pci(qmp_initial["query-pci"]),
        "live": normalize_qmp_pci(qmp_live["query-pci"]),
        "final": normalize_qmp_pci(qmp_final["query-pci"]),
    }
    devices = [
        {"bdf": "0000:00:00.0", "vendor": 0x8086, "device": 0x29C0, "class": 6, "subclass": 0, "prog_if": 0, "header_type": 0, "bar_count": 6},
        {"bdf": "0000:00:02.0", "vendor": 0x1234, "device": 0x1111, "class": 3, "subclass": 0, "prog_if": 0, "header_type": 0, "bar_count": 6},
        {"bdf": "0000:00:03.0", "vendor": 0x1AF4, "device": 0x1050, "class": 3, "subclass": 0, "prog_if": 0, "header_type": 0, "bar_count": 6},
    ]
    bars = []
    for device in devices:
        for index in range(6):
            regions = [region for pci_device in live_pci[0]["devices"] if pci_device["qdev_id"] == {
                "0000:00:02.0": "seyrix-standard-vga", "0000:00:03.0": "seyrix-virtio-gpu"
            }.get(device["bdf"]) for region in pci_device.get("regions", [])] if device["bdf"] in {"0000:00:02.0", "0000:00:03.0"} else []
            qmp_region = next((item for item in regions if item["bar"] == index), None)
            assigned_base = qmp_region["address"] if qmp_region else 0
            bars.append(
                {
                    "bdf": device["bdf"], "index": index, "base": assigned_base,
                    "assigned": assigned_base > 0, "io": False, "wide": False,
                    "prefetchable": bool(qmp_region and qmp_region.get("prefetch", False)),
                    "upper_half": False, "size_known": False, "size": 0,
                }
            )
            if qmp_region and qmp_region.get("mem_type_64", False):
                bars[-1]["wide"] = True
    guest = {
        "run_id": RUN_ID,
        "firmware": "BIOS",
        "framebuffer": {
            "physical": VGA_BASE, "bytes": FB_BYTES, "width": 64, "height": 64,
            "pitch": 256, "bpp": 32, "selected_index": 0, "framebuffer_count": 1,
        },
        "devices": devices,
        "bars": bars,
        "end": {
            "guest_device_count": 3, "pci_config_write_attempts": 0,
            "active_bar_probe_attempts": 0, "result": "OK",
        },
    }
    launch = {
        "schema": SCHEMA, "run_id": RUN_ID, "firmware_mode": "BIOS",
        "machine": "pc-q35-9.2",
        "qemu_binary": {"sha256": PINNED_QEMU_SHA256},
        "qemu_version": {"version": PINNED_QEMU_VERSION, "package": PINNED_QEMU_PACKAGE},
        "acceleration": "tcg,thread=single", "automatic_devices_disabled": True,
        "passthrough": False, "host_gpu_acceleration": False,
        "diagnostic_iso": {"sha256": CALLBACK_ATTRIBUTION_PROOF["shared_inputs"]["diagnostic_iso_sha256"]},
        "firmware": {
            "bios": {"sha256": CALLBACK_ATTRIBUTION_PROOF["shared_inputs"]["bios_sha256"]},
            "standard_vga_option_rom": {
                "sha256": CALLBACK_ATTRIBUTION_PROOF["shared_inputs"]["standard_vga_option_rom_sha256"]
            },
        },
        "callback_attribution_proof": copy.deepcopy(CALLBACK_ATTRIBUTION_PROOF),
        "argv": [
            "qemu-system-x86_64", "-machine", "pc-q35-9.2", "-accel", "tcg,thread=single",
            "-no-user-config", "-nodefaults", "-display", "none", "-vga", "none", "-S",
            "-device", "VGA,id=seyrix-standard-vga,bus=pcie.0,addr=2.0",
            "-device", "virtio-gpu-pci,id=seyrix-virtio-gpu,bus=pcie.0,addr=3.0,disable-legacy=on",
        ],
        "trace_events": sorted(REQUIRED_TRACE_EVENTS | {"virtio_gpu_features", "virtio_gpu_cmd_set_scanout"}),
        "trace_event_count": len(REQUIRED_TRACE_EVENTS | {"virtio_gpu_features", "virtio_gpu_cmd_set_scanout"}),
        "uefi_assessment": {"status": "BLOCKED", "blocking_evidence": "EDK2 OvmfPkgX64 includes VirtioGpuDxe."},
    }
    serialized_qmp = (json.dumps(qmp_initial, indent=2, sort_keys=True) + "\n").encode("utf-8")
    launch["pre_vcpu_evidence"] = {
        "run_id": RUN_ID, "stage": "pre-vcpu-before-cont",
        "qmp_initial_sha256": hashlib.sha256(serialized_qmp).hexdigest(),
        "trace_sha256": hashlib.sha256(PRELAUNCH_TRACE.encode("utf-8")).hexdigest(),
    }
    marker = {
        "read_only_framebuffer_ownership_diagnostic": True,
        "pci_config_writes_hard_disabled": True,
        "active_bar_sizing_compiled_out": True,
        "framebuffer_aperture_mapping_and_painting_disabled": True,
        "contains_virtio_gpu_driver": False,
        "contains_dma_driver": False,
        "contains_storage_drivers": False,
        "source_allowlist": ["kernel/core/framebuffer_ownership.c", "kernel/core/framebuffer_ownership_support.c"],
        "linked_symbol_audit": {"status": "PASS"},
    }
    return launch, qmp_initial, qmp_live, normalized, guest, marker, qmp_final


def assert_rejected(testcase, data, expected_fragment=None):
    with testcase.assertRaises(VerificationError) as raised:
        verify_observations(**data)
    if expected_fragment:
        testcase.assertIn(expected_fragment, str(raised.exception))


def append_trace_event(args, event):
    args["trace_text"] += event + "\n"
    args["full_trace_text"] += event + "\n"


def replace_trace(args, lines):
    trace = "\n".join(lines) + "\n"
    args["trace_text"] = trace
    args["full_trace_text"] = trace


def data_args(values):
    launch, qmp_initial, qmp_live, normalized, guest, marker, qmp_final = values
    return {
        "expected_run_id": RUN_ID,
        "launch": launch,
        "qmp_initial": qmp_initial,
        "qmp_live": qmp_live,
        "qmp_final": qmp_final,
        "qmp_normalized": normalized,
        "guest": guest,
        "prelaunch_trace_text": PRELAUNCH_TRACE,
        "trace_text": safe_trace_text(),
        "full_trace_text": safe_trace_text(),
        "trace_event_names": sorted(REQUIRED_TRACE_EVENTS | {"virtio_gpu_features", "virtio_gpu_cmd_set_scanout"}),
        "build_marker": marker,
        "kernel_map_text": "kernel map: no forbidden driver symbols\n",
    }


def safe_trace_text():
    return PRELAUNCH_TRACE + "\n".join([
        "virtio_set_status vdev 0000000000001234 val 0",
        "pci_cfg_read virtio-gpu-pci 00:03.0 @0x4 -> 0x0",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x14 <- 0xffffffff",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x14 <- 0xf0000000",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x20 <- 0xffffffff",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x20 <- 0xc",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x20 <- 0xf1000000",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x24 <- 0x0",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x30 <- 0xfffff800",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x30 <- 0x0",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x3c <- 0xb",
        "pci_update_mappings_add VGA 00:02.0 0,0xe0000000+0x1000000",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x4 <- 0x103",
        "pci_update_mappings_add virtio-gpu-pci 00:03.0 1,0xf0000000+0x1000",
        "pci_update_mappings_add virtio-gpu-pci 00:03.0 4,0xf1000000+0x4000",
        "virtio_set_status vdev 0000000000001234 val 0",
        "pci_cfg_read virtio-gpu-pci 00:03.0 @0x4 -> 0x100103",
        "virtio_set_status vdev 0000000000001234 val 0",
    ]) + "\n"


def guest_serial(guest):
    lines = [f"SEYRIX_OWNERSHIP_BEGIN run_id={guest['run_id']} firmware={guest['firmware']}"]
    fb = guest["framebuffer"]
    lines.append(
        "SEYRIX_OWNERSHIP_FB run_id={run_id} physical=0x{physical:016x} bytes=0x{bytes:016x} "
        "width=0x{width:08x} height=0x{height:08x} pitch=0x{pitch:08x} bpp=0x{bpp:04x} "
        "selected_index=0x{selected_index:04x} framebuffer_count=0x{framebuffer_count:04x}".format(run_id=guest["run_id"], **fb)
    )
    for device in guest["devices"]:
        lines.append(
            "SEYRIX_OWNERSHIP_PCI run_id={run_id} bdf={bdf} vendor=0x{vendor:04x} device=0x{device:04x} "
            "class=0x{class:02x} subclass=0x{subclass:02x} prog_if=0x{prog_if:02x} header_type=0x{header_type:02x} "
            "class_code=0 bar_count={bar_count}".format(run_id=guest["run_id"], **device)
        )
    for bar in guest["bars"]:
        lines.append(
            "SEYRIX_OWNERSHIP_BAR run_id={run_id} bdf={bdf} index={index} base=0x{base:016x} assigned={assigned} "
            "io={io} wide={wide} prefetchable={prefetchable} upper_half={upper_half} size_known={size_known} size=0x{size:016x}".format(
                run_id=guest["run_id"], **{key: int(value) if isinstance(value, bool) else value for key, value in bar.items()}
            )
        )
    end = guest["end"]
    lines.append(
        f"SEYRIX_OWNERSHIP_END run_id={guest['run_id']} guest_device_count={end['guest_device_count']} "
        f"pci_config_write_attempts={end['pci_config_write_attempts']} active_bar_probe_attempts={end['active_bar_probe_attempts']} result={end['result']}"
    )
    return "\n".join(lines) + "\n"


def create_bundle(path):
    path.mkdir()
    values = fixture()
    args = data_args(values)
    result = verify_observations(**args)
    launch, qmp_initial, qmp_live, normalized, guest, marker, qmp_final = values
    content = {
        "launch.json": launch,
        "qmp-initial.json": qmp_initial,
        "qmp-live.json": qmp_live,
        "qmp-final.json": qmp_final,
        "qmp-normalized.json": normalized,
        "guest-observations.json": guest,
        "build-marker.json": marker,
    }
    for name, value in content.items():
        write_json(path / name, value)
    (path / "guest-serial.log").write_text(guest_serial(guest), encoding="utf-8")
    (path / "qemu.log").write_text("", encoding="utf-8")
    (path / "qemu-trace.log").write_text(args["trace_text"], encoding="utf-8")
    (path / "qemu-trace-diagnostic.log").write_text(args["trace_text"], encoding="utf-8")
    (path / "qemu-trace-prelaunch.log").write_bytes(args["prelaunch_trace_text"].encode("utf-8"))
    (path / "virtio-gpu-trace-events.txt").write_text("\n".join(args["trace_event_names"]) + "\n", encoding="ascii")
    (path / "kernel.map").write_text("kernel map: no forbidden driver symbols\n", encoding="utf-8")
    write_json(path / "verification.json", {"schema": SCHEMA, **result})
    hashes = {name: hashlib.sha256((path / name).read_bytes()).hexdigest() for name in sorted(REQUIRED_EVIDENCE)}
    now = timestamp()
    write_json(
        path / "manifest.json",
        {
            "schema": SCHEMA, "run_id": RUN_ID, "status": "PASS", "created_utc": now,
            "completed_utc": now, "evidence_files": hashes,
            "verification_sha256": hashlib.sha256((path / "verification.json").read_bytes()).hexdigest(),
            "qemu_binary_sha256": PINNED_QEMU_SHA256, "bios_sha256": "2" * 64, "vga_option_rom_sha256": "3" * 64,
        },
    )


class OwnershipVerifierTests(unittest.TestCase):
    def test_valid_observations_pass(self):
        result = verify_observations(**data_args(fixture()))
        self.assertEqual(result["status"], "PASS")
        self.assertGreater(result["pci_config_writes_observed_in_qemu_trace"], 0)
        self.assertEqual(result["diagnostic_kernel_pci_config_write_attempts"], 0)
        self.assertEqual(len(result["postrelease_status_callbacks_attributed"]), 3)

    def test_vmstate_running_noop_is_attributed_and_permitted(self):
        result = verify_observations(**data_args(fixture()))
        callback = result["postrelease_status_callbacks_attributed"][0]
        self.assertEqual(callback["ordinal"], 2)
        self.assertEqual(callback["source"], "virtio-vmstate-change-stopped")
        self.assertEqual(callback["stage"], "qmp-cont-to-running-before-vcpu")

    def test_pci_command_clear_noop_is_attributed_and_permitted(self):
        result = verify_observations(**data_args(fixture()))
        callback = result["postrelease_status_callbacks_attributed"][1]
        self.assertEqual(callback["ordinal"], 3)
        self.assertEqual(callback["source"], "virtio-pci-command-master-clear-driver-ok")
        self.assertEqual(callback["stage"], "firmware-pci-command-write")

    def test_qmp_stop_noop_is_attributed_and_permitted(self):
        result = verify_observations(**data_args(fixture()))
        callback = result["postrelease_status_callbacks_attributed"][2]
        self.assertEqual(callback["ordinal"], 4)
        self.assertEqual(callback["source"], "virtio-vmstate-change-stopped")
        self.assertEqual(callback["stage"], "diagnostic-qmp-stop-after-guest-completion")

    def test_wrong_framebuffer_owner_rejected(self):
        values = fixture()
        values[4]["framebuffer"]["physical"] += 0x1000
        assert_rejected(self, data_args(values), "does not begin at Standard VGA BAR0")

    def test_framebuffer_moved_within_aperture_rejected(self):
        values = fixture()
        values[4]["framebuffer"]["physical"] += 0x1000
        assert_rejected(self, data_args(values), "does not begin at Standard VGA BAR0")

    def test_overlapping_bars_rejected(self):
        values = fixture()
        values[2]["query-pci"][0]["devices"][2]["regions"][0]["address"] = VGA_BASE + 0x1000
        values[3]["live"] = normalize_qmp_pci(values[2]["query-pci"])
        assert_rejected(self, data_args(values), "overlapping PCI BAR extents")

    def test_duplicate_devices_rejected(self):
        values = fixture()
        values[2]["query-pci"][0]["devices"].append(copy.deepcopy(values[2]["query-pci"][0]["devices"][1]))
        values[3]["live"] = normalize_qmp_pci(values[2]["query-pci"])
        assert_rejected(self, data_args(values), "duplicate QMP PCI BDF")

    def test_missing_resource_size_rejected(self):
        values = fixture()
        values[2]["query-pci"][0]["devices"][1]["regions"][0]["size"] = 0
        values[3]["live"] = normalize_qmp_pci(values[2]["query-pci"])
        assert_rejected(self, data_args(values), "missing or invalid QMP resource size")

    def test_mismatched_bdf_rejected(self):
        values = fixture()
        values[4]["devices"][1]["bdf"] = "0000:00:04.0"
        assert_rejected(self, data_args(values), "guest PCI BDF inventory does not match")

    def test_unexpected_firmware_behavior_rejected(self):
        values = fixture()
        values[4]["firmware"] = "UEFI"
        assert_rejected(self, data_args(values), "guest reported unexpected firmware behavior")

    def test_altered_topology_rejected(self):
        values = fixture()
        values[2]["query-pci"][0]["devices"][2]["slot"] = 4
        values[3]["live"] = normalize_qmp_pci(values[2]["query-pci"])
        assert_rejected(self, data_args(values), "identities, BDFs, or bridge paths changed")

    def test_guest_pci_write_attempt_and_bar_probe_rejected(self):
        values = fixture()
        values[4]["end"]["pci_config_write_attempts"] = 1
        assert_rejected(self, data_args(values), "attempted a PCI configuration write")
        values = fixture()
        values[4]["end"]["active_bar_probe_attempts"] = 1
        assert_rejected(self, data_args(values), "attempted active BAR sizing")

    def test_pre_vcpu_init_feature_callback_signature_allowed(self):
        args = data_args(fixture())
        self.assertIn("virtio_gpu_features virgl 0", args["prelaunch_trace_text"])
        result = verify_observations(**args)
        self.assertEqual(result["status"], "PASS")

    def test_postrelease_feature_callback_rejected_even_when_zero(self):
        values = fixture()
        args = data_args(values)
        append_trace_event(args, "virtio_gpu_features virgl 0")
        assert_rejected(self, args, "post-release VirtIO-GPU trace activity")

    def test_postrelease_status_reset_rejected(self):
        args = data_args(fixture())
        append_trace_event(args, "virtio_set_status vdev 0000000000001234 val 0")
        assert_rejected(self, args, "generic VirtIO status callback count")

    def test_missing_attributed_callback_rejected(self):
        args = data_args(fixture())
        lines = args["full_trace_text"].splitlines()
        callback_indexes = [i for i, line in enumerate(lines) if line.startswith("virtio_set_status ")]
        del lines[callback_indexes[2]]
        replace_trace(args, lines)
        assert_rejected(self, args, "generic VirtIO status callback count")

    def test_duplicate_attributed_callback_rejected(self):
        args = data_args(fixture())
        append_trace_event(args, "virtio_set_status vdev 0000000000001234 val 0")
        assert_rejected(self, args, "generic VirtIO status callback count")

    def test_nonzero_attributed_status_callback_rejected(self):
        args = data_args(fixture())
        args["trace_text"] = args["trace_text"].replace(
            "virtio_set_status vdev 0000000000001234 val 0",
            "virtio_set_status vdev 0000000000001234 val 1",
            1,
        )
        args["full_trace_text"] = args["trace_text"]
        assert_rejected(self, args, "changed status from the attributed zero state")

    def test_startup_callback_order_mutation_rejected(self):
        args = data_args(fixture())
        lines = args["full_trace_text"].splitlines()
        callback_indexes = [i for i, line in enumerate(lines) if line.startswith("virtio_set_status ")]
        command_read_index = lines.index("pci_cfg_read virtio-gpu-pci 00:03.0 @0x4 -> 0x0")
        lines[callback_indexes[1]], lines[command_read_index] = lines[command_read_index], lines[callback_indexes[1]]
        replace_trace(args, lines)
        assert_rejected(self, args, "startup no-op callback is not immediately")

    def test_command_callback_order_mutation_rejected(self):
        args = data_args(fixture())
        lines = args["full_trace_text"].splitlines()
        callback_indexes = [i for i, line in enumerate(lines) if line.startswith("virtio_set_status ")]
        mapping_index = lines.index("pci_update_mappings_add virtio-gpu-pci 00:03.0 1,0xf0000000+0x1000")
        lines[callback_indexes[2]], lines[mapping_index] = lines[mapping_index], lines[callback_indexes[2]]
        replace_trace(args, lines)
        assert_rejected(self, args, "does not follow the exact assigned VirtIO-GPU BAR mappings")

    def test_stop_callback_order_mutation_rejected(self):
        args = data_args(fixture())
        lines = args["full_trace_text"].splitlines()
        callback_index = max(i for i, line in enumerate(lines) if line.startswith("virtio_set_status "))
        command_read_index = lines.index("pci_cfg_read virtio-gpu-pci 00:03.0 @0x4 -> 0x100103")
        lines[callback_index], lines[command_read_index] = lines[command_read_index], lines[callback_index]
        replace_trace(args, lines)
        assert_rejected(self, args, "final no-op callback is not present")

    def test_command_write_value_mutation_rejected(self):
        args = data_args(fixture())
        args["trace_text"] = args["trace_text"].replace(
            "pci_cfg_write virtio-gpu-pci 00:03.0 @0x4 <- 0x103",
            "pci_cfg_write virtio-gpu-pci 00:03.0 @0x4 <- 0x107",
        )
        args["full_trace_text"] = args["trace_text"]
        assert_rejected(self, args, "Bus Master Enable")

    def test_command_prestate_mutation_rejected(self):
        args = data_args(fixture())
        args["trace_text"] = args["trace_text"].replace(
            "pci_cfg_read virtio-gpu-pci 00:03.0 @0x4 -> 0x0",
            "pci_cfg_read virtio-gpu-pci 00:03.0 @0x4 -> 0x100",
        )
        args["full_trace_text"] = args["trace_text"]
        assert_rejected(self, args, "preceded by the expected 0x0000 state")

    def test_final_command_state_mutation_rejected(self):
        args = data_args(fixture())
        args["trace_text"] = args["trace_text"].replace(
            "pci_cfg_read virtio-gpu-pci 00:03.0 @0x4 -> 0x100103",
            "pci_cfg_read virtio-gpu-pci 00:03.0 @0x4 -> 0x100107",
        )
        args["full_trace_text"] = args["trace_text"]
        assert_rejected(self, args, "Bus Master Enable")

    def test_duplicate_command_write_rejected(self):
        args = data_args(fixture())
        append_trace_event(args, "pci_cfg_write virtio-gpu-pci 00:03.0 @0x4 <- 0x103")
        assert_rejected(self, args, "exactly one VirtIO-GPU PCI Command-register write")

    def test_stop_state_mutation_rejected(self):
        values = fixture()
        values[6]["stop-result"] = {"running": True}
        assert_rejected(self, data_args(values), "successful QMP stop command")

    def test_callback_source_assumptions_are_pinned(self):
        mutations = (
            ("independent_attribution_run", "source_commit", "0" * 40),
            ("independent_attribution_run", "source_patch_sha256", "0" * 64),
            ("independent_attribution_run", "instrumented_qemu_sha256", "0" * 64),
            ("independent_attribution_run", "trace_sha256", "0" * 64),
            ("original_binary_run", "trace_sha256", "0" * 64),
        )
        for section, field, value in mutations:
            with self.subTest(section=section, field=field):
                values = fixture()
                values[0]["callback_attribution_proof"][section][field] = value
                assert_rejected(self, data_args(values), "source assumptions differ")

    def test_callback_expected_device_state_is_pinned(self):
        values = fixture()
        values[0]["callback_attribution_proof"]["status_callbacks"][2]["disabled"] = False
        assert_rejected(self, data_args(values), "source assumptions differ")

    def test_callback_shared_firmware_assumption_is_pinned(self):
        values = fixture()
        values[0]["firmware"]["bios"]["sha256"] = "0" * 64
        assert_rejected(self, data_args(values), "BIOS image differs from the independent callback-attribution run")

    def test_virtio_status_register_mmio_write_rejected(self):
        args = data_args(fixture())
        append_trace_event(
            args,
            "memory_region_ops_write cpu 0 mr 0x1 addr 0xf0000070 value 0x0 size 1 name 'virtio-pci-common'",
        )
        assert_rejected(self, args, "VirtIO-GPU BAR1 MMIO write observed")

    def test_nonempty_guest_features_rejected(self):
        values = fixture()
        values[2]["query-virtio-status"]["guest-features"]["dev-features"] = ["VIRTIO_GPU_F_EDID"]
        assert_rejected(self, data_args(values), "live QMP guest features are non-empty")

    def test_nonempty_device_status_rejected(self):
        values = fixture()
        values[2]["query-virtio-status"]["status"]["statuses"] = ["DRIVER_OK"]
        assert_rejected(self, data_args(values), "live QMP VirtIO device status is non-empty")

    def test_configured_queue_rejected(self):
        values = fixture()
        values[2]["query-virtio-queues"][0]["vring-desc"] = 0x1000
        assert_rejected(self, data_args(values), "live QMP queue 0 has configured vring-desc")

    def test_bus_master_enable_rejected(self):
        args = data_args(fixture())
        append_trace_event(args, "pci_cfg_write virtio-gpu-pci 00:03.0 @0x4 <- 0x107")
        assert_rejected(self, args, "Bus Master Enable")

    def test_queue_notification_rejected(self):
        args = data_args(fixture())
        append_trace_event(args, "virtio_queue_notify vdev 0 n 0 vq 0")
        assert_rejected(self, args, "queue notification is forbidden")

    def test_gpu_command_rejected(self):
        args = data_args(fixture())
        append_trace_event(args, "virtio_gpu_cmd_set_scanout resource 1")
        assert_rejected(self, args, "post-release VirtIO-GPU trace activity")

    def test_virtio_gpu_mmio_write_rejected(self):
        args = data_args(fixture())
        append_trace_event(
            args,
            "memory_region_ops_write cpu 0 mr 0x1 addr 0xf0000000 value 0x1 size 4 name 'virtio-pci-common'",
        )
        assert_rejected(self, args, "VirtIO-GPU BAR1 MMIO write observed")

    def test_trace_coverage_missing_rejected(self):
        args = data_args(fixture())
        args["trace_event_names"].remove("memory_region_ops_write")
        assert_rejected(self, args, "trace event coverage is incomplete")

    def test_prelaunch_signature_missing_rejected(self):
        args = data_args(fixture())
        args["prelaunch_trace_text"] = ""
        assert_rejected(self, args, "pre-vCPU trace evidence")

    def test_moved_vga_mapping_rejected(self):
        args = data_args(fixture())
        args["trace_text"] = args["trace_text"].replace(
            "pci_update_mappings_add VGA 00:02.0 0,0xe0000000+0x1000000",
            "pci_update_mappings_add VGA 00:02.0 0,0xe0001000+0x1000000",
        )
        args["full_trace_text"] = args["trace_text"]
        assert_rejected(self, args, "Standard VGA BAR0 mapping moved")

    def test_prelaunch_qmp_trace_binding_mismatch_rejected(self):
        args = data_args(fixture())
        args["prelaunch_trace_text"] += "unexpected\n"
        assert_rejected(self, args, "pre-vCPU allowance is not bound")

    def test_prelaunch_trace_signature_digest_must_match_raw_evidence(self):
        with tempfile.TemporaryDirectory() as directory:
            bundle = Path(directory) / "bundle"
            create_bundle(bundle)
            launch = json.loads((bundle / "launch.json").read_text(encoding="utf-8"))
            launch["pre_vcpu_evidence"]["trace_sha256"] = "0" * 64
            write_json(bundle / "launch.json", launch)
            manifest = json.loads((bundle / "manifest.json").read_text(encoding="utf-8"))
            manifest["evidence_files"]["launch.json"] = hashlib.sha256(
                (bundle / "launch.json").read_bytes()
            ).hexdigest()
            write_json(bundle / "manifest.json", manifest)
            with self.assertRaisesRegex(VerificationError, "raw evidence hash"):
                verify_bundle(bundle, RUN_ID)

    def test_qmp_run_id_mismatch_rejected(self):
        values = fixture()
        values[1]["run_id"] = "fedcba9876543210fedcba9876543210"
        assert_rejected(self, data_args(values), "prelaunch QMP run id")

    def test_altered_qemu_build_rejected(self):
        values = fixture()
        values[0]["qemu_binary"]["sha256"] = "0" * 64
        assert_rejected(self, data_args(values), "QEMU binary hash differs")

    def test_missing_live_qmp_virtio_evidence_rejected(self):
        values = fixture()
        del values[2]["query-virtio-queues"]
        assert_rejected(self, data_args(values), "QMP queue status evidence is incomplete")

    def test_unexpected_extra_virtio_device_rejected(self):
        values = fixture()
        values[2]["query-virtio"].append({"name": "virtio-net", "path": "/machine/peripheral/extra-virtio"})
        assert_rejected(self, data_args(values), "live QMP snapshot contains unexpected VirtIO devices")

    def test_replayed_bundle_rejected_by_fresh_run_id(self):
        with tempfile.TemporaryDirectory() as directory:
            bundle = Path(directory) / "bundle"
            create_bundle(bundle)
            with self.assertRaises(VerificationError):
                verify_bundle(bundle, "fedcba9876543210fedcba9876543210")

    def test_stale_bundle_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            bundle = Path(directory) / "bundle"
            create_bundle(bundle)
            manifest = json.loads((bundle / "manifest.json").read_text(encoding="utf-8"))
            manifest["completed_utc"] = timestamp(utc_now() - timedelta(hours=25))
            write_json(bundle / "manifest.json", manifest)
            with self.assertRaisesRegex(VerificationError, "stale"):
                verify_bundle(bundle, RUN_ID)

    def test_incomplete_bundle_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            bundle = Path(directory) / "bundle"
            create_bundle(bundle)
            (bundle / "qemu-trace.log").unlink()
            with self.assertRaisesRegex(VerificationError, "missing or ambiguous files"):
                verify_bundle(bundle, RUN_ID)

    def test_missing_prelaunch_trace_file_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            bundle = Path(directory) / "bundle"
            create_bundle(bundle)
            (bundle / "qemu-trace-prelaunch.log").unlink()
            with self.assertRaisesRegex(VerificationError, "missing or ambiguous files"):
                verify_bundle(bundle, RUN_ID)

    def test_altered_qmp_topology_evidence_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            bundle = Path(directory) / "bundle"
            create_bundle(bundle)
            with (bundle / "qmp-live.json").open("a", encoding="utf-8") as stream:
                stream.write(" ")
            with self.assertRaisesRegex(VerificationError, "altered"):
                verify_bundle(bundle, RUN_ID)

    def test_ambiguous_extra_evidence_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            bundle = Path(directory) / "bundle"
            create_bundle(bundle)
            (bundle / "other.log").write_text("unexpected", encoding="utf-8")
            with self.assertRaisesRegex(VerificationError, "ambiguous files"):
                verify_bundle(bundle, RUN_ID)


if __name__ == "__main__":
    unittest.main(verbosity=2)
