import copy
import hashlib
import unittest

import phase9g5b_ownership as phase9g5b
from phase9g5c_ownership import (
    FB,
    EXPECTED_FIRMWARE_GPU_WRITES,
    EXPECTED_FIRMWARE_VGA_WRITES,
    GPU_BAR1,
    GPU_BAR4,
    PROFILE_ID,
    SCHEMA,
    VGA_BASE,
    VGA_SIZE,
    VerificationError,
    parse_guest_observations,
    sha256_bytes,
    verify_observations,
    verify_prepermit_gate,
)


RUN_ID = "0123456789abcdef0123456789abcdef"
NONCE = "0x1234567890abcdef"
DIGEST = "a" * 64


def trace_fixture():
    return (
        "virtio_set_status vdev 0000000000001234 val 0\n"
        "virtio_gpu_features virgl 0\n"
    )


def mutate_profile_resources(values):
    launch, qmp_initial, qmp_live, normalized, guest, marker, qmp_final = values
    for snapshot in (qmp_live, qmp_final):
        pci = snapshot["query-pci"][0]["devices"]
        for device in pci:
            if device.get("qdev_id") == "seyrix-standard-vga":
                device["regions"] = [{"bar": 0, "address": VGA_BASE, "size": VGA_SIZE,
                                     "type": "memory", "prefetch": True, "mem_type_64": False}]
            elif device.get("qdev_id") == "seyrix-virtio-gpu":
                device["regions"] = [
                    {"bar": 1, "address": GPU_BAR1[0], "size": GPU_BAR1[1],
                     "type": "memory", "prefetch": False, "mem_type_64": False},
                    {"bar": 4, "address": GPU_BAR4[0], "size": GPU_BAR4[1],
                     "type": "memory", "prefetch": True, "mem_type_64": True},
                ]
    qmp_initial["query-version"]["package"] = phase9g5b.PINNED_QEMU_PACKAGE
    qmp_live["query-version"]["package"] = phase9g5b.PINNED_QEMU_PACKAGE
    qmp_final["query-version"]["package"] = phase9g5b.PINNED_QEMU_PACKAGE
    qmp_initial["run_id"] = RUN_ID
    qmp_live["run_id"] = RUN_ID
    qmp_final["run_id"] = RUN_ID
    qmp_live["query-status"] = {"status": "running", "running": True}
    qmp_final["query-status"] = {"status": "paused", "running": False}
    qmp_final["stop-result"] = {}
    qmp_live["runtime-samples"] = []
    for snapshot in (qmp_initial, qmp_live, qmp_final):
        for sample in snapshot.get("runtime-samples", []):
            sample["run_id"] = RUN_ID
    normalized.clear()
    normalized.update({
        "initial": phase9g5b.normalize_qmp_pci(qmp_initial["query-pci"]),
        "live": phase9g5b.normalize_qmp_pci(qmp_live["query-pci"]),
        "final": phase9g5b.normalize_qmp_pci(qmp_final["query-pci"]),
    })
    return values


def marker_line(prefix, values):
    return prefix + " " + " ".join(f"{key}={value}" for key, value in values.items())


