"""Compare native digital video, exact WAV bytes, and local NROM display frames."""

import argparse
import hashlib
import io
from pathlib import Path
import subprocess
import tempfile
import wave
import zlib


NROM_CAPTURES = (
    ("Donkey Kong (World) (Rev A).nes", "Donkey Kong (World) (Rev 1).nes",
     "aa408f5a6b97c0d738e7e8b489a5617ad4a9ecdee2b05c4ee504210ce31b2825",
     0xe40b593b, 0x053014ff, "5 2858960 3513000",
     "48b25f4ac922ff4004a4dfc4773d78295cd0bedc3cc15632cd4830ac79eb97f2"),
    ("Super Mario Bros. (World).nes", "Super Mario Bros. (World).nes",
     "fcb6a0ef3a20c19b356005fbb21dc8009563b1cb5a9aaebc8e9386b4a8c5912e",
     0x3337ec46, 0x393a432f, "33 22871568 23525608",
     "4ced559481f3aa0afc6eae883aa9e0ffe4834cde17196a6d80c25169428248b8"),
)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def canonical_wave_bytes(pcm):
    output = io.BytesIO()
    with wave.open(output, "wb") as recording:
        recording.setparams((1, 2, 48_000, 0, "NONE", "not compressed"))
        recording.writeframes(pcm)
    return output.getvalue()


def replay(executable, workdir, reference_reports, workload, batches):
    video = workdir / "events.bin"
    pcm = workdir / "audio.pcm"
    canonical, turbo = [report.read_text(encoding="utf-8-sig").lower().splitlines()
                        for report in reference_reports]
    if canonical != turbo or len(canonical) != 4:
        raise ValueError("Canonical and Turbo A/V reference digests must agree at four offsets")
    for offset, expected in zip((0, 2, 4, 6), canonical):
        command = [executable, "av", str(offset), video, pcm]
        if workload:
            command.extend((workload, str(batches)))
        subprocess.run(command, check=True)
        video_digest = digest(video.read_bytes())
        wave_digest = digest(canonical_wave_bytes(pcm.read_bytes()))
        observed = f"{offset} video={video_digest} wav={wave_digest}"
        if observed != expected:
            raise ValueError(f"A/V replay differs\nreference {expected}\nnative    {observed}")
        print(observed, flush=True)


def commercial(executable, workdir, reference_roms, prepared_roms):
    frame = workdir / "frame.bin"
    for legacy, newer, payload, legacy_crc, newer_crc, timing, expected in NROM_CAPTURES:
        fixtures = ((reference_roms / "ines" / legacy, legacy_crc),
                    (reference_roms / "nes2" / newer, newer_crc),
                    (prepared_roms / newer, newer_crc))
        for rom, crc in fixtures:
            image = rom.read_bytes()
            if digest(image[16:]) != payload or zlib.crc32(image) != crc:
                raise ValueError(f"{rom} differs from the reference payload or container")
            result = subprocess.run(
                [executable, "commercial", rom, frame], capture_output=True, text=True, check=True
            )
            captured = frame.read_bytes()
            if result.stdout.strip() != timing or len(captured) != 256 * 240 * 4 or digest(captured) != expected:
                raise ValueError(f"{rom} frame differs: {result.stdout.strip()} {digest(captured)}")
            print(f"{rom.parent.name}/{rom.name}: {timing}, ARGB SHA-256 {expected}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--canonical", required=True, type=Path)
    parser.add_argument("--turbo", required=True, type=Path)
    parser.add_argument("--reference-roms", type=Path)
    parser.add_argument("--prepared-roms", type=Path)
    parser.add_argument("--workload", type=Path)
    parser.add_argument("--batches", type=int, default=670)
    args = parser.parse_args()
    if not args.workload and not (args.reference_roms and args.prepared_roms):
        parser.error("provide both NROM directories or a single --workload")
    executable = str(args.executable.resolve(strict=True))
    with tempfile.TemporaryDirectory(prefix="sdnes-av-") as scratch:
        workdir = Path(scratch)
        replay(executable, workdir, (args.canonical, args.turbo), args.workload, args.batches)
        if args.reference_roms and args.prepared_roms:
            commercial(executable, workdir, args.reference_roms, args.prepared_roms)


if __name__ == "__main__":
    main()
