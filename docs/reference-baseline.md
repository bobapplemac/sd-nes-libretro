# Reference baseline

The sibling folders `../sd-nes` and `../sd-nes-turbo` are clean at the
following pins. The canonical commit is an ancestor of the Turbo commit.
Both are MIT-licensed and retain Andrew Moore's copyright.

| Source | Commit | Scope |
| --- | --- | --- |
| SD-NES | `cc27e0fec5a5e0d4b9e9314719190b3c05817fc8` | Physical reference model |
| SD-NES-Turbo | `0a62dc87aa66dfcc60c7c75bb94f8fa09aae21e9` | Accelerated reference and C translation source |

Canonical's `docs/Architecture/ExecutionBaseline.md` specifies same-edge
ordering. Its `docs/Hardware/CartridgeScope.md` records specimen and payload
evidence, and `docs/Validation/ValidationStrategy.md` records fixture
provenance and expectations. Turbo's `docs/Project/TurboArchitecture.md`
records execution responsibilities and qualification. Its
`docs/Validation/TurboBaseline.md` and `docs/Performance/README.md` describe the
independent replay and benchmark procedures.
The C cartridge translates Turbo's
`src/SDNES.Core/Cartridges/CartridgeImageLoader.cs`,
`src/SDNES.Core/Cartridges/NromCartridge.cs` and
`src/SDNES.Core/Hardware/NromBoard.cs` at the pin above.

## Independent replay

From the Libretro repository root, run
`pwsh -File tests/Replay-References.ps1 -VerifyFaultDetection`.
The script archives the exact tracked source from each sibling and builds the
pinned Turbo differential probe separately against each core. Outputs live
under ignored `out/reference-replay/`. The package-free restore uses its own
NuGet configuration.

On Windows x64 with SDK 10.0.401, both Release builds completed with zero
warnings or errors. All 588 checkpoints matched over `render`, `transfers`
and `rendering-read`, each run over 3,200,000 transitions at offsets 0, 2, 4
and 6. The canonical core steps every edge. The Turbo probe uses the production
next-action scheduler. The replay covers settled CPU and PPU bus activity,
CPU registers and interrupts, DMA, controller-related transfers, pixels, DAC
levels and checkpoint memory.

The fault check changes the transfer probe's first button input from A to B
in a separate exported tree. At offset 0 the harness replayed the first
unequal interval and found the changed controller shift register at
transition 1,387,248, after the checkpoint at 1,376,256.

The native results are recorded below.
External inputs to use are the SingleStepTests NES6502 vectors at
`2f6980a2d95757486c7bee24355c360e40e2a224`, the Blargg mirror at
`ee8e6b49277a47746bf2f3fb602f11b2b42b9e38`, and AccuracyCoin at
`fa5e13463e497626cc3c460662f9d56a08d75603` with ROM SHA-256
`76081aeafa8e0df857eb7cace90a826cb562282aabed3b42123d5b8bd9a9d622`.
The pinned references contain the per-file vector and Blargg manifests.
All eight Blargg files and the AccuracyCoin ROM are present in ignored local
storage and matched the reference hashes.

## Local ROM identities

All five local containers use NES 2.0 format with zero trainer bytes. Each
declared PRG/CHR payload begins immediately after the 16-byte header.
The Donkey Kong and Super Mario Bros. headers and payload hashes correspond to
the qualified NROM-128 horizontal and NROM-256 vertical configurations.
Tetris declares mapper 1 submapper 5, the fixed-PRG SEROM class. The two
mapper 4 containers declare submapper 0. Those headers leave the MMC3 chip
revision unspecified. Kirby declares 8 KiB of nonvolatile PRG RAM and
Super Mario Bros. 3 declares 8 KiB of volatile PRG RAM. Board and chip
qualification for both mapper 4 games remains pending.

| Local filename | 16-byte header (hex) | PRG + CHR SHA-256 | Whole image SHA-256 |
| --- | --- | --- | --- |
| Donkey Kong (World) (Rev 1).nes | `4e45531a010100080000000002000001` | `aa408f5a6b97c0d738e7e8b489a5617ad4a9ecdee2b05c4ee504210ce31b2825` | `226c6f698f60b0a07157bd031004820789469884615fef7bdd862c3157e89d27` |
| Super Mario Bros. (World).nes | `4e45531a020101080000000002000001` | `fcb6a0ef3a20c19b356005fbb21dc8009563b1cb5a9aaebc8e9386b4a8c5912e` | `0b3d9e1f01ed1668205bab34d6c82b0e281456e137352e4f36a9b2cfa3b66dea` |
| Tetris (USA).nes | `4e45531a020210085000000000000001` | `2ae5fb18a1bf841077e3872ba05060f030ea0bfc573994b2f8fe2fb570dc7853` | `ddb876c302cfd4ee19fabff8e3ede0b6801ded70c49980d1682a32d352953082` |
| Super Mario Bros. 3 (USA) (Rev 1).nes | `4e45531a101040080000070000000001` | `959fdd32c71735d6fb2bd16a646d39f4ee65623273dd035e6a968e991bd13ef8` | `1ddc4b429490e298c05fa70389034107c0cb50f671c7c1baaa3f228224afc2e9` |
| Kirby's Adventure (USA) (Rev 1).nes | `4e45531a202042080000700000000001` | `1250a80faf865aa5ee5585ad7639e5ef2b3fa541554effda5fad2cc5dc2acef5` | `a7a742f5288cd4ab220f530ee7c8d0e3714b8bf107e89c9bf03039217fec5829` |

