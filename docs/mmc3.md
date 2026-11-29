# MMC3 qualification

The native mapper derives from canonical SD-NES
`b15e82062ca6e4de171f6ddbca613057151de962` and SD-NES-Turbo
`e3058608ffc8813fc22a3ca6ba6c184f5169ba82`.
The [canonical hardware record](https://github.com/bobapplemac/sd-nes/blob/b15e82062ca6e4de171f6ddbca613057151de962/docs/Hardware/Mmc3Expansion.md)
documents the board and chip evidence, including Sharp and NEC MMC3B
specimens with the same Super Mario Bros. 3 payload and a matching MMC3C
specimen for Kirby’s Adventure. The core follows the explicit NES 2.0
submapper for IRQ behavior.

| Board | PRG RAM | Pattern memory |
| --- | --- | --- |
| TLROM | None | 8–256 KiB power-of-two CHR ROM |
| TSROM | 8 KiB volatile | 8–256 KiB power-of-two CHR ROM |
| TKROM | 8 KiB nonvolatile | 8–256 KiB power-of-two CHR ROM |
| TGROM | None | 8 KiB volatile CHR RAM |

Each board has 128, 256, or 512 KiB PRG ROM. Submapper 0 selects the
normal IRQ behavior and submapper 4 selects the alternate zero-latch
behavior. PRG RAM enable and write protection are enforced. The counter
qualifies PPU A12 rises with three falling M2 edges while A12 is low,
including when the PPU changes address during blanking. The CPU samples
the cartridge IRQ alongside its APU sources at cycle close.

NES 2.0 explicitly identifies the board memory. Legacy mapper 4 headers,
hardwired and four-screen variants, MMC6, MC-ACC, other submappers and
wider CHR RAM are rejected. The rare repeated-`$C001` hardware case from
Blargg’s documentation remains outside the model.

## Independent fixtures and local boot

All three implementations passed six Blargg `mmc3_test_2` singles,
including both IRQ versions, and four Holy Mapperel v0.02 fixtures.
Holy Mapperel exercises MMC3 TLROM/TGROM and MMC1 SLROM/SKROM boards.
The [fixture runner](../tests/run_mapper_validation.py) pins each
original file SHA-256 and creates temporary NES 2.0 TSROM copies of the
older Blargg tests. It repeats their four PRG banks and supplies reset
code in erased ROM that enables RAM and selects the initial bank.
The suite leaves the test routines and their assertions intact.
[Blargg fixture archive revision](https://github.com/christopherpow/nes-test-roms/tree/97720008e51db15dd281a2a1e64d4c65cf1bca4c/mmc3_test_2) · [Holy Mapperel v0.02, zlib license](https://github.com/pinobatch/holy-mapperel/releases/tag/v0.02)

Both local games reached the same first complete nonuniform frame
at offset 0. The [ROM identity table](reference-baseline.md#local-rom-identities)
has the exact owner-provided headers and hashes.

| Local game | Frame | Inclusive transition range | Opaque ARGB SHA-256 |
| --- | ---: | --- | --- |
| Super Mario Bros. 3 USA Rev 1 | 11 | 7,147,384–7,801,424 | `91d728b5ff3570b79e0b6b79d5ecf86157bebcff9acffd3371020d6b7df4492f` |
| Kirby’s Adventure USA Rev 1 | 7 | 4,288,440–4,942,480 | `2f725824fb1fef721d0bfe21943b2bf15d40b6dc473307b0c043ef5d40fcfcb6` |

The three-way comparison checked 1,472 checkpoints through 12 million
master transitions for both titles at offsets 0, 2, 4, and 6.
It includes raw PPU A12 and cartridge IRQ transitions, PRG RAM contents,
CPU and PPU traffic, digital pixels, and DAC levels. Exact timestamped
digital video records and 48 kHz WAV bytes also matched both archived
references at all four offsets through transition 12,001,000.

## Reproduce

```powershell
python tests/run_mapper_validation.py out/clang-Release/rom_validation.exe `
    --blargg-mmc3 .deps/validation/mmc3-test-2 `
    --holy-mapperel .deps/validation/holy-mapperel-release/testroms

$c = 'b15e82062ca6e4de171f6ddbca613057151de962'
$t = 'e3058608ffc8813fc22a3ca6ba6c184f5169ba82'
$rom = 'roms/Super Mario Bros. 3 (USA) (Rev 1).nes'
$replay = "out/mapper-replay/$c-$t"
tests/Replay-References.ps1 -Canonical $c -Turbo $t -MapperWorkload $rom -AudioVideo -Batches 1000
python tests/compare_board.py out/clang-Release/board_probe.exe --workload $rom --edges 12000000 `
    --canonical "$replay/canonical-build/bin/Differential/release/SDNES.Core.Tests.dll" `
    --turbo "$replay/turbo-build/bin/Differential/release/SDNES.Core.Tests.dll"
python tests/compare_av.py out/clang-Release/av_probe.exe --workload $rom --batches 1000 `
    --canonical "$replay/canonical-av.txt" --turbo "$replay/turbo-av.txt"
```

Repeat the replay and comparisons with the local Kirby image. The two
reports produced by the replay script refer to its most recent workload.
