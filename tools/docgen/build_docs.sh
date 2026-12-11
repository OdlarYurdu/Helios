#!/usr/bin/env bash
# Rebuild HEL1-ELEC-002 (EN + AZ, revision in $rev): figure, channel tables from
# channels.cpp, Word and PDF. Needs python3, node + the 'docx' npm package,
# LibreOffice (soffice) and, for the figure PNGs, node + playwright/chromium
# (or convert the SVGs with any tool). Run from anywhere.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
d="$root/docs/electronics"
rev=RevC2   # file names HEL1-ELEC-002_${rev}_EN/AZ; the header text comes from the name
python3 "$root/tools/docgen/watchdog_figure.py"
python3 "$root/tools/docgen/channel_table.py" --fill "$d"/HEL1-ELEC-002_${rev}_EN.md "$d"/HEL1-ELEC-002_${rev}_AZ.md
if node -e "require('playwright')" 2>/dev/null; then
  node -e "
const { chromium } = require('playwright');
(async () => {
  const b = await chromium.launch();
  const p = await b.newPage({ deviceScaleFactor: 2.5, viewport: { width: 1000, height: 440 } });
  for (const l of ['EN', 'AZ']) {
    await p.goto('file://$d/fig_watchdog_' + l + '.svg');
    await p.screenshot({ path: '$d/fig_watchdog_' + l + '.png' });
  }
  await b.close();
})();"
fi
for l in EN AZ; do
  node "$root/tools/docgen/md2docx.js" "$d/HEL1-ELEC-002_${rev}_$l.md" "$d/HEL1-ELEC-002_${rev}_$l.docx"
  zip -dq "$d/HEL1-ELEC-002_${rev}_$l.docx" '*/' 2>/dev/null || true
done
(cd "$d" && soffice --headless --convert-to pdf HEL1-ELEC-002_${rev}_EN.docx HEL1-ELEC-002_${rev}_AZ.docx >/dev/null)
ls -l "$d"
