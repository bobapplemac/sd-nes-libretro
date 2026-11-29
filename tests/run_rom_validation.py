"""Verify and run the inherited independent NROM diagnostic ROMs."""

import argparse
import hashlib
from pathlib import Path
import subprocess


ACCURACY_ROM_HASH = "76081aeafa8e0df857eb7cace90a826cb562282aabed3b42123d5b8bd9a9d622"
ACCURACY_PAGE_HASH = "124274efa1417246fe56520954158b0e833417009e37b6793e43ebe2890f0846"
BLARGG = (
    ("cpu_interrupts_v2/rom_singles/1-cli_latency.nes",
     "e402d36118f77dcbbe8ddca90c15fc76a46bcb30b25cb028c383e4a621de5fc0", 15_000_000, 0),
    ("cpu_interrupts_v2/rom_singles/2-nmi_and_brk.nes",
     "6e6bf6205930afcfebdc213c583df53986a688a8b36f8856b805ef4c1853e6eb", 100_000_000, 0),
    ("cpu_interrupts_v2/rom_singles/3-nmi_and_irq.nes",
     "3008a9524d174a8aca562ff0361eba81da53e38cf1ebb5125322fe151f14d945", 115_000_000, 0),
    ("cpu_interrupts_v2/rom_singles/4-irq_and_dma.nes",
     "6d7b4c1947ada64679af56cf0c227286b2408afe1747dfaa4dc7363d57ff87f6", 70_000_000, 0),
    ("cpu_interrupts_v2/rom_singles/5-branch_delays_irq.nes",
     "f9e10b4a24d8f3cd3e51fb7457c72858aab96a6467fdbbd806d0661c2d32fdc7", 305_000_000, 0),
    ("cpu_reset/ram_after_reset.nes",
     "f1802a5618aaaa0c4d592caa45b0b13c54082af93fc311bda0c27bceacbc7c7f", 150_000_000, 125_400_001),
    ("cpu_reset/registers.nes",
     "a30f33fb6c9f56012fba38dc85ddc3dccc06bfc0b25fef7711b63f8207279715", 150_000_000, 125_400_001),
    ("apu_reset/4017_timing.nes",
     "0e6072c6dcee98fb73dc7f3af2e48face78be300e8510515ed48dc75d15c1f13", 55_000_000, 26_000_001),
)


def verify_rom(path, digest):
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError(f"{path.name} does not match the pinned SHA-256")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--blargg", required=True, type=Path)
    parser.add_argument("--accuracy-coin", required=True, type=Path)
    args = parser.parse_args()
    executable = str(args.executable.resolve(strict=True))
    for name, digest, end, reset in BLARGG:
        rom = args.blargg / name
        verify_rom(rom, digest)
        print(f"Running {name}", flush=True)
        command = [executable, "blargg", str(rom), str(end), str(reset)]
        if name.startswith("apu_reset/"):
            command.append("check-apu-age")
        subprocess.run(command, check=True)

    verify_rom(args.accuracy_coin, ACCURACY_ROM_HASH)
    result = subprocess.run(
        [executable, "accuracy-coin", str(args.accuracy_coin)],
        stdout=subprocess.PIPE,
        encoding="ascii",
        check=True,
    )
    page = bytes.fromhex(result.stdout)
    if len(page) != 256 or hashlib.sha256(page).hexdigest() != ACCURACY_PAGE_HASH:
        raise ValueError("AccuracyCoin result page differs from the canonical reference")
    print(f"AccuracyCoin 147/147, zero skips, result-page SHA-256 {ACCURACY_PAGE_HASH}")


if __name__ == "__main__":
    main()
