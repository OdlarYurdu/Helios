# Electronics documents — HELIOS 1

| File | What it is |
|---|---|
| [HEL1-ELEC-002_RevC4_EN.pdf](HEL1-ELEC-002_RevC4_EN.pdf) / [.docx](HEL1-ELEC-002_RevC4_EN.docx) | **HEL1-ELEC-002 Rev C.4**, English: channel list, DAQ map, pin map, outputs, inputs, safety chain and watchdog, checkout step 7, open items |
| [HEL1-ELEC-002_RevC4_AZ.pdf](HEL1-ELEC-002_RevC4_AZ.pdf) / [.docx](HEL1-ELEC-002_RevC4_AZ.docx) | The same in Azerbaijani (Azərbaycanca) |
| [HEL1-ELEC-002_RevC4_EN.md](HEL1-ELEC-002_RevC4_EN.md), [HEL1-ELEC-002_RevC4_AZ.md](HEL1-ELEC-002_RevC4_AZ.md) | The source of both: edit these, then rebuild. They read well on GitHub too |
| [fig_watchdog_EN.svg](fig_watchdog_EN.svg), [fig_watchdog_AZ.svg](fig_watchdog_AZ.svg) (+ .png) | Figure 1, the watchdog path |
| [original/HEL1-ELEC-002_RevC_EN.pdf](original/HEL1-ELEC-002_RevC_EN.pdf) | Rev C as the team sent it (10 Dec 2026), kept for the record |

Rev C.4 (11 Dec 2026) replaces Rev C, C.1, C.2 and C.3, and §5.2 and
§6.2–6.6 of HEL1-ELEC-002 Rev A (11 Nov 2026); it adds step 7 to §7.5. What
changed from Rev C to C.4 is in §0.2 of the document. It matches wiring
schematic Rev B.4 and PCU software v0.9.6 to v0.9.8 (v0.9.7 and v0.9.8 change no pin,
channel or settings key).

Only the English original of Rev C is kept: the Azerbaijani text of today's
revision is `HEL1-ELEC-002_RevC4_AZ`, which is the one to use.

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
