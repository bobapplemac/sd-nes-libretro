"""Run pinned Blargg MMC3 timing tests and Holy Mapperel cartridge tests."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile


BLARGG = (
    ("1-clocking.nes", "b06d8a97f0ca672be92c841d6af7d1e650696e86e9cc0cf6eeb90d67a6ab499b", 0),
    ("2-details.nes", "e7af16c764b119e60effb7b1cfeec3dd8e2e657041283693cdbbeedb4081f1e3", 0),
    ("3-A12_clocking.nes", "b375f15b9f9d372c8084b9c50928be9e41a3ac48be831ce82d203c18891433ad", 0),
    ("4-scanline_timing.nes", "14a220b9d1272acc7a820ab38e9762a7cdf2d54c65e753be87f23dfcaf1bb845", 0),
    ("5-MMC3.nes", "e0824123d60b83868dac1189b28250f8e10376a01be468a5a74aa59937cb32ca", 0),
    ("6-MMC3_alt.nes", "56698b6918453d161a8d4e51f66e363d6966b054939c8176c53c401a6b55269b", 4),
)
MAPPEREL = (
    ("M1_P128K_C128K.nes", "a3f520601c1cc92842f02b415b803d6b8c95bbf0c34ff6baaca34a79b127765b",
     "1fff0f00000000000000"),
    ("M1_P128K_C128K_S8K.nes", "2263d212fe9c8e857f89c846962e7e78f3ba885e1413644b94e50cfff65ecd08",
     "1fff0f0000ff00000000"),
    ("M4_P128K_CR8K.nes", "edb301630dae50a8470c1fb914f436434a150c886d9537d072275b751a9b4125",
     "1f000000000000000000"),
    ("M4_P256K_C256K.nes", "278041824af3a0530d6a1367fa1a1d3bb544d2dd1e97ad8372673f7fe0379b17",
     "3fff1f00000000000000"),
)


def pinned_image(path, digest):
    image = path.read_bytes()
    if hashlib.sha256(image).hexdigest() != digest:
        raise ValueError(f"{path.name} does not match the pinned SHA-256")
    return image


def prepare_mmc3_test(image, submapper):
    # Wire the old 32 KiB image onto the admitted 128 KiB TSROM.
    # The reset stub sets $A001 and R7 before jumping to the original entry.
    header = bytes.fromhex("4e45531a080141080000070000000000")
    header = header[:8] + bytes((submapper << 4,)) + header[9:]
    program = bytearray(image[16:16 + 32768] * 4)
    stub = bytes.fromhex("a9808d01a0a9078d0080a9018d01804c") + program[-4:-2]
    last_bank = len(program) - 8192
    if program[last_bank:last_bank + len(stub)] != b"\xff" * len(stub):
        raise ValueError("The reset stub would overwrite fixture code")
    program[last_bank:last_bank + len(stub)] = stub
    program[-4:-2] = b"\x00\xe0"
    return header + program + image[16 + 32768:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--blargg-mmc3", required=True, type=Path)
    parser.add_argument("--holy-mapperel", required=True, type=Path)
    args = parser.parse_args()
    executable = args.executable.resolve(strict=True)

    with tempfile.TemporaryDirectory(prefix="sdnes-mapper-") as scratch:
        for name, digest, submapper in BLARGG:
            fixture = Path(scratch) / name
            fixture.write_bytes(prepare_mmc3_test(pinned_image(args.blargg_mmc3 / name, digest), submapper))
            print(name, flush=True)
            subprocess.run([executable, "blargg", fixture, "400000000", "0"], check=True)

    for name, digest, expected in MAPPEREL:
        fixture = args.holy_mapperel / name
        pinned_image(fixture, digest)
        result = subprocess.run([executable, "mapperel", fixture], capture_output=True, text=True, check=True)
        if result.stdout.strip() != expected:
            raise ValueError(f"{name} result {result.stdout.strip()} != {expected}")
        print(f"{name} board checks passed")


if __name__ == "__main__":
    main()
