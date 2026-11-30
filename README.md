# SD-NES-Libretro

SD-NES-Libretro emulates the North American NTSC NES with a portable C17
core, a standard Libretro interface, and a small Windows desktop app.
It is the third project in the Software-Defined Nintendo Entertainment
System family, built to be played, read, and studied.

**[Latest release](https://github.com/bobapplemac/sd-nes-libretro/releases/latest) · [Windows setup](#play-on-windows) · [Standalone core](#use-a-libretro-frontend) · [Build from source](docs/build.md)**

![The SD-NES-Libretro Windows app rendering the original Orbit demonstration, a teal ringed planet over a star field](docs/media/windows-orbit-demo.jpg)

*The Windows app running Orbit, an original [NES demonstration](docs/media/make-orbit-demo.py) created for this screenshot.*

## Play on Windows

1. Download the **Windows x64 desktop** ZIP from the latest release.
2. Extract the entire ZIP and run **SDNES.exe**. The package includes its
   .NET Desktop runtime and SDL3.
3. Choose **File → Open ROM** or press **Ctrl+O** to open your own `.nes`
   image. You can also pass the ROM path to `SDNES.exe` on the command line.

| NES control | Port 1 default | Port 2 default |
| --- | --- | --- |
| D-pad | Arrow keys | W, S, A, D |
| A / B | X / Z | G / F |
| Select / Start | Backspace / Enter | R / T |

The first two SDL gamepads are assigned to the two controller ports.
Use **Settings → Controller bindings** to customize either port and
**Settings → Audio** for volume. **View** provides integer scaling, aspect
correction, fullscreen, and three selectable palettes. Persune 2C02G (US)
is selected by default.

**Ctrl+P** pauses or resumes, **Ctrl+R** resets, and **F11** toggles
fullscreen. **Escape** exits fullscreen. **F5** saves one state per ROM,
and **F8** restores it. Supported battery-backed cartridges also save
their in-game progress. Both are stored under
`%LOCALAPPDATA%/SDNES-Libretro`. Loading a save state restores the
cartridge RAM contents from the snapshot. [Windows runner guide](docs/windows-runner.md)

## Use a Libretro frontend

Download the **Windows x64 standalone core** ZIP and extract it. Load
`sd_nes_libretro.dll` as a local core in a compatible 64-bit Libretro
frontend, then load your `.nes` image. The frontend manages controls,
audio and video, battery saves, and save-state files. The included
`sd_nes_libretro.info` is available for frontends that use core-info
metadata. The core requires no SDL, .NET, or firmware.

## Supported systems and cartridges

**Windows x64** is the qualified build and runtime platform. The native
core is designed to build on Linux with Clang, LLD, CMake, and Ninja.
Linux build and runtime qualification remain pending. The companion
uses Windows Forms.

| Mapper | Supported boards and image formats |
| --- | --- |
| NROM (0) | NROM-128 and NROM-256, horizontal or vertical mirroring, in iNES or NES 2.0 |
| MMC1 (1) | NES 2.0 SEROM, SLROM, SKROM |
| MMC3 (4) | NES 2.0 TLROM, TSROM, TKROM, TGROM with qualified standard or alternate IRQ behavior |

The 1.0 scope covers NTSC NES-CPU-07 behavior and two standard controllers.
PAL, Zapper, other peripherals, and additional cartridge hardware are
outside that scope. The core rejects unsupported or ambiguous boards.
The ZIPs include no games. [Board details and qualification](docs/qualification.md)

## The SD-NES family

- [SD-NES](https://github.com/bobapplemac/sd-nes) is the canonical,
  human-readable C# simulation of digital NES hardware at clock-edge resolution.
- [SD-NES-Turbo](https://github.com/bobapplemac/sd-nes-turbo) is the
  real-time C# derivative, using simpler software representations while
  preserving the canonical behavior and timing.
- **SD-NES-Libretro** ports Turbo to C17. The native engine in
  [src/core](src/core) owns the emulated machine. The adapter in
  [src/libretro](src/libretro) provides the standard ABI. The optional
  [Windows app](src/runner) loads the same DLL, using WinForms for the window
  and SDL3 for audio and gamepads.

The core achieved **147/147 on AccuracyCoin with zero skips** and passed
**2,560,000** CPU-vector scenarios. Differential tests compare timed bus
transactions and machine state against pinned builds of SD-NES and Turbo
at four startup alignments. The records include exact video and audio
comparisons and known RP2C02G OAM uncertainties. These results describe
the tested software and hardware scope. [Qualification and limitations](docs/qualification.md)

## License and credits

SD-NES-Libretro and the inherited SD-NES sources are MIT licensed.
Thanks to the Libretro and SDL contributors, Persune for the RGB presets,
and the authors of AccuracyCoin, SingleStepTests, Blargg's test ROMs,
and Holy Mapperel. [Project license](LICENSE) · [Libretro notice](third_party/libretro/LICENSE) · [Palette sources and license](third_party/persune/README.md)
