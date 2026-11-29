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

These are reference comparisons. Native motherboard timing, Blargg,
AccuracyCoin, deterministic A/V and game boot qualification remain pending.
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
DMA overlap and reset behavior at motherboard level remain to be compared
against the pinned references.
