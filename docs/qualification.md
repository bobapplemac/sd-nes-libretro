# Development qualification

SD-NES-Libretro models the North American NTSC NES-CPU-07 with the
RP2A03G, RP2C02G-0 and two standard controllers. Windows x64 is the
qualified host. The [README](../README.md) also gives a Linux core build
using Clang, LLD, CMake and Ninja. Linux build and runtime are unverified.

## Architecture

- The ISO C17 core owns the deterministic CPU, PPU, APU, DMA and board
  scheduling. The board borrows an immutable copy of cartridge ROM and
  owns the cartridge's writable state. Warm reset leaves cartridge
  RAM in place.
- The standard Libretro DLL exposes that board through 25 ABI exports.
  It copies incoming ROMs, samples the two controllers once per
  `retro_run`, delivers one software frame and batched 48 kHz stereo
  PCM, and exposes battery RAM only on boards with nonvolatile memory.
- The Windows .NET 10 WinForms runner loads the same DLL dynamically.
  WinForms owns the viewport, menus and dialogs. SDL3 supplies audio and
  gamepads. The companion's pacing and device queue run outside the
  emulated clock. The headless tools build and run independently of the
  runner and the reference repositories.

## Supported boards and sources

| Package | Qualified boards | Canonical SD-NES | SD-NES-Turbo |
| --- | --- | --- | --- |
| [NROM baseline](reference-baseline.md) | NROM-128 and NROM-256, iNES or NES 2.0, horizontal or vertical mirroring | `cc27e0fec5a5e0d4b9e9314719190b3c05817fc8` | `0a62dc87aa66dfcc60c7c75bb94f8fa09aae21e9` |
| [MMC1](mmc1.md) | NES 2.0 SEROM, SLROM, SKROM | `e56d3e8b4f19fa75186abf388a6c1c3268431e86` | `5e7f0c6fe9bd1a93d8be365a65815ff966230f2c` |
| [MMC3](mmc3.md) | NES 2.0 TLROM, TSROM, TKROM and TGROM with normal or alternate IRQ | `b15e82062ca6e4de171f6ddbca613057151de962` | `e3058608ffc8813fc22a3ca6ba6c184f5169ba82` |

The qualified native NROM milestone is
`c273b6083f2997947160dfd4d0558e9bf7527587`. The native MMC1 milestone
is `d33604b32fdfdffa653ca2812c597ca763a4c415`. The source and inherited
attribution are MIT licensed. The [pinned Libretro header](../third_party/libretro/)
is MIT licensed. The optional runner uses .NET SDK 10.0.401, Windows
Desktop Runtime 10.0.12 and zlib-licensed SDL3 3.4.20.

## Regression evidence

- The final C core retains all 588 original NROM checkpoints against
  both pinned independent references, with injected controller
  input detected at transition 1,387,248. Added mapper comparison
  covers 492 MMC1 checkpoints and 1,472 MMC3 checkpoints. All use
  startup offsets 0, 2, 4, and 6. Exact digital video and WAV comparisons
  and local frame captures are recorded per package.
- AccuracyCoin scored 147/147 with zero skips in all three implementations
  after both mapper additions. The final canonical and Turbo Release
  suites passed 420 and 418 cases respectively with zero skips. One
  concurrent canonical run overflowed a paced observation queue. The
  affected case and a full one-worker run passed.
- The native build passed 2,560,000 CPU vectors, eight inherited Blargg
  timing ROMs, six mapper IRQ ROMs and four independent Holy Mapperel
  board tests. The actual shared-library tests exercise formats, timing,
  audio delivery, input, content validation, reset and SRAM. Native
  development uses strict Clang diagnostics and ASan/UBSan.
- The [Windows runner record](windows-runner.md) contains the packaging
  and input instructions, battery save test, same-host warmed benchmark,
  cold startup, and sustained playback measurements.

## Owner review

- Final source acceptance and VAL-012 remain owner decisions. No formal
  release was made.
- The reference records retain the documented RP2C02G OAM uncertainties
  and timing limits. The native diagnostic suites exercise the same
  modeled behaviors through production execution. Some individual
  managed PPU and DMA assertions lack one-to-one C tests. Managed
  observation, workbench and frontend tests concern reference-only
  interfaces.
- The Windows runner's test used virtual gamepads because no physical
  pad was connected. Follow-up game input and file-picker completion
  were interrupted when the interactive session ended. Headless tests
  covered standard input callbacks, game changes and save persistence.
  Playback instrumentation measured submissions, paints and queue
  occupancy. Physical presentation and audible output were unmeasured.
- Library save states, other mappers, mapper 66, additional peripherals,
  PAL, and analog hardware behavior remain outside the development scope.
