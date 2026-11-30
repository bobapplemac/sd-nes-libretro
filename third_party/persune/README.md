# Persune RGB presets

Copyright 2024 Persune. Distributed under [MIT-0](LICENSE).

The two tables in `src/libretro/persune_palettes.h` derive from the same
Pally revision used by the SD-NES and SD-NES-Turbo desktops,
`bc3e51bd33440e8cc44cd2a8a0edf0f313af678e`. Each consecutive RGB byte
triple was encoded as an integer in `0xRRGGBB` order. Both original files
contain eight banks of 64 colors in NES emphasis-bit order.

| Preset | Pally source | Source SHA-256 |
| --- | --- | --- |
| Persune 2C02G (US) | [2C02G_U_wiki.pal](https://github.com/Gumball2415/pally/blob/bc3e51bd33440e8cc44cd2a8a0edf0f313af678e/docs/NESDev/2C02G_U_wiki.pal) | `4e1aad3f53a8385a4028383ef571a969f2255928e4d057fef7a29cb671a77430` |
| Persune GV-USB2 (NTSC-M) | [2C02G_aps_ela_NTSC_persune_GVUSB2_NTSC_M.pal](https://github.com/Gumball2415/pally/blob/bc3e51bd33440e8cc44cd2a8a0edf0f313af678e/docs/example_palettes/2C02G_aps_ela_NTSC_persune_GVUSB2_NTSC_M.pal) | `a1a51ee3465982e79488653b54c3a40c095ed9f316af69d5e72804ad68b10b94` |