## Native build evidence

Clang 23.1.6 targeting `x86_64-w64-windows-gnu`, CMake 4.4.4 and Ninja
1.13.2 built the cartridge target and passed its directed CTest on Windows
x64. Verbose build output confirmed C17, strict warnings, Debug `-O0 -g`,
Release `-O3 -flto=thin`, LLD, and `-fsanitize=address,undefined` in the
sanitizer configuration. The tests cover NROM-128/256, both mirroring
patterns, iNES and NES 2.0, ownership, malformed sizes and selected
unsupported features.

The C bus, SRAM, controller and reset components translate
`DataBus8.cs`, `Ram.cs`, `StandardController.cs` and `ConsoleReset.cs` in
Turbo's `src/SDNES.Core/Hardware`. The native component tests passed the
same Windows build matrix. Clang static analysis reported no findings for
these components or the cartridge loader. The tests cover the settled
closing sample, partial bus retention, qualified NROM and controller
contention, active-low controller shift and live load, SRAM write-window
ordering and one-cycle reset. CPU- and PPU-driven integration cases from
the inherited tests still require the native motherboard.

## Native instruction sequencer

The C sequencer, decoder and ALU translate Turbo's
`src/SDNES.Core/Hardware/Cpu/CpuCore*.cs` and `ProcessorStatusFlag.cs`.
The native CPU tests cover the three stack reads during reset, interrupt
polling before CLI updates I, an NMI edge redirecting an IRQ entry, and
the unstable SHX store's response to a held tentative read. These pass
the Windows Debug, Release and ASan/UBSan builds. Clang static analysis
reported no findings.

Both Windows Release and ASan/UBSan runs passed all 2,560,000 pinned
SingleStepTests scenarios across all 256 opcodes. The driver verifies
the inherited `CpuVectorManifest.csv` file hashes, compares every cycle
against the flat fixture memory and checks final memory and registers.
Stored P ignores the stack-only bits, and JAM must retain its `$FFFF`
read after the recorded cycle prefix. Vector source data remains local
and is MIT-licensed by SingleStepTests.

The Windows Git checkout initially converted the JSON files to CRLF and
failed the first hash check. Exporting the exact LF blob bytes resolved it
without weakening the hash comparison.

## Native APU and RP2A03G bus timing

The C audio channels, sequencer and status port translate Turbo's
`src/SDNES.Core/Hardware/Apu` source. The RP2A03G wrapper translates
`Rp2A03G.cs` and `Rp2A03G.Dma.cs`. The directed tests cover NTSC frame
clock and IRQ boundaries, length reload collisions, DAC gating, DMC wrap
and abort behavior, M2 and write strobes, the internal `$4015` data path,
513/514-cycle OAM transfers and the DMC halt/dummy/fetch sequence. All
five native CTests pass in Debug, Release and ASan/UBSan. Clang static
analysis reported no findings for the new source or tests.
The native board replay and fixtures below exercise these behaviors on
the integrated scheduler.

## Native NROM motherboard and presentation

The scheduler follows Turbo's `src/SDNES.Core/Hardware/Motherboard.cs`.
The PPU translates `Hardware/Ppu/Rp2C02G*.cs` and `DigitalPixel.cs`.
The differential video probe explicitly uses the original SD-NES RGB
mapping from `NtscDisplayPalette.cs` for byte comparisons. PCM conversion follows
`NtscAudioResampler.cs`, `NesAudioOutputFilter.cs` and `PcmWaveFile.cs`
in Turbo's `src/SDNES.Presentation`. The reference's unresolved immediate
OAM-row effects and analog-dependent behavior remain outside the qualified
digital model. The qualified automatic pre-render handoff and earlier
RP2A03G DMC abort window are retained.

- Windows x64 Release matched both independently rebuilt reference
  executables at 588 checkpoints across all four startup offsets. The
  native comparison hashed the same CPU, PPU, APU, pixel and checkpoint
  memory records. It locates the first differing record in the first
  unequal checkpoint interval. The test-only native input fault surfaced
  at transition 1,387,248.
- AccuracyCoin passed **147/147 with zero skips** at transition
  3,000,059,440. The 256-byte result page SHA-256 was
  `124274efa1417246fe56520954158b0e833417009e37b6793e43ebe2890f0846`.
