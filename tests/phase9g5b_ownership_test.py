import copy
import hashlib
import json
import tempfile
import unittest
from datetime import timedelta
from pathlib import Path

from phase9g5b_ownership import (
    REQUIRED_EVIDENCE,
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
    raw_pci = [
        {
            "bus": 0,
            "devices": [
                qmp_device(0, 0x8086, 0x29C0, 6, "pcie-root"),
                qmp_device(2, 0x1234, 0x1111, 3, "seyrix-standard-vga", [region(0, VGA_BASE, 16 * 1024 * 1024)]),
                qmp_device(3, 0x1AF4, 0x1050, 3, "seyrix-virtio-gpu", [region(0, 0xF0000000, 0x4000)]),
            ],
        }
    ]
    qmp_initial = {
        "query-version": {"qemu": {"major": 11, "minor": 0, "micro": 50}},
        "query-status": {"status": "paused", "running": False},
        "query-pci": copy.deepcopy(raw_pci),
    }
    qmp_live = {
        "query-version": copy.deepcopy(qmp_initial["query-version"]),
        "query-status": {"status": "running", "running": True},
        "query-pci": copy.deepcopy(raw_pci),
    }
    normalized = {"initial": normalize_qmp_pci(qmp_initial["query-pci"]), "live": normalize_qmp_pci(qmp_live["query-pci"])}
    devices = [
        {"bdf": "0000:00:00.0", "vendor": 0x8086, "device": 0x29C0, "class": 6, "subclass": 0, "prog_if": 0, "header_type": 0, "bar_count": 6},
        {"bdf": "0000:00:02.0", "vendor": 0x1234, "device": 0x1111, "class": 3, "subclass": 0, "prog_if": 0, "header_type": 0, "bar_count": 6},
        {"bdf": "0000:00:03.0", "vendor": 0x1AF4, "device": 0x1050, "class": 3, "subclass": 0, "prog_if": 0, "header_type": 0, "bar_count": 6},
    ]
    bars = []
    for device in devices:
        for index in range(6):
            assigned_base = VGA_BASE if device["bdf"] == "0000:00:02.0" and index == 0 else (
                0xF0000000 if device["bdf"] == "0000:00:03.0" and index == 0 else 0
            )
            bars.append(
                {
                    "bdf": device["bdf"], "index": index, "base": assigned_base,
                    "assigned": assigned_base > 0, "io": False, "wide": False,
                    "prefetchable": False, "upper_half": False, "size_known": False, "size": 0,
                }
            )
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
        "schema": 1, "run_id": RUN_ID, "firmware_mode": "BIOS",
        "acceleration": "tcg,thread=single", "automatic_devices_disabled": True,
        "passthrough": False, "host_gpu_acceleration": False,
        "argv": [
            "qemu-system-x86_64", "-machine", "pc-q35-9.2", "-accel", "tcg,thread=single",
            "-no-user-config", "-nodefaults", "-display", "none", "-vga", "none", "-S",
            "-device", "VGA,id=seyrix-standard-vga,bus=pcie.0,addr=2.0",
            "-device", "virtio-gpu-pci,id=seyrix-virtio-gpu,bus=pcie.0,addr=3.0,disable-legacy=on",
        ],
        "uefi_assessment": {"status": "BLOCKED", "blocking_evidence": "EDK2 OvmfPkgX64 includes VirtioGpuDxe."},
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
    return launch, qmp_initial, qmp_live, normalized, guest, marker


def assert_rejected(testcase, data, expected_fragment=None):
    with testcase.assertRaises(VerificationError) as raised:
        verify_observations(**data)
    if expected_fragment:
        testcase.assertIn(expected_fragment, str(raised.exception))


def data_args(values):
    launch, qmp_initial, qmp_live, normalized, guest, marker = values
    return {
        "expected_run_id": RUN_ID,
        "launch": launch,
        "qmp_initial": qmp_initial,
        "qmp_live": qmp_live,
        "qmp_normalized": normalized,
        "guest": guest,
        "trace_text": "",
        "build_marker": marker,
        "kernel_map_text": "kernel map: no forbidden driver symbols\n",
    }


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
    launch, qmp_initial, qmp_live, normalized, guest, marker = values
    content = {
        "launch.json": launch,
        "qmp-initial.json": qmp_initial,
        "qmp-live.json": qmp_live,
        "qmp-normalized.json": normalized,
        "guest-observations.json": guest,
        "build-marker.json": marker,
    }
    for name, value in content.items():
        write_json(path / name, value)
    (path / "guest-serial.log").write_text(guest_serial(guest), encoding="utf-8")
    (path / "qemu.log").write_text("", encoding="utf-8")
    (path / "qemu-trace.log").write_text("", encoding="utf-8")
    (path / "virtio-gpu-trace-events.txt").write_text("virtio_gpu_features\n", encoding="ascii")
    (path / "kernel.map").write_text("kernel map: no forbidden driver symbols\n", encoding="utf-8")
    write_json(path / "verification.json", {"schema": 1, **result})
    hashes = {name: hashlib.sha256((path / name).read_bytes()).hexdigest() for name in sorted(REQUIRED_EVIDENCE)}
    now = timestamp()
    write_json(
        path / "manifest.json",
        {
            "schema": 1, "run_id": RUN_ID, "status": "PASS", "created_utc": now,
            "completed_utc": now, "evidence_files": hashes,
            "verification_sha256": hashlib.sha256((path / "verification.json").read_bytes()).hexdigest(),
            "qemu_binary_sha256": "1" * 64, "bios_sha256": "2" * 64, "vga_option_rom_sha256": "3" * 64,
        },
    )


class OwnershipVerifierTests(unittest.TestCase):
    def test_valid_observations_pass(self):
        result = verify_observations(**data_args(fixture()))
        self.assertEqual(result["status"], "PASS")

    def test_wrong_framebuffer_owner_rejected(self):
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

    def test_virtio_gpu_feature_negotiation_rejected(self):
        values = fixture()
        args = data_args(values)
        args["trace_text"] = "virtio_gpu_features virgl 0\n"
        assert_rejected(self, args, "VirtIO-GPU feature negotiation")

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
