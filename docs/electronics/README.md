# Electronics documents — HELIOS 1

| File | What it is |
|---|---|
| [HEL1-ELEC-002_RevC4_EN.pdf](HEL1-ELEC-002_RevC4_EN.pdf) / [.docx](HEL1-ELEC-002_RevC4_EN.docx) | **HEL1-ELEC-002 Rev C.4**, English: channel list, DAQ map, pin map, outputs, inputs, safety chain and watchdog, checkout step 7, open items |
| [HEL1-ELEC-002_RevC4_AZ.pdf](HEL1-ELEC-002_RevC4_AZ.pdf) / [.docx](HEL1-ELEC-002_RevC4_AZ.docx) | The same in Azerbaijani (Azərbaycanca) |
| [HEL1-ELEC-002_RevC4_EN.md](HEL1-ELEC-002_RevC4_EN.md), [HEL1-ELEC-002_RevC4_AZ.md](HEL1-ELEC-002_RevC4_AZ.md) | The source of both: edit these, then rebuild. They read well on GitHub too |
| [fig_watchdog_EN.svg](fig_watchdog_EN.svg), [fig_watchdog_AZ.svg](fig_watchdog_AZ.svg) (+ .png) | Figure 1, the watchdog path |
| [original/HEL1-ELEC-002_RevC_EN.pdf](original/HEL1-ELEC-002_RevC_EN.pdf) | Rev C as the team sent it (10 Dec 2026), kept for the record |
| [original/HEL1-ELEC-001_RevA_EN.md](original/HEL1-ELEC-001_RevA_EN.md) ([.docx](original/HEL1-ELEC-001_RevA_EN.docx)) | **Archived:** HEL1-ELEC-001 Rev A (5 Nov 2026), the first design sheet. Only §8 sequence, §9 safety layers and §10 are still in force; each section says what replaced it |
| [original/HEL1-ELEC-002_RevA_EN.md](original/HEL1-ELEC-002_RevA_EN.md) ([.docx](original/HEL1-ELEC-002_RevA_EN.docx)) | **Archived:** HEL1-ELEC-002 Rev A (11 Nov 2026). §4 battery and pre-charge, §5.3–5.5 and §7 cables are still in force; the rest is replaced by Rev C.4 |

Rev C.4 (11 Dec 2026) replaces Rev C, C.1, C.2 and C.3, and §5.2 and
§6.2–6.6 of HEL1-ELEC-002 Rev A (11 Nov 2026); it adds step 7 to §7.5. What
changed from Rev C to C.4 is in §0.2 of the document. It matches wiring
schematic Rev B.4 (B.5 of 15 Dec changes no pin or channel, see §11 items 17, 18) and PCU software v0.9.6 to v0.9.16 (v0.9.7 to v0.9.16 change no pin
or channel; v0.9.11 and v0.9.13 each add one settings key,
`stop.contactor_open_ms` and `count.check_hold_ms`).

The `.md` copies of the two Rev A files carry a status note under each
section (in force, partly, superseded, with a link to what replaced it). Where
the code differs from a section still in force, see D1–D9 in
[TRACEABILITY.md](../TRACEABILITY.md#differences-from-rev-a).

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
