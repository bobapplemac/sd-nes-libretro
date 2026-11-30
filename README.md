# SD-NES-Libretro

SD-NES-Libretro is a C17 NTSC NES-CPU-07 emulator derived from SD-NES-Turbo.
The native engine and standard Libretro library support the qualified
NROM-128 and NROM-256 iNES and NES 2.0 boards with horizontal or vertical
mirroring, plus qualified NES 2.0 configurations for MMC1 and MMC3.
The [qualification summary](docs/qualification.md) lists supported boards,
source revisions, Windows x64 results and remaining review items.

## Windows companion

Build the Release core, then package the .NET 10 WinForms runner with
`tools/Package-Runner.ps1`. The [Windows runner guide](docs/windows-runner.md)
lists the pinned SDL3 download, controls, local storage and playback results.
The runner and Libretro core default to Persune 2C02G (US). Choose another
preset in the runner's **View → Color palette** menu or in the host's core
options.
Use **Emulation → Save State** (F5) and **Load State** (F8) for one
persistent quick-save slot per ROM. Other Libretro frontends can use their
own save-state menus with the core's standard serialization API.

## Build and test the native code

Use CMake 3.25 or newer, Ninja, Clang and LLD. On Windows x64, use the
[LLVM-MinGW UCRT x86-64 build](https://github.com/mstorsjo/llvm-mingw/releases/tag/20261117).
The verified archive `llvm-mingw-20261117-ucrt-x86_64.zip` has SHA-256
`4d002e330a0f703625aa5ccbc37e96f8f824413e163bfc7336774aabd2c3a412`.
Put its `bin` and the CMake and Ninja binaries on PATH. Linux uses native
Clang and LLD. The same commands apply, with Linux build and runtime
qualification still pending.

```sh
cmake -S . -B out/release -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release
cmake --build out/release --verbose
ctest --test-dir out/release --output-on-failure
```

Use a separate build directory for `Debug` or for Debug with
`-DSDNES_SANITIZE=ON`. When running the Windows sanitizer build, keep the
LLVM-MinGW binaries on PATH for the sanitizer runtime. Native builds require
no ROMs, reference checkouts or managed runtime. The shared library is
`sd_nes_libretro.dll` on Windows and `sd_nes_libretro.so` on Linux.
The native CTests include a standalone host that opens this library and
resolves its exported API at runtime.

The optional full CPU vector test takes the native `cpu_vectors` executable
and directory containing the pinned `nes6502/v1` JSON files. Use the exact Git
blob bytes. On Windows, disable CRLF conversion when checking out the corpus.

```sh
python tests/run_cpu_vectors.py out/release/cpu_vectors.exe .deps/65x02/nes6502/v1
```

The sources derive from Andrew Moore's MIT-licensed SD-NES and SD-NES-Turbo.
See [LICENSE](LICENSE) and the exact source references in the
[baseline record](docs/reference-baseline.md). The Libretro adapter uses the
official MIT-licensed [Libretro header](third_party/libretro/LICENSE).
The [Persune RGB presets](third_party/persune/README.md) are MIT-0.
