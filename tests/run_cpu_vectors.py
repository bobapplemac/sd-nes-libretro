"""Verify the pinned NES6502 JSON corpus and drive the native flat-memory test."""

import argparse
import csv
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile


SCENARIOS_PER_OPCODE = 10_000
REGISTER_FIELDS = ("pc", "s", "a", "x", "y", "p")


def encode_registers(buffer, state):
    buffer.extend(struct.pack("<H5B", *(state[register] for register in REGISTER_FIELDS)))
    buffer.extend(struct.pack("<B", len(state["ram"])))
    for address, value in state["ram"]:
        buffer.extend(struct.pack("<HB", address, value))


def encode_vectors(source, opcode, expected_digest):
    data = source.read_bytes()
    if hashlib.sha256(data).hexdigest() != expected_digest:
        raise ValueError(f"{source.name} SHA-256 differs from pinned manifest")
    scenarios = json.loads(data)
    if len(scenarios) != SCENARIOS_PER_OPCODE:
        raise ValueError(f"{source.name} has {len(scenarios)} scenarios")

    # The native test reads one packed record at a time. Addresses and PC use
    # little-endian words independently of the native host's byte order.
    packed = bytearray([opcode])
    directions = {"write": 0, "read": 1}
    for scenario in scenarios:
        encode_registers(packed, scenario["initial"])
        packed.extend(struct.pack("<B", len(scenario["cycles"])))
        for address, data, direction in scenario["cycles"]:
            packed.extend(struct.pack("<HBB", address, data, directions[direction]))
        encode_registers(packed, scenario["final"])
    return packed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("fixture_directory", type=Path)
    args = parser.parse_args()
    with Path(__file__).with_name("cpu-vector-manifest.csv").open(
        newline="", encoding="utf-8"
    ) as manifest_file:
        rows = list(csv.DictReader(manifest_file))
    digest_by_opcode = {int(row["opcode"], 16): row["sha256"].lower() for row in rows}
    if len(rows) != 256 or set(digest_by_opcode) != set(range(256)):
        raise ValueError("CPU vector manifest must contain one hash per opcode")

    executable = args.executable.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="sdnes-vectors-") as scratch:
        encoded = Path(scratch) / "opcode.bin"
        for opcode, digest in sorted(digest_by_opcode.items()):
            source = args.fixture_directory / f"{opcode:02x}.json"
            encoded.write_bytes(encode_vectors(source, opcode, digest))
            subprocess.run([str(executable), str(encoded)], check=True)

    print(f"{256 * SCENARIOS_PER_OPCODE:,} scenarios passed across all 256 opcodes")


if __name__ == "__main__":
    main()