- All eight pinned Blargg images returned `$00` over the observed CPU bus:
  CLI latency at 11,467,164, NMI/BRK at 75,793,524, NMI/IRQ at 90,088,116,
  IRQ/DMA at 50,777,532, branch IRQ delay at 275,918,076, RAM after reset at
  133,923,924, registers after reset at 135,353,388, and APU frame timing
  at 41,040,948. The effective `$4017` write age was ten CPU cycles before
  and after warm reset.
- Both independent A/V replays matched the native output at offsets 0, 2, 4,
  and 6. The digital video stream contains frame, raster, timestamp, color
  code and emphasis. The exact 48 kHz mono signed PCM WAV SHA-256 was
  `a5540d03528ae8b42957744672d6cf039000cd03b10b8d810b11ec6d9a14da3b`
  at every offset, including the RIFF header. This does not measure device
  playback.
- Native first nonuniform frames for the two original reference container
  formats and the owner's prepared fixtures matched the reference intervals
  and little-endian ARGB hashes.

| Title | Frame and inclusive transitions | ARGB SHA-256 |
| --- | --- | --- |
| Donkey Kong | 5, 2,858,960–3,513,000 | `48b25f4ac922ff4004a4dfc4773d78295cd0bedc3cc15632cd4830ac79eb97f2` |
| Super Mario Bros. | 33, 22,871,568–23,525,608 | `4ced559481f3aa0afc6eae883aa9e0ffe4834cde17196a6d80c25169428248b8` |

The direct C suites cover the cartridge, data bus and controller, CPU cycles,
APU, and DMA timing. The timed replay and diagnostic ROMs cover PPU raster,
port effects, DMA arbitration, interrupts and rendering through production
scheduling. Managed pin graphs, observation queues, workbench, and Avalonia
widget tests have no corresponding native interfaces. The broader set of
individual directed PPU and DMA assertions in the pinned managed test suite
has not been translated case for case. Packed commercial captures and
deterministic A/V were also verified under ASan/UBSan. Static analysis
reported no findings for the integrated motherboard, PPU, A/V, Libretro
adapter and ABI host.

### Reproduce

From PowerShell at the repository root, set `$build` to the desired native
output directory and use the local, hash-pinned fixture paths.

```powershell
$build = 'out/clang-Release'
./tests/Replay-References.ps1 -VerifyFaultDetection -AudioVideo
$reference = 'out/reference-replay'
python tests/compare_board.py "$build/board_probe.exe" --verify-fault `
    --canonical "$reference/canonical-build/bin/Differential/release/SDNES.Core.Tests.dll" `
    --turbo "$reference/turbo-build/bin/Differential/release/SDNES.Core.Tests.dll"
python tests/run_rom_validation.py "$build/rom_validation.exe" `
    --blargg .deps/validation/blargg --accuracy-coin .deps/validation/AccuracyCoin.nes
python tests/compare_av.py "$build/av_probe.exe" --canonical "$reference/canonical-av.txt" `
    --turbo "$reference/turbo-av.txt" --reference-roms ../sd-nes/roms --prepared-roms roms
```

## Standard Libretro ABI

The untouched MIT header is from libretro-common commit
`ae22debd425c33fe355ac2e51d9a140d7e8b3fa6`. Its SHA-256 is
`469b0fbe2919ca9f5372b48a94ff8af51f70ee00c364798ec70670ecf6b7f9da`.
Only the 25 standard API functions are exported by the Windows DLL.

The native suite passed all seven CTests on Debug, Release and ASan/UBSan
on Windows x64, including the independent host.
It exercised owned in-memory loads, malformed input, warm reset, both
joypads, frame and poll cadence, software pixel formats XRGB8888, RGB565
and 0RGB1555, and deterministic PCM via both callback forms. The core polls
once and holds both snapshots for a frame, while OUT0 and reads retain the
hardware timing. The callback receives 256×240 visible pixels with a 4:3
display aspect. The nominal NTSC frame rate averages full and shortened
rendered frames, and the test checks the sample counts across 180 frames
for each format. The mono DAC mix is presented as identical stereo channels
at 48 kHz. No NROM save RAM, special loading or cheats are
advertised. Bulky test observation is compiled into separate executables.

The Libretro display defaults to Persune 2C02G (US), including when the
host omits core options. An option-aware host can switch among that preset,
SD-NES and Persune GV-USB2 (NTSC-M) at frame boundaries. Palette selection
only maps the PPU color codes and emphasis bits to display RGB. The
headless comparison keeps the original SD-NES mapping for the recorded
reference bytes.

The exported `retro_serialize_size`, `retro_serialize`, and
`retro_unserialize` support save states for all admitted boards. The
16 KiB version 1 format is fixed while content is loaded and uses explicit
little-endian fields. It covers machine timing, CPU/PPU/APU state, DMA, bus
latches, mapper state, RAM, controller latches, and the audio sample grid
and filter. The same ROM image is required. A version and checksum guard
the payload, and the core validates decoded ranges before committing a
restore. Host configuration such as the current palette, controller
assignments, and output pixel format stays with the frontend. After a
restore, the core delivers the next frame and PCM from the restored time.
States from other cores use their own formats.
