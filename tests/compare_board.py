"""Compare the native accelerated board with the two pinned reference probes."""

import argparse
import hashlib
from itertools import zip_longest
import os
from pathlib import Path
import subprocess


CHECKPOINT_INTERVAL = 65_536
WORKLOADS = ("render", "transfers", "rendering-read")
OFFSETS = (0, 2, 4, 6)


def arguments(command, offset, end, start, workload):
    return [*command, str(offset), str(end), str(start), workload]


def reference_hashes(command, offset, end, workload):
    result = subprocess.run(
        arguments(command, offset, end, -1, workload),
        check=True,
        text=True,
        encoding="utf-8",
        stdout=subprocess.PIPE,
    )
    return [(int(edge), digest.lower())
            for edge, digest in (line.split() for line in result.stdout.splitlines())]


def native_hashes(command, offset, end, workload):
    checkpoints = []
    digest = hashlib.sha256()
    with subprocess.Popen(
        arguments(command, offset, end, 0, workload),
        text=True,
        encoding="utf-8",
        stdout=subprocess.PIPE,
    ) as probe:
        for record in probe.stdout:
            edge, domain, _ = record.split(" ", 2)
            digest.update((record[:-1] + os.linesep).encode("utf-8"))
            if domain == "Palette":
                checkpoints.append((int(edge), digest.hexdigest()))
                digest = hashlib.sha256()
            elif domain == "Fault":
                checkpoints.append((int(edge), "fault"))
        if probe.wait() not in (0, 2):
            raise RuntimeError(f"Native probe failed with exit code {probe.returncode}")
    return checkpoints


def detail(command, offset, end, start, workload):
    result = subprocess.run(
        arguments(command, offset, end, start, workload),
        text=True,
        encoding="utf-8",
        stdout=subprocess.PIPE,
    )
    if result.returncode not in (0, 2):
        raise RuntimeError(f"Detail replay failed with exit code {result.returncode}")
    return result.stdout.splitlines()


def compare(reference, expected, native, observed, offset, end, workload):
    last_equal = -1
    for expected_checkpoint, observed_checkpoint in zip_longest(expected, observed):
        if expected_checkpoint == observed_checkpoint and expected_checkpoint[1] != "fault":
            last_equal = expected_checkpoint[0]
            continue

        # A native fault can stop before the next scheduled checkpoint.
        checkpoint = min(item[0] for item in (expected_checkpoint, observed_checkpoint) if item)
        start = last_equal + 1
        expected_records = detail(reference, offset, checkpoint, start, workload)
        observed_records = detail(native, offset, checkpoint, start, workload)
        for expected_record, observed_record in zip_longest(expected_records, observed_records):
            if expected_record != observed_record:
                raise RuntimeError(
                    f"{workload} at offset {offset} after checkpoint {last_equal}\n"
                    f"reference {expected_record}\n"
                    f"native    {observed_record}"
                )
        raise RuntimeError(f"Checkpoint {checkpoint} differs without a detail mismatch")

    count = (end + CHECKPOINT_INTERVAL - 1) // CHECKPOINT_INTERVAL
    if last_equal != end or len(expected) != count or len(observed) != count:
        raise RuntimeError(f"Expected {count} checkpoints ending at edge {end}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native", type=Path)
    parser.add_argument("--canonical", type=Path, required=True)
    parser.add_argument("--turbo", type=Path, required=True)
    parser.add_argument("--workload", action="append")
    parser.add_argument("--offset", action="append", type=int, choices=OFFSETS)
    parser.add_argument("--edges", type=int, default=3_200_000)
    parser.add_argument("--verify-fault", action="store_true")
    args = parser.parse_args()
    if not 1 <= args.edges <= 2_147_483_646:
        parser.error("--edges must be between 1 and 2,147,483,646")

    native = [str(args.native.resolve(strict=True))]
    canonical = ["dotnet", str(args.canonical.resolve(strict=True))]
    turbo = ["dotnet", str(args.turbo.resolve(strict=True))]
    compared = 0
    for workload in args.workload or WORKLOADS:
        for offset in args.offset or OFFSETS:
            observed = native_hashes(native, offset, args.edges, workload)
            for reference in (canonical, turbo):
                expected = reference_hashes(reference, offset, args.edges, workload)
                compare(reference, expected, native, observed, offset, args.edges, workload)
            compared += len(observed)
            print(f"{workload} at offset {offset}: {len(observed)} checkpoints matched", flush=True)
    print(f"{compared} native checkpoints matched both reference executables")
    if args.verify_fault:
        probe = [*native, "--test-button-fault"]
        fault_end = 22 * CHECKPOINT_INTERVAL
        expected = reference_hashes(canonical, 0, fault_end, "transfers")
        observed = native_hashes(probe, 0, fault_end, "transfers")
        try:
            compare(canonical, expected, probe, observed, 0, fault_end, "transfers")
        except RuntimeError as difference:
            message = str(difference)
            if "reference 1387248 CPU" not in message or "native    1387248 CPU" not in message:
                raise
            print("Native probe detected the changed controller input at transition 1,387,248")
        else:
            raise RuntimeError("Native comparator missed the deliberately changed controller input")


if __name__ == "__main__":
    main()