def base_values(scenario="present-opt-in"):
    launch, qmp_initial, qmp_live, normalized, old_guest, old_marker, qmp_final = phase9g5b_test_fixture()
    values = mutate_profile_resources((launch, qmp_initial, qmp_live, normalized, old_guest, old_marker, qmp_final))
    launch, qmp_initial, qmp_live, normalized, _, _, qmp_final = values
    launch.update({
        "schema": SCHEMA,
        "run_id": RUN_ID,
        "created_utc": "2026-10-23T12:00:00Z",
        "scenario": scenario,
        "firmware_mode": "BIOS",
        "profile": PROFILE_ID,
        "qemu_binary": {"sha256": phase9g5b.PINNED_QEMU_SHA256},
        "qemu_version": {"version": phase9g5b.PINNED_QEMU_VERSION,
                         "package": phase9g5b.PINNED_QEMU_PACKAGE},
        "machine": phase9g5b.PINNED_MACHINE,
        "acceleration": "tcg,thread=single",
        "automatic_devices_disabled": True,
        "passthrough": False,
        "host_gpu_acceleration": False,
        "firmware": {
            "bios": {"sha256": phase9g5b.CALLBACK_ATTRIBUTION_PROOF["shared_inputs"]["bios_sha256"]},
            "standard_vga_option_rom": {"sha256": phase9g5b.CALLBACK_ATTRIBUTION_PROOF["shared_inputs"]["standard_vga_option_rom_sha256"]},
        },
        "production_iso": {"sha256": "1" * 64},
        "build_marker": {"sha256": "2" * 64},
        "kernel_map": {"sha256": "3" * 64},
        "callback_attribution_proof": copy.deepcopy(phase9g5b.CALLBACK_ATTRIBUTION_PROOF),
        "ownership_authorization": {
            "status": "BLOCKED_NO_AUTHENTICATED_GUEST_VERIFIER",
            "permit_sent": False,
            "guest_signature_verification": False,
            "normal_boot_release_sent": False,
            "channel": "capture-only",
        },
        "trace_events": sorted(phase9g5b.REQUIRED_TRACE_EVENTS | {"virtio_gpu_features"}),
        "trace_event_count": len(phase9g5b.REQUIRED_TRACE_EVENTS | {"virtio_gpu_features"}),
    })
    device_args = [
        "VGA,id=seyrix-standard-vga,bus=pcie.0,addr=2.0,romfile=vgabios-stdvga.bin",
    ]
    if scenario != "gpu-absent":
        device_args.append("virtio-gpu-pci,id=seyrix-virtio-gpu,bus=pcie.0,addr=3.0,disable-legacy=on")
    argv = ["qemu-system-x86_64", "-machine", phase9g5b.PINNED_MACHINE,
            "-accel", "tcg,thread=single", "-no-user-config", "-nodefaults",
            "-display", "none", "-vga", "none", "-S"]
    for device in device_args:
        argv += ["-device", device]
    if scenario == "present-opt-in":
        argv += ["-fw_cfg", "name=opt/org.seyrix/virtio-gpu/enable,string=1",
                 "-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/run-id,string={RUN_ID}",
                 "-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/profile,string={PROFILE_ID}"]
    launch["argv"] = argv
    serial_port = 45671
    launch["serial_endpoint"] = {"host": "127.0.0.1", "port": serial_port,
                                  "server": "qemu", "client": "verifier"}
    launch["argv"] = [*argv, "-chardev",
                      f"socket,id=seyrix-serial,host=127.0.0.1,port={serial_port},server=on,wait=off",
                      "-serial", "chardev:seyrix-serial"]
    launch["pre_vcpu_evidence"] = {"run_id": RUN_ID, "stage": "pre-vcpu-before-cont"}
    qmp_initial["query-version"] = {"qemu": {"major": 11, "minor": 0, "micro": 50},
                                     "package": phase9g5b.PINNED_QEMU_PACKAGE}
    qmp_live["query-version"] = copy.deepcopy(qmp_initial["query-version"])
    qmp_final["query-version"] = copy.deepcopy(qmp_initial["query-version"])
    qmp_gate = copy.deepcopy(qmp_live)
    marker = {
        "production_virtio_gpu_linked": True,
        "activation_default_off": True,
        "secure_host_attestation_supported": False,
        "explicit_opt_in_fails_closed": True,
        "active_gpu_initialization_enabled": False,
        "ownership_gate_blocker": "guest cannot authenticate and validate same-run host evidence",
        "standard_vga_and_aero_path_changed": False,
        "automatic_display_ownership_transfer": False,
        "test_only_instrumentation_included": False,
        "test_only_symbols_absent": ["virtio_gpu_test_boot", "display_virtio_gpu_test_run",
                                     "virtio_gpu_driver_host_begin", "virtio_gpu_driver_host_start"],
    }
    map_text = "virtio_gpu_init\n"
    return launch, qmp_initial, qmp_gate, qmp_live, qmp_final, marker, map_text


def phase9g5b_test_fixture():
    from phase9g5b_ownership_test import fixture
    return fixture()


