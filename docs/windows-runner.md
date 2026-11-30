# Windows companion

SDNES.exe uses WinForms for the window and viewport, loads the standard
Libretro DLL from its application directory, and uses SDL3 for audio and
gamepads. Native callbacks stay on the WinForms thread. The viewport copies
one XRGB8888 image per core frame. SDL receives one batch of signed 16-bit
48 kHz stereo PCM per frame. A small SDL queue correction compensates for
host audio-clock drift after PCM generation.

## Build and run

The [public desktop ZIP](https://github.com/bobapplemac/sd-nes-libretro/releases/latest)
includes the .NET runtime. Extract all files and run `SDNES.exe`.
For a self-contained ZIP built from source, see the [build guide](build.md).

Install the Windows x64 .NET 10 SDK to build and the Windows Desktop Runtime
10 to run a framework-dependent package. The tested versions are SDK 10.0.401
and Windows Desktop Runtime 10.0.12. Build the native Release DLL first.

Use the upstream SDL3 3.4.20 archive
`SDL3-3.4.20-win32-x64.zip`, SHA-256
`368bed8b24e44ad9ea372990814f2343fcfb9e468abb7f8f4a3bc146c7304752`.
Extract its DLL and license to `.deps/sdl3-3.4.20` or pass their location with
`-SdlDirectory`. The packager checks both files and copies the dependency
notices. [SDL 3.4.20 release](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.20)

```powershell
./tools/Package-Runner.ps1 -Core out/release/sd_nes_libretro.dll
./dist/win-x64/SDNES.exe 'C:/path/to/local/game.nes'
```

The default package is `dist/win-x64`. Copy the whole directory to move the
application. Double-click SDNES.exe or supply a ROM path. Use **File → Open
ROM…** (Ctrl+O), Ctrl+P to pause or resume, Ctrl+R to reset, F11 to enter
fullscreen, and Escape to restore the window. **Settings** opens separate
dialogs for controller bindings and volume. Ctrl+M toggles mute. The
first keyboard defaults are X/Z for A/B, Backspace/Enter for Select/Start,
and the arrow keys. The first two SDL gamepads fill the two controller
ports. Keyboard and gamepad mappings apply independently to each port.

Use **Emulation → Save State** (F5) to save the current game and **Load
State** (F8) to restore it and resume play. Each ROM has one quick-save slot
under `%LOCALAPPDATA%/SDNES-Libretro/states`. Saving again replaces that
slot. Slots are keyed by the full ROM SHA-256 and survive an app restart.
A save state restores cartridge RAM as it was when saved, including
battery-backed RAM. The restored battery data is written through the
normal battery-save path on game switch or exit.

**View → Color palette** offers Persune 2C02G (US), SD-NES, and Persune
GV-USB2 (NTSC-M). The first is the default in both the runner and the core.
The runner uses the core's advertised options and saves the selected preset
with the other preferences. Changes appear on the next emulated frame.
[Persune palette sources and license](../third_party/persune/README.md)

Preferences are stored under `%LOCALAPPDATA%/SDNES-Libretro`. When the loaded
core exposes battery RAM, the runner saves it to a file keyed by the full
image SHA-256 before switching ROMs or closing. It replaces the save only
after flushing the new contents. A size mismatch is reported before play.
SKROM (MMC1) and TKROM (MMC3) each expose 8 KiB of save RAM. Runner
integration tests switch between the two boards, save through the same
code path used at window close, then open new sessions and verify that
each image has its own persistent save. The standalone Libretro host
also verifies that TSROM's volatile RAM is absent from the save region.

## Windows x64 playback evidence

A temporary package outside the source tree ran local Super Mario Bros.
with the Release DLL and SDL3 3.4.20. The 30.015-second run submitted 1,806
video frames, drew on 1,782 viewport paint calls, and supplied 1,442,425
stereo sample frames. The average submission rate was 60.14 fps against
60.10 fps nominal. The first core frame arrived 289 ms after managed entry.
Core calls and their synchronous callbacks used 16.05 seconds of elapsed
time. Total process CPU time was 21.08 seconds.

The queued input peaked at 4,018 stereo sample frames, about 83.7 ms.
The run recorded zero empty-queue observations, overflow resets, and
timer catch-up limit hits. This measures app submissions, paint calls,
and sampled software queue occupancy. Actual monitor presentation and
audible device output were outside the measurement.

The Windows session showed the game viewport, pause title change,
fullscreen and restoration, the ROM picker, and the corrected controller
dialog. Keyboard remapping from X to K was confirmed in the dialog.
The available host reported zero connected physical gamepads.
`tests/RunnerMedia` exercised the same SDL gamepad source with two virtual
devices, including remapping, independent disconnect and hotplug. The final
mapper-enabled package was also built outside the repository and its DLL
was exercised by the standalone Libretro host. The paced game session
above used the qualified NROM development package.

The final package was also tested with its actual WinForms form kept
hidden. The test delivered a synthetic Enter press and release before
the next frame, verified that the guest read Start, and checked that
both switching games and the form's close handler saved the guest's
byte to disk. This exercises the WinForms handlers and the standard
Libretro input callbacks.

A separate foreground session exercised a fresh copy of the mapper-enabled
Windows x64 package with default controls. Injected Windows keystrokes
started Super Mario Bros. World 1-1 with Enter and made Mario visibly jump
with X. The runner recorded three keyboard input samples. Ctrl+O opened the
Windows NES image picker. The owner selected a local Tetris image in the
dialog, and the same window switched its title and displayed a running
Tetris game. The application closed normally and wrote its playback report.

The palette-enabled package ran from a temporary directory outside the
checkout. Its View menu showed all three presets with Persune 2C02G (US)
checked. Choosing Persune GV-USB2 (NTSC-M) visibly changed the viewport
and saved the selection on normal close. The packaged-form test checks
both the menu checkmark and the viewport RGB value before and after a live
switch, then verifies they are restored in a new form. The independent
Libretro host checks the default in all three software pixel formats,
live changes, unknown-option fallback, and identical PCM with SD-NES and
the default.

To run those checks, build the test project in its own artifact
directory and copy the package's two native DLLs beside the test DLL.
The test creates authored ROMs and disposable saves under a fresh directory.

```powershell
dotnet build tests/RunnerMedia/RunnerMedia.csproj -c Release --artifacts-path out/runner-test
$test = 'out/runner-test/bin/RunnerMedia/release'
$package = (Resolve-Path dist/win-x64).Path
Copy-Item -LiteralPath "$package/SDL3.dll","$package/sd_nes_libretro.dll" -Destination $test
$data = Join-Path (Resolve-Path out/runner-test).Path ([Guid]::NewGuid().ToString('N'))
$env:SDL_AUDIODRIVER = 'dummy'
dotnet "$test/RunnerMedia.dll" $data $package
```

For a repeatable local playback report, set `SDNES_PLAYBACK_REPORT` to an
output JSON path and `SDNES_PLAYBACK_SECONDS` to an optional observation
duration. Run the packaged EXE with a ROM path. `SDNES_RUNNER_DATA` selects
a separate local directory for preferences and any saves during testing.

## Warmed board throughput

The Windows x64 Release comparison uses the identical authored ROM and
accelerated board loop in each language. Each of three fresh processes
warms up for 768 million master transitions and measures 384 million at
PPU offset 0. Native uses Clang 23.1.6 `-O3` and ThinLTO. Turbo uses the
original `0a62dc87aa66dfcc60c7c75bb94f8fa09aae21e9` Release build.
The console rate is 42.95 million transitions/s.

| Workload | C median (range), Mtransitions/s | Turbo median (range), Mtransitions/s | C / Turbo thread CPU, median |
| --- | ---: | ---: | ---: |
| Rendering and pulse audio | 95.91 (93.24–95.95) | 86.46 (85.98–88.25) | 3.97 s / 4.44 s |
| Same with controller polling | 89.89 (87.31–91.41) | 81.28 (79.81–83.45) | 4.25 s / 4.72 s |

The C medians correspond to 223% and 209% of nominal board speed. The
table above records the NROM-only development build. A second comparison
used the same workloads and pinned Turbo revision after MMC1 and MMC3.

| Workload | Final C median (range), Mtransitions/s | Turbo median (range), Mtransitions/s | C / Turbo thread CPU, median |
| --- | ---: | ---: | ---: |
| Rendering and pulse audio | 88.14 (87.89–88.97) | 88.42 (86.00–92.34) | 4.34 s / 4.33 s |
| Same with controller polling | 79.74 (77.95–82.83) | 83.03 (81.28–83.56) | 4.81 s / 4.66 s |

The final native medians represent 205% and 186% of nominal board speed.
These comparisons measure simulated time advanced by the headless board.
The paced WinForms run includes frame conversion and host delivery.

```powershell
cmake -S . -B out/release -DSDNES_BUILD_BENCHMARKS=ON
cmake --build out/release --target core_benchmark
./benchmarks/Compare-CoreThroughput.ps1 -Native out/release/core_benchmark.exe
```
