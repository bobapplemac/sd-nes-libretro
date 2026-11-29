# SD-NES-Libretro

SD-NES-Libretro is a C17 port in development for the NTSC NES-CPU-07. The
current native target contains the NROM cartridge loader and address
mapping, bus resolution, SRAM, controllers and console reset. To reproduce
the reference replay and see the qualification status,
read the [reference baseline](docs/reference-baseline.md).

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
no ROMs, reference checkouts or managed runtime.

The C cartridge code is derived from Andrew Moore's MIT-licensed SD-NES
and SD-NES-Turbo. See [LICENSE](LICENSE) and the exact source references in
the [baseline record](docs/reference-baseline.md).