def make_vga_trace():
    lines = [f"pci_cfg_write VGA 00:02.0 @0x{offset:x} <- 0x{value:x}"
             for offset, value in EXPECTED_FIRMWARE_VGA_WRITES]
    lines += [
        "pci_update_mappings_add VGA 00:02.0 0,0xfd000000+0x1000000",
        "pci_update_mappings_add VGA 00:02.0 2,0xfebf0000+0x1000",
        "pci_update_mappings_add VGA 00:02.0 6,0xfebe0000+0x10000",
        "pci_update_mappings_del VGA 00:02.0 6,0xfebe0000+0x10000",
    ]
    return "\n".join(lines) + "\n"


def make_trace(qmp_gate):
    devices = phase9g5b.normalize_qmp_pci(qmp_gate["query-pci"])["devices"]
    gpu = next(device for device in devices if device["qdev_id"] == "seyrix-virtio-gpu")
    lines = trace_fixture().splitlines()
    lines += [
        "virtio_set_status vdev 0000000000001234 val 0",
        "pci_update_mappings_add VGA 00:02.0 0,0xfd000000+0x1000000",
        "pci_update_mappings_add VGA 00:02.0 2,0xfebf0000+0x1000",
        "pci_update_mappings_add VGA 00:02.0 6,0xfebe0000+0x10000",
        "pci_update_mappings_del VGA 00:02.0 6,0xfebe0000+0x10000",
    ]
    lines += [f"pci_cfg_write VGA 00:02.0 @0x{offset:x} <- 0x{value:x}"
              for offset, value in EXPECTED_FIRMWARE_VGA_WRITES]
    for offset, value in EXPECTED_FIRMWARE_GPU_WRITES[:-1]:
        lines.append(f"pci_cfg_write virtio-gpu-pci 00:03.0 @0x{offset:x} <- 0x{value:x}")
    lines += [
        "pci_cfg_read virtio-gpu-pci 00:03.0 @0x4 -> 0x0",
        "pci_cfg_write virtio-gpu-pci 00:03.0 @0x4 <- 0x103",
    ]
    for region in sorted(gpu["regions"], key=lambda item: item["bar"]):
        lines.append(f"pci_update_mappings_add virtio-gpu-pci 00:03.0 {region['bar']},"
                     f"0x{region['address']:x}+0x{region['size']:x}")
    lines += [
        "virtio_set_status vdev 0000000000001234 val 0",
        "pci_cfg_read virtio-gpu-pci 00:03.0 @0x4 -> 0x100103",
    ]
    return "\n".join(lines) + "\n"


def make_optin_case():
    launch, qmp_initial, qmp_gate, qmp_live, qmp_final, marker, map_text = base_values()
    prelaunch = trace_fixture()
    gate_trace = make_trace(qmp_gate)
    ready = {
        "run_id": RUN_ID, "nonce": NONCE, "firmware": "BIOS", "profile": PROFILE_ID,
        "gpu_bdf": "0000:00:03.0", "gpu_vendor": "0x1af4", "gpu_device": "0x1050",
        "gpu_class": "0x03", "gpu_bar1": f"0x{GPU_BAR1[0]:016x}",
        "gpu_bar4": f"0x{GPU_BAR4[0]:016x}", "gpu_command": "0x0103",
        "vga_bdf": "0000:00:02.0", "vga_vendor": "0x1234", "vga_device": "0x1111",
        "vga_bar0": f"0x{VGA_BASE:016x}",
        "fb_base": f"0x{FB[0]:016x}", "fb_bytes": f"0x{FB[1]:016x}",
        "fb_width": f"0x{FB[2]:08x}", "fb_height": f"0x{FB[3]:08x}",
        "fb_pitch": f"0x{FB[4]:08x}", "fb_bpp": f"0x{FB[5]:04x}",
        "fb_selected": "0", "fb_count": "1", "fb_mapping_stable": "1",
    }
    guest = {"ready": [ready], "permit_accepted": [], "result": [], "disabled": [],
             "blocked": [{"run_id": RUN_ID, "reason": "secure-host-attestation-unavailable"}],
             "released": [], "idle_loop_reached": False, "kernel_started": True, "panic": False}
    launch["pre_vcpu_evidence"].update({
        "qmp_initial_sha256": sha256_bytes((__import__("json").dumps(qmp_initial, sort_keys=True, separators=(",", ":")) + "\n").encode()),
        "trace_sha256": sha256_bytes(prelaunch.encode()),
    })
    proof = verify_prepermit_gate(launch=launch, qmp_initial=qmp_initial, qmp_gate=qmp_gate,
                                  prelaunch_trace_text=prelaunch, gate_trace_text=gate_trace,
                                  guest=guest, expected_run_id=RUN_ID)
    guest["released"] = [{"run_id": RUN_ID, "reason": "normal-boot-only"}]
    launch["ownership_authorization"]["normal_boot_release_sent"] = True
    guest["idle_loop_reached"] = True
    full_trace = (gate_trace +
                  "pci_cfg_write e1000 00:04.0 @0x4 <- 0x2\n" +
                  "virtio_set_status vdev 0000000000001234 val 0\n")
    return (launch, qmp_initial, qmp_gate, qmp_live, qmp_final, prelaunch,
            gate_trace, full_trace, guest, marker, map_text, proof)


