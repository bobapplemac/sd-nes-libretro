# Build and package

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

## Package the Windows release

Install the .NET 10 SDK and obtain SDL3 3.4.20 using the hashes in the
[Windows runner guide](windows-runner.md). Run the following from PowerShell
7 on Windows x64 after building the Release core.

```powershell
./tools/Package-Release.ps1 -Core out/release/sd_nes_libretro.dll -Output dist/release
```

Supply an empty output directory. The script makes a self-contained
desktop ZIP, a standalone core ZIP, and a SHA-256 manifest. Restore uses
the pinned .NET 10.0.12 runtime packs from the local NuGet cache or
nuget.org. The desktop package includes their licenses and notices.
The native ABI version string, app metadata, core info and archive names
read the root [VERSION](../VERSION) file. Bump that file for a new release
and create a matching Git tag after qualifying the packages.

The two ZIPs support different audiences. The desktop ZIP includes the
app, core, SDL3, and .NET runtime. The standalone ZIP contains the same
native DLL, its optional core-info file, and notices. Use the README text
files inside each ZIP for quick-start instructions.
