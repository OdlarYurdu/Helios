# Electronics documents — HELIOS 1

| File | What it is |
|---|---|
| [HEL1-ELEC-002_RevC1_EN.pdf](HEL1-ELEC-002_RevC1_EN.pdf) / [.docx](HEL1-ELEC-002_RevC1_EN.docx) | **HEL1-ELEC-002 Rev C.1**, English: channel list, DAQ map, pin map, outputs, inputs, safety chain and watchdog, checkout step 7, open items |
| [HEL1-ELEC-002_RevC1_AZ.pdf](HEL1-ELEC-002_RevC1_AZ.pdf) / [.docx](HEL1-ELEC-002_RevC1_AZ.docx) | The same in Azerbaijani (Azərbaycanca) |
| [HEL1-ELEC-002_RevC1_EN.md](HEL1-ELEC-002_RevC1_EN.md), [HEL1-ELEC-002_RevC1_AZ.md](HEL1-ELEC-002_RevC1_AZ.md) | The source of both: edit these, then rebuild. They read well on GitHub too |
| [fig_watchdog_EN.svg](fig_watchdog_EN.svg), [fig_watchdog_AZ.svg](fig_watchdog_AZ.svg) (+ .png) | Figure 1, the watchdog path |
| [original/HEL1-ELEC-002_RevC_EN.pdf](original/HEL1-ELEC-002_RevC_EN.pdf) | Rev C as the team sent it (10 Dec 2026), kept for the record |

Rev C.1 replaces §5.2 and §6.2–6.6 of HEL1-ELEC-002 Rev A (11 Nov 2026) and
adds step 7 to §7.5. What changed from Rev C is in §0.2 of the document.

## Rebuild

```bash
tools/docgen/build_docs.sh
```

It draws the figure, fills the 78-channel table from
`common/src/channels.cpp` (so the document always matches the code), writes
the Word files and converts them to PDF. Needs python3, node with the `docx`
package (`npm install docx`), LibreOffice and, for the figure PNGs,
Playwright with Chromium.

When a pin, channel or part changes: change the code / schematic first, then
the `.md` files, then rebuild. The pin map must match `firmware/src/pins.h`
and sheet PCU of `hardware/wiring/`.