def verify_case(values):
    (launch, qmp_initial, qmp_gate, qmp_live, qmp_final, prelaunch,
     gate_trace, full_trace, guest, marker, map_text, proof) = values
    return verify_observations(
        launch=launch, qmp_initial=qmp_initial, qmp_gate=qmp_gate,
        qmp_live=qmp_live, qmp_final=qmp_final,
        prelaunch_trace_text=prelaunch, gate_trace_text=gate_trace,
        full_trace_text=full_trace,
        trace_event_names=launch["trace_events"], guest=guest,
        build_marker=marker, kernel_map_text=map_text,
        proof=proof, expected_run_id=RUN_ID)


def make_default_case(scenario):
    launch, qmp_initial, qmp_gate, qmp_live, qmp_final, marker, map_text = base_values(scenario)
    if scenario == "gpu-absent":
        for snapshot in (qmp_initial, qmp_gate, qmp_live, qmp_final):
            snapshot["query-pci"][0]["devices"] = [
                item for item in snapshot["query-pci"][0]["devices"]
                if item.get("qdev_id") != "seyrix-virtio-gpu"
            ]
            snapshot["query-virtio"] = []
            snapshot.pop("query-virtio-status", None)
            snapshot.pop("query-virtio-queues", None)
    prelaunch = ""
    if scenario == "present-disabled":
        prelaunch = trace_fixture()
        gate_trace = make_trace(qmp_gate)
        launch["pre_vcpu_evidence"] = {
            "run_id": RUN_ID,
            "stage": "pre-vcpu-before-cont",
            "qmp_initial_sha256": sha256_bytes((__import__("json").dumps(
                qmp_initial, sort_keys=True, separators=(",", ":")) + "\n").encode()),
            "trace_sha256": sha256_bytes(prelaunch.encode()),
        }
        full_trace = gate_trace + "virtio_set_status vdev 0000000000001234 val 0\n"
    else:
        gate_trace = make_vga_trace()
        full_trace = gate_trace
    qmp_final["stop-result"] = {}
    guest = parse_guest_observations(
        "SEYRIX_GPU_GATE_DISABLED reason=boot-option-absent\nEntering kernel idle loop.\n")
    proof = {"status": "NOT_REQUESTED_DEFAULT_OFF", "run_id": RUN_ID}
    return (launch, qmp_initial, qmp_gate, qmp_live, qmp_final, prelaunch,
            gate_trace, full_trace, guest, marker, map_text, proof)


