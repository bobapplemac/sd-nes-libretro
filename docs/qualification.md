# Development qualification

SD-NES-Libretro models the North American NTSC NES-CPU-07 with the
RP2A03G, RP2C02G-0 and two standard controllers. Windows x64 is the
qualified host. The [build guide](build.md) gives a Linux core build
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
  board tests. All seven CTests passed in Debug, Release and ASan/UBSan.
  The CPU vectors and both independent mapper fixture suites also passed
  under sanitizers. The actual shared-library tests exercise formats,
  timing, audio delivery, input, content validation, reset and SRAM.
  Clang static analysis reported zero findings for the changed core.
- The [Windows runner record](windows-runner.md) contains the packaging
  and input instructions, battery save test, same-host warmed benchmark,
  cold startup, and sustained playback measurements.

## Inherited behavioral coverage

| Reference coverage | Native evidence |
| --- | --- |
| CPU instructions, cycle pin order, interrupt entry, reset | `cpu_vectors`, `cpu_cycles`, eight timed Blargg ROMs and the normalized CPU records. |
| Resolved data bus, WRAM/CIRAM writes, cartridge drive and controller contention | `board_parts`, `cartridge`, actual CPU/PPU transactions in the differential probe and the AccuracyCoin memory and controller categories. |
| APU oscillator, envelopes, length, frame IRQ and DMA reader | `apu_timing`, APU reset and interrupt fixtures, and the timed APU level and exact PCM comparisons. |
| OAM DMA alignment and pairs, consecutive page writes, DMC halt and contention, reset while a PUT is pending | `dma_timing` directly checks retried addresses, all OAM bytes, reset outcomes, and controller overlap with both WRAM and DMC sample reads. It verifies APU IRQ acknowledgement during a ROM fetch, both controller selects, DMC stop and abort boundaries, and the distinct CPU-retained and DAC-consumed bits. AccuracyCoin, Blargg IRQ/DMA and the transfer replay cover additional arbitration and bus cases. |
| PPU startup, register and memory timing, rendering and sprite behavior | `ppu_timing` checks startup and VBL races at four offsets, PPUCTRL timing, open bus decay, `$2007` refill and rendering writes, warm reset, odd/even dummy fetches, terminal Y clock, delayed scroll copies, background reloads, and forced-blank palette output. Directed sprite cases cover OAM writes, alternating evaluation, overflow, tall flipped fetches, clipping, priority, and held-status sprite zero timing. AccuracyCoin and timed A/V tests cover other rendering and sprite cases. |
| Physical pin graphs, observation queues, workbench and Avalonia frontend | The port exposes a standard Libretro ABI with independent host and WinForms tests. The reference keeps its physical pins and frontend tests. |

The native sprite suite also covers partially copied sprites, secondary OAM
address retention and evaluation reset, the pre-render row handoff, and
sprite patterns and countdowns interrupted by blanking. It checks the
first DMA destination after a CPU render-disable write and both frame
parities when rendering resumes at the first pre-render fetch. These
tests pin model outcomes under the documented OAM uncertainties.

The production board scheduler also runs a CPU-written PPUCTRL change on
both sides of the dot 257 horizontal copy and dot 325 pattern-bank latch.
The PPU tests follow the first sprite dummy address across the scroll copy
and the four background fetch phases through to visible palette selection,
including a skipped tile reload that exposes the shifted-in high bits.
An actual CPU read of `$2007` closes on each side of the renderer overlap
and verifies the attribute read, the stable latched CHR address, and the
byte that reaches the refill buffer.

The mapper comparisons include both IRQ behaviors in independent fixtures,
timed cartridge IRQ and A12 observations, and battery-backed storage
through the actual shared library.

The palette update passed all seven native CTests in Windows x64 Debug,
Release, and ASan/UBSan, all eight pinned Blargg tests, and AccuracyCoin
147/147 with zero skips. The historical RGB and WAV hashes matched at all
four startup offsets, and the two local NROM frame hashes matched the
reference. The [Windows runner record](windows-runner.md) covers the
foreground and packaged-form palette checks.

The independent Libretro host captured and replayed save states on
authored NROM, MMC1 and MMC3 fixtures and on all five local commercial
ROMs. The next seven frames produced matching RGB and PCM fingerprints,
sample counts and serialized machine bytes. The host also checked
pointer stability, reset and RAM restoration, rejection of other
ROMs and format versions, and preservation of the live state after
rejected data. The packaged runner tests covered per-ROM quick saves,
restoration in a new session, and restoring battery-backed RAM. In a
foreground Windows x64 run, F5 stored the Super Mario Bros. title
screen and F8 returned to it from World 1-1.

## Public release

See the [v1.0.0 verification record](release-v1.0.0.md) for the clean
release build, repeat qualification, and packaged artifact checks.

## Owner review

- Final source acceptance and VAL-012 remain owner decisions.
- The reference records retain the documented RP2C02G OAM uncertainties
  and timing limits. The native diagnostic suites exercise the same
  modeled behaviors through production execution. Some individual
  managed PPU and DMA assertions lack one-to-one C tests. Managed
  observation, workbench and frontend tests concern reference-only
  interfaces.
- The Windows runner's test used virtual gamepads because no physical
  pad was connected. A hidden test of the packaged form verified a
  synthetic Start key tap, game changes, and saving during close.
  The mapper-enabled Windows x64 package also passed foreground keyboard
  gameplay and loading a second game through the Windows file picker.
  The [Windows runner record](windows-runner.md) describes the input and
  the owner-assisted file selection.
  Playback instrumentation measured submissions, paints and queue
  occupancy. Physical presentation and audible output were unmeasured.
- Other mappers, mapper 66, additional peripherals,
  PAL, and analog hardware behavior remain outside the development scope.
