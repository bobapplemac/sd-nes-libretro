# v1.0.0 verification record

The [v1.0.0 tag](https://github.com/bobapplemac/sd-nes-libretro/tree/v1.0.0)
identifies the release source. The Windows x64 build used a fresh export
of the tracked source and separate Debug, Release, and sanitizer build
directories. The binaries and ZIP contents were verified after extraction
into a separate directory.

## Build and artifact identity

| Component | Qualified version |
| --- | --- |
| Host | Windows 11 Education x64, build 26200 |
| Native compiler and linker | LLVM-MinGW UCRT 20261117, Clang/LLD 23.1.6 |
| Build system | CMake 4.4.4 and Ninja 1.13.2 |
| .NET | SDK 10.0.401, self-contained .NET and Windows Desktop 10.0.12 |
| SDL | SDL3 3.4.20, official Windows x64 distribution |

The portable native Release used `-O3` and ThinLTO. Debug used `-O0 -g`,
and the sanitizer build enabled AddressSanitizer and UndefinedBehaviorSanitizer.
See the [build guide](build.md) and [dependency pins](windows-runner.md).

| Artifact | Bytes | SHA-256 |
| --- | ---: | --- |
| `sd-nes-libretro-v1.0.0-windows-x64.zip` | 52,767,045 | `ed7b5cb1840f2362a4dbd08982972354df22ae43d0bcf63009fb1ab1cb8a1042` |
| `sd-nes-libretro-core-v1.0.0-windows-x64.zip` | 60,909 | `b41ca2602342d993843ae108c2702d9cf2e83be17570631c5a332bdf6377d9f8` |
| `SHA256SUMS.txt` | 217 | `27ad35211b150032e22df38d4e0b4d9faf184132b6679d2fcd6b9556d17d9f84` |

Both ZIPs contain the same `sd_nes_libretro.dll`, SHA-256
`fb2f97cc34335300c42ba59abdb83c59d0c218492e061c46e480f366736a90dc`.
The core exports 25 standard Libretro symbols and imports only Windows
system services and the Universal CRT. The extracted app loaded its
bundled .NET runtime, SDL3, and this DLL from its own directory. Both
packages included the applicable notices. The packaged files were checked
for build symbols, ROM and save files, and workstation source paths.

## Repeat qualification

| Test | Result |
| --- | --- |
| Native CTest | 7/7 in each of Debug, Release, and ASan/UBSan |
| Pinned SingleStepTests | 2,560,000 CPU scenarios across all 256 opcodes |
| AccuracyCoin | 147/147, zero skips, result page SHA-256 `124274efa1417246fe56520954158b0e833417009e37b6793e43ebe2890f0846` |
| Blargg and Holy Mapperel | Eight CPU/APU timing fixtures, six MMC3 IRQ fixtures, and four mapper board fixtures passed |
| Differential | 588 NROM, 492 MMC1, and 1,472 MMC3 checkpoints matched both pinned references across four startup offsets. Exact digital video records, WAV bytes, and NROM RGB frame hashes matched. The NROM comparator detected the injected input change at transition 1,387,248. |
| Independent Libretro host | Extracted standalone DLL passed negotiation, input, frame and audio delivery, reset, mapper RAM, and deterministic save-state replay with authored fixtures and all five local ROMs |
| Runner integration | Extracted app passed WinForms input, per-ROM save states across sessions, battery save on game change and close, palette selection, and SDL virtual controller tests for both ports |
| Foreground runner | On the extracted app, Enter started World 1-1 and X jumped. F5 saved gameplay, Ctrl+R returned to the title, and F8 restored the game. Fullscreen and restoration, both controller settings, volume persistence, the About version, and loading Tetris through the Windows picker were observed. |

The qualified scope is North American NTSC, standard controllers, and the
specific [NROM, MMC1, and MMC3 boards](qualification.md#supported-boards-and-sources).
The [reference baseline](reference-baseline.md), [MMC1](mmc1.md), and
[MMC3](mmc3.md) records specify reference commits, fixture identities,
coverage and hardware uncertainties.

Windows 11 x64 is the foreground qualification platform. Existing Linux
environments were checked for a ready Clang/LLD/CMake/Ninja toolchain.
Linux build and runtime qualification remain pending. A physical
controller was unavailable, and playback telemetry measured audio
submission and queue behavior. Physical audio output was unmeasured.