class Phase9G5COwnershipVerifierTests(unittest.TestCase):
    def test_optin_fails_closed_without_guest_verifiable_host_attestation(self):
        result = verify_case(make_optin_case())
        self.assertEqual(result["status"], "BLOCKED")
        self.assertEqual(result["ownership_gate"], "BLOCKED_NO_AUTHENTICATED_GUEST_VERIFIER")
        self.assertFalse(result["gpu_backend_registered"])
        self.assertFalse(result["aero_migration"])
        self.assertEqual(result["firmware_pci_config_write_transactions"],
                         len(EXPECTED_FIRMWARE_GPU_WRITES) +
                         len(EXPECTED_FIRMWARE_VGA_WRITES))
        self.assertEqual(result["firmware_vga_pci_config_write_transactions"],
                         len(EXPECTED_FIRMWARE_VGA_WRITES))
        self.assertEqual(result["post_gate_kernel_pci_config_write_transactions"], 1)

    def test_positive_default_off_with_device_and_gpu_absent(self):
        for scenario in ("present-disabled", "gpu-absent"):
            with self.subTest(scenario=scenario):
                result = verify_case(make_default_case(scenario))
                self.assertEqual(result["status"], "PASS")
                self.assertEqual(result["ownership_gate"], "NOT_REQUESTED_DEFAULT_OFF")
                self.assertFalse(result["gpu_backend_registered"])

    def test_rejects_stale_run_id_and_guest_nonce(self):
        values = make_optin_case()
        values[8]["blocked"][0]["run_id"] = "f" * 32
        with self.assertRaises(VerificationError):
            verify_case(values)

    def test_rejects_unauthenticated_permit_or_non_loopback_channel(self):
        values = make_optin_case()
        values[0]["ownership_authorization"]["permit_sent"] = True
        with self.assertRaises(VerificationError):
            verify_case(values)
        values = make_optin_case()
        values[0]["serial_endpoint"]["host"] = "0.0.0.0"
        with self.assertRaises(VerificationError):
            verify_case(values)
        values = make_optin_case()
        values[8]["ready"][0]["nonce"] = "invalid"
        with self.assertRaises(VerificationError):
            verify_case(values)

    def test_rejects_wrong_guest_or_qmp_identity_and_resource_extents(self):
        mutations = [
            ("ready", "gpu_bdf", "0000:00:04.0"),
            ("ready", "gpu_vendor", "0x1234"),
            ("ready", "vga_bdf", "0000:00:05.0"),
            ("ready", "fb_mapping_stable", "0"),
        ]
        for section, key, value in mutations:
            with self.subTest(key=key):
                values = make_optin_case()
                values[8][section][0][key] = value
                with self.assertRaises(VerificationError):
                    verify_case(values)
        values = make_optin_case()
        gpu = values[2]["query-pci"][0]["devices"][2]
        gpu["regions"][0]["address"] += 0x1000
        with self.assertRaises(VerificationError):
            verify_case(values)

    def test_rejects_pci_command_bme_or_other_command_value(self):
        for value in ("0x107", "0x0101", "0x0003"):
            with self.subTest(value=value):
                values = list(make_optin_case())
                values[6] = values[6].replace("<- 0x103", f"<- {value}")
                values[7] = values[7].replace("<- 0x103", f"<- {value}")
                with self.assertRaises(VerificationError):
                    verify_case(tuple(values))

    def test_rejects_unexpected_firmware_gpu_config_write_or_source_hash(self):
        values = list(make_optin_case())
        values[6] += "pci_cfg_write virtio-gpu-pci 00:03.0 @0x44 <- 0x4\n"
        values[7] = values[6] + values[7][len(make_trace(values[2])):]
        with self.assertRaises(VerificationError):
            verify_case(tuple(values))
        values = make_optin_case()
        values[0]["firmware"]["bios"]["sha256"] = "f" * 64
        with self.assertRaises(VerificationError):
            verify_case(values)
        values = list(make_optin_case())
        values[6] = values[6].replace(
            "pci_cfg_write VGA 00:02.0 @0x10 <- 0xfd000000",
            "pci_cfg_write VGA 00:02.0 @0x10 <- 0xfd001000",
        )
        values[7] = values[7].replace(
            "pci_cfg_write VGA 00:02.0 @0x10 <- 0xfd000000",
            "pci_cfg_write VGA 00:02.0 @0x10 <- 0xfd001000",
        )
        with self.assertRaises(VerificationError):
            verify_case(tuple(values))

    def test_rejects_callback_order_count_status_and_source_mutations(self):
        cases = []
        values = list(make_optin_case())
        lines = values[6].splitlines()
        lines[2], lines[3] = lines[3], lines[2]
        values[6] = "\n".join(lines) + "\n"
        values[7] = values[7].replace(make_trace(values[2]), values[6], 1)
        cases.append(tuple(values))
        values = list(make_optin_case())
        values[6] += "virtio_set_status vdev 0000000000001234 val 0\n"
        values[7] = values[6] + values[7][len(make_trace(values[2])):]
        cases.append(tuple(values))
        values = list(make_optin_case())
        values[7] = values[7].replace("virtio_set_status vdev 0000000000001234 val 0\n",
                                      "virtio_set_status vdev 0000000000001234 val 4\n", 1)
        cases.append(tuple(values))
        values = list(make_optin_case())
        values[0]["callback_attribution_proof"]["status_callbacks"][1]["source"] = "arbitrary-noop"
        cases.append(tuple(values))
        for case in cases:
            with self.subTest(index=cases.index(case)):
                with self.assertRaises(VerificationError):
                    verify_case(case)

    def test_rejects_vga_move_overlap_queue_or_scanout_activity(self):
        mutations = [
            "virtio_gpu_cmd_set_scanout scanout 0",
            "virtio_queue_notify vdev 0000000000001234 index 0",
            "virtio_pci_notify_write vdev 0000000000001234",
            "virtio_gpu_features virgl 0",
            "memory_region_ops_write cpu 0 mr 1 addr 0xfebf1000 value 1 size 4 name 'gpu-mmio'",
            "pci_cfg_write virtio-gpu-pci 00:03.0 @0x14 <- 0xffffffff",
            "pci_update_mappings_del VGA 00:02.0 0,0xfd000000+0x1000000",
            "pci_cfg_write VGA 00:02.0 @0x10 <- 0xfd001000",
        ]
        for mutation in mutations:
            with self.subTest(mutation=mutation):
                values = list(make_optin_case())
                values[7] = values[7] + mutation + "\n"
                with self.assertRaises(VerificationError):
                    verify_case(tuple(values))
        values = list(make_optin_case())
        values[6] = values[6].replace(
            "pci_update_mappings_add VGA 00:02.0 6,0xfebe0000+0x10000",
            "pci_update_mappings_add VGA 00:02.0 6,0xfebe1000+0x10000",
        )
        values[7] = values[7].replace(
            "pci_update_mappings_add VGA 00:02.0 6,0xfebe0000+0x10000",
            "pci_update_mappings_add VGA 00:02.0 6,0xfebe1000+0x10000",
        )
        with self.assertRaises(VerificationError):
            verify_case(tuple(values))

    def test_allows_passive_bar_config_reads_and_firmware_vga_rom_setup_only(self):
        values = list(make_optin_case())
        reads = (
            "pci_cfg_read virtio-gpu-pci 00:03.0 @0x40 -> 0x1100009\n"
            "pci_cfg_read virtio-gpu-pci 00:03.0 @0x44 -> 0x4\n"
            "pci_cfg_read virtio-gpu-pci 00:03.0 @0x48 -> 0x0\n"
            "pci_cfg_read virtio-gpu-pci 00:03.0 @0x4c -> 0x1000\n"
        )
        anchor = "pci_cfg_write e1000 00:04.0 @0x4 <- 0x2\n"
        values[7] = values[7].replace(anchor, anchor + reads, 1)
        result = verify_case(tuple(values))
        self.assertEqual(result["status"], "BLOCKED")

    def test_rejects_wrong_callback_anchor_or_qmp_stop_stage(self):
        values = list(make_optin_case())
        values[6] = values[6].replace("@0x4 <- 0x103", "@0x4 <- 0x107")
        values[7] = values[7].replace("@0x4 <- 0x103", "@0x4 <- 0x107")
        with self.assertRaises(VerificationError):
            verify_case(tuple(values))
        values = list(make_optin_case())
        values[4]["stop-result"] = None
        with self.assertRaises(VerificationError):
            verify_case(tuple(values))


if __name__ == "__main__":
    unittest.main(verbosity=2)
