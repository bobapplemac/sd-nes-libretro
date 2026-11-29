# MMC1 qualification

The C17 mapper derives from canonical SD-NES
`e56d3e8b4f19fa75186abf388a6c1c3268431e86` and SD-NES-Turbo
`5e7f0c6fe9bd1a93d8be365a65815ff966230f2c`. The
[canonical board record](https://github.com/bobapplemac/sd-nes/blob/e56d3e8b4f19fa75186abf388a6c1c3268431e86/docs/Hardware/Mmc1Expansion.md)
describes the evidence for the admitted NES 2.0 configurations.

- SEROM uses explicit submapper 5, fixed 32 KiB PRG ROM, and 16 KiB banked
  CHR ROM.
- SLROM and SKROM use submapper 0 with 128 or 256 KiB PRG ROM and
  power-of-two CHR ROM between 8 and 128 KiB. SKROM declares 8 KiB
  of nonvolatile PRG RAM. SLROM declares no RAM.

The mapper samples CPU data at the close of the M2 write window. Its
register state and PRG RAM survive console warm reset. Legacy mapper 1
headers and configurations outside those listed above are rejected.
Boot behavior uses deterministic register initialization. The package has
one commercial SEROM fixture, with banked SLROM/SKROM exercised by authored
cases.

## Windows x64 results

- All three implementations agreed on 492 Tetris checkpoints through
  transition 8,000,000 across the four startup alignments. Records cover
  timed CPU and PPU activity, interrupts, memory effects, digital pixels
  and DAC levels.
- Archived canonical and Turbo revisions and the native accelerated
  engine produced identical digital video records and exact 48 kHz WAV
  bytes through transition 8,040,670 at the four alignments. See the
  [fixture hashes](reference-baseline.md#local-rom-identities) for the owner's
  NES 2.0 Tetris image.
- Each implementation produced the same cold-boot frame 11, spanning
  transitions 7,147,368–7,801,408 inclusive. Its opaque ARGB SHA-256 is
  `21bde9c0a6e17625b0d2fffdb7ee36a31a5cd431a4ff0c00f59d7994b026f2b4`.
- All six native CTests passed in Debug, Release and ASan/UBSan. The
  independent DLL host checked a real guest RMW write, PRG banking, both
  ends of the standard save-RAM span, reset, unload, and clean reload. The
  runner's headless test used the production cartridge lifecycle and
  storage with the actual DLL to verify two game changes and restoration
  after disposing and reopening the session.
- The native NROM regression matched all 588 historical checkpoints and
  all exact A/V and commercial capture hashes. All 2,560,000 CPU vectors,
  the eight applicable Blargg ROMs, and full native AccuracyCoin
  (147/147 with zero skips) passed. Clang static analysis of the changed
  core and adapter reported zero findings.

## Reproduce the mapper comparison

```powershell
$c = 'e56d3e8b4f19fa75186abf388a6c1c3268431e86'
$t = '5e7f0c6fe9bd1a93d8be365a65815ff966230f2c'
$rom = 'roms/Tetris (USA).nes'
$replay = "out/mapper-replay/$c-$t"
tests/Replay-References.ps1 -Canonical $c -Turbo $t -MapperWorkload $rom -AudioVideo
python tests/compare_board.py out/clang-Release/board_probe.exe --workload $rom --edges 8000000 `
    --canonical "$replay/canonical-build/bin/Differential/release/SDNES.Core.Tests.dll" `
    --turbo "$replay/turbo-build/bin/Differential/release/SDNES.Core.Tests.dll"
python tests/compare_av.py out/clang-Release/av_probe.exe --workload $rom `
    --canonical "$replay/canonical-av.txt" --turbo "$replay/turbo-av.txt"
```
