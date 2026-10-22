"""Verify normal kernel ELF excludes Phase 9G.1 test-only hooks."""

import json
import struct
import sys
from pathlib import Path


ELF_HEADER = struct.Struct("<16sHHIQQQIHHHHHH")
SECTION_HEADER = struct.Struct("<IIQQQQIIQQ")
SYMBOL = struct.Struct("<IBBHQQ")
FORBIDDEN_PREFIXES = ("display_mock_", "display_test_")
FORBIDDEN_MARKER = b"PASS: Phase9G1 isolated mock backend"


def main() -> int:
    if len(sys.argv) != 2:
        raise SystemExit("usage: display_profile_audit.py NORMAL_KERNEL_ELF")
    path = Path(sys.argv[1])
    data = path.read_bytes()
    if len(data) < ELF_HEADER.size:
        raise ValueError("kernel ELF header is truncated")
    header = ELF_HEADER.unpack_from(data)
    ident = header[0]
    if ident[:4] != b"\x7fELF" or ident[4] != 2 or ident[5] != 1:
        raise ValueError("expected little-endian ELF64 kernel")
    section_offset, section_size, section_count = header[6], header[11], header[12]
    if section_size < SECTION_HEADER.size or section_offset + section_size * section_count > len(data):
        raise ValueError("kernel ELF section table is malformed")
    sections = [
        SECTION_HEADER.unpack_from(data, section_offset + index * section_size)
        for index in range(section_count)
    ]
    symbols = set()
    for section in sections:
        if section[1] not in (2, 11):
            continue
        string_index = section[6]
        if string_index >= len(sections):
            raise ValueError("kernel ELF symbol table has invalid string table")
        string_section = sections[string_index]
        strings = data[string_section[4] : string_section[4] + string_section[5]]
        entry_size = section[9] or SYMBOL.size
        if entry_size < SYMBOL.size or section[5] % entry_size:
            raise ValueError("kernel ELF symbol table is malformed")
        for offset in range(section[4], section[4] + section[5], entry_size):
            name_offset = SYMBOL.unpack_from(data, offset)[0]
            if name_offset >= len(strings):
                raise ValueError("kernel ELF symbol name is out of bounds")
            end = strings.find(b"\0", name_offset)
            if end < 0:
                raise ValueError("kernel ELF symbol name is unterminated")
            symbols.add(strings[name_offset:end].decode("ascii", errors="strict"))

    forbidden = sorted(
        name for name in symbols if name.startswith(FORBIDDEN_PREFIXES)
    )
    if forbidden or FORBIDDEN_MARKER in data:
        raise AssertionError(
            f"normal kernel contains display test code: {forbidden or 'test marker'}"
        )
    root = Path(__file__).resolve().parents[1]
    process_header = (root / "kernel/include/seyrix/process.h").read_text(encoding="utf-8")
    spawn_source = (root / "kernel/syscall/process_syscalls.c").read_text(encoding="utf-8")
    if "#define PROCESS_CAP_ALL 31u" not in process_header:
        raise AssertionError("normal administrator capability mask changed")
    if "PROCESS_CAP_DISPLAY" in spawn_source:
        raise AssertionError("normal child grant path references display capability")
    evidence = root / "build/verification/phase9g1/display-profile-audit.json"
    evidence.parent.mkdir(parents=True, exist_ok=True)
    evidence.write_text(
        json.dumps(
            {
                "status": "PASS",
                "kernel": str(path.resolve()),
                "mockSymbols": "absent",
                "testHooks": "absent",
                "normalCapabilityMask": 31,
                "displayCapabilityInChildGrantSource": False,
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    print(f"PASS: normal kernel excludes mock and display test hooks: {path}")
    print(f"Evidence: {evidence}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
