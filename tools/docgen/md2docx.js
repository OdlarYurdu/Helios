#!/usr/bin/env node
// Markdown -> Word (.docx) for the HELIOS 1 electronics documents.
//
//   node tools/docgen/md2docx.js docs/electronics/HEL1-ELEC-002_RevC2_EN.md out.docx
//
// Handles the subset these documents use: '#' title, '##' / '###' headings,
// paragraphs with **bold** and `code`, '-' bullets, '1.' numbered lists,
// pipe tables, '>' note boxes, ![caption](image.png) and
// <!-- pagebreak -->. Needs the 'docx' npm package (npm install docx).
'use strict';
const fs = require('fs');
const path = require('path');
const {
  Document, Packer, Paragraph, TextRun, Table, TableRow, TableCell, WidthType, ShadingType,
  AlignmentType, HeadingLevel, LevelFormat, ImageRun, Header, Footer, PageNumber, BorderStyle,
  PageBreak, TableLayoutType,
} = require('docx');

const [, , inPath, outPath] = process.argv;
if (!inPath || !outPath) {
  console.error('usage: md2docx.js IN.md OUT.docx');
  process.exit(2);
}
const src = fs.readFileSync(inPath, 'utf8');
const baseDir = path.dirname(inPath);
const lang = /_AZ\.md$/.test(inPath) ? 'AZ' : 'EN';

const FONT = 'Calibri';     // LibreOffice uses Carlito (same metrics, has the Azerbaijani ə)
const BODY = 22;            // 11 pt
const SMALL = 18;           // 9 pt in tables
const PAGE_W = 11906, MARGIN = 1134;   // A4, 2 cm margins
const CONTENT_W = PAGE_W - 2 * MARGIN; // 9638 dxa
const INK = '1F2933', ACCENT = '1F4E79', HEAD_FILL = 'DCE6F0', NOTE_FILL = 'F3F6F9';

// ---- inline: **bold**, `code` -------------------------------------------------
function runs(text, opts = {}) {
  const out = [];
  const re = /(\*\*[^*]+\*\*|`[^`]+`)/g;
  let last = 0, m;
  const size = opts.size || BODY;
  const push = (t, extra = {}) => {
    if (t) out.push(new TextRun({ text: t, font: FONT, size, bold: opts.bold, italics: opts.italics, color: opts.color, ...extra }));
  };
  while ((m = re.exec(text))) {
    push(text.slice(last, m.index));
    const tok = m[0];
    if (tok.startsWith('**')) push(tok.slice(2, -2), { bold: true });
    else push(tok.slice(1, -1), { font: 'Consolas', size: size - 2, color: '7A2E0E' });
    last = m.index + tok.length;
  }
  push(text.slice(last));
  return out;
}

// ---- tables -------------------------------------------------------------------
function splitRow(line) {
  return line.trim().replace(/^\|/, '').replace(/\|$/, '').split('|').map((c) => c.trim());
}
function plain(t) { return t.replace(/\*\*|`/g, ''); }

function table(lines) {
  const rows = lines.filter((l, i) => !(i === 1 && /^\|[\s|:-]+\|$/.test(l.trim()))).map(splitRow);
  const header = rows[0];
  const noHeader = header.every((c) => c === '');
  const body = noHeader ? rows.slice(1) : rows.slice(1);
  const ncol = header.length;
  // Column widths: every column gets room for its longest word (so no word is
  // broken), the rest of the page width is shared by the average text length.
  const CHAR = 100, PAD = 220;  // dxa per character at 9 pt, cell margins
  const minW = [], share = [];
  for (let c = 0; c < ncol; c++) {
    const cells = rows.map((r) => plain(r[c] || ''));
    const longestWord = Math.max(1, ...cells.map((t) => Math.max(0, ...t.split(/\s+/).map((w) => w.length))));
    minW.push(Math.min(longestWord * CHAR + PAD, 0.45 * CONTENT_W));
    share.push(cells.reduce((a, t) => a + t.length, 0) / cells.length + 1);
  }
  const minSum = minW.reduce((a, b) => a + b, 0);
  let widths;
  if (minSum >= CONTENT_W) {
    widths = minW.map((w) => Math.floor((w / minSum) * CONTENT_W));
  } else {
    const rest = CONTENT_W - minSum;
    const shareSum = share.reduce((a, b) => a + b, 0);
    widths = minW.map((w, c) => Math.floor(w + (share[c] / shareSum) * rest));
  }
  widths[widths.length - 1] += CONTENT_W - widths.reduce((a, b) => a + b, 0);

  const border = { style: BorderStyle.SINGLE, size: 4, color: 'B8C4D0' };
  const borders = { top: border, bottom: border, left: border, right: border };
  const cell = (text, c, isHead) => new TableCell({
    width: { size: widths[c], type: WidthType.DXA },
    borders,
    shading: isHead ? { type: ShadingType.CLEAR, color: 'auto', fill: HEAD_FILL } : undefined,
    margins: { top: 40, bottom: 40, left: 80, right: 80 },
    children: [new Paragraph({
      spacing: { before: 0, after: 0 },
      children: runs(text, { size: SMALL, bold: isHead || (noHeader && c === 0) }),
    })],
  });
  const trs = [];
  if (!noHeader) trs.push(new TableRow({ tableHeader: true, cantSplit: true, children: header.map((t, c) => cell(t, c, true)) }));
  for (const r of body) {
    trs.push(new TableRow({ cantSplit: true, children: Array.from({ length: ncol }, (_, c) => cell(r[c] || '', c, false)) }));
  }
  return new Table({ width: { size: CONTENT_W, type: WidthType.DXA }, columnWidths: widths, layout: TableLayoutType.FIXED, rows: trs });
}

// ---- images -------------------------------------------------------------------
function pngSize(buf) { return { w: buf.readUInt32BE(16), h: buf.readUInt32BE(20) }; }

// ---- block parser -------------------------------------------------------------
const children = [];
const lines = src.split('\n');
let numberedList = 0;
let i = 0;
let titleSeen = false;
const spacer = () => new Paragraph({ spacing: { before: 0, after: 60 }, children: [] });

while (i < lines.length) {
  const line = lines[i];
  const t = line.trim();
  if (t === '') { i++; continue; }
  if (t === '<!-- pagebreak -->') { children.push(new Paragraph({ children: [new PageBreak()] })); i++; continue; }
  if (/^<!--.*-->$/.test(t)) { i++; continue; }

  if (t.startsWith('# ') && !titleSeen) {
    titleSeen = true;
    children.push(new Paragraph({ heading: HeadingLevel.TITLE, children: runs(t.slice(2), { size: 44, bold: true, color: ACCENT }) }));
    i++; continue;
  }
  if (t.startsWith('### ')) { children.push(new Paragraph({ heading: HeadingLevel.HEADING_2, children: runs(t.slice(4), { size: 24, bold: true, color: ACCENT }) })); i++; continue; }
  if (t.startsWith('## ')) { children.push(new Paragraph({ heading: HeadingLevel.HEADING_1, children: runs(t.slice(3), { size: 30, bold: true, color: ACCENT }) })); i++; continue; }

  if (t.startsWith('|')) {
    const block = [];
    while (i < lines.length && lines[i].trim().startsWith('|')) block.push(lines[i++]);
    children.push(table(block));
    children.push(spacer());
    continue;
  }
  if (t.startsWith('>')) {
    const block = [];
    while (i < lines.length && lines[i].trim().startsWith('>')) block.push(lines[i++].trim().replace(/^>\s?/, ''));
    children.push(new Paragraph({
      shading: { type: ShadingType.CLEAR, color: 'auto', fill: NOTE_FILL },
      border: { left: { style: BorderStyle.SINGLE, size: 18, color: ACCENT, space: 8 } },
      indent: { left: 160, right: 160 },
      spacing: { before: 120, after: 160, line: 276 },
      children: runs(block.join(' ')),
    }));
    continue;
  }
  const img = t.match(/^!\[(.*)\]\((.+)\)$/);
  if (img) {
    const buf = fs.readFileSync(path.join(baseDir, img[2]));
    const { w, h } = pngSize(buf);
    const width = 640, height = Math.round((h / w) * width);
    children.push(new Paragraph({ alignment: AlignmentType.CENTER, spacing: { before: 120, after: 60 },
      children: [new ImageRun({ type: 'png', data: buf, transformation: { width, height }, altText: { title: img[1], description: img[1], name: 'figure' } })] }));
    children.push(new Paragraph({ alignment: AlignmentType.CENTER, spacing: { before: 0, after: 200 }, children: runs(img[1], { italics: true, size: 20 }) }));
    i++; continue;
  }
  if (/^- /.test(t)) {
    while (i < lines.length && /^- /.test(lines[i].trim())) {
      children.push(new Paragraph({ numbering: { reference: 'bullets', level: 0 }, spacing: { before: 0, after: 60 }, children: runs(lines[i].trim().slice(2)) }));
      i++;
    }
    children.push(spacer());
    continue;
  }
  if (/^\d+\. /.test(t)) {
    numberedList++;
    while (i < lines.length && /^\d+\. /.test(lines[i].trim())) {
      children.push(new Paragraph({ numbering: { reference: 'numbers', level: 0, instance: numberedList }, spacing: { before: 0, after: 60 },
        children: runs(lines[i].trim().replace(/^\d+\. /, '')) }));
      i++;
    }
    children.push(spacer());
    continue;
  }
  // paragraph: join following plain lines
  const para = [t];
  i++;
  while (i < lines.length && lines[i].trim() !== '' && !/^(#|\||>|- |\d+\. |!\[|<!--)/.test(lines[i].trim())) para.push(lines[i++].trim());
  children.push(new Paragraph({ spacing: { before: 0, after: 140, line: 276 }, children: runs(para.join(' ')) }));
}

// ---- document -----------------------------------------------------------------
// Header text from the file name: HEL1-ELEC-002_RevC2_EN.md -> 'HEL1-ELEC-002 Rev C.2'.
const docTitle = (() => {
  const m = path.basename(process.argv[2] || '').match(/^(.+?)_Rev([A-Z])(\d*)_/);
  return m ? `${m[1]} Rev ${m[2]}${m[3] ? '.' + m[3] : ''}` : 'HEL1-ELEC-002';
})();
const footerText = lang === 'AZ' ? 'HELIOS 1 · Elektronika · səhifə ' : 'HELIOS 1 · Electronics · page ';
const doc = new Document({
  creator: 'HELIOS 1 electronics team',
  title: `${docTitle} (${lang})`,
  styles: {
    default: { document: { run: { font: FONT, size: BODY, color: INK } } },
    paragraphStyles: [
      { id: 'Title', name: 'Title', basedOn: 'Normal', next: 'Normal', run: { font: FONT, size: 44, bold: true, color: ACCENT }, paragraph: { spacing: { before: 0, after: 120 }, keepNext: true } },
      { id: 'Heading1', name: 'Heading 1', basedOn: 'Normal', next: 'Normal', quickFormat: true, run: { font: FONT, size: 30, bold: true, color: ACCENT }, paragraph: { spacing: { before: 320, after: 120 }, keepNext: true, outlineLevel: 0 } },
      { id: 'Heading2', name: 'Heading 2', basedOn: 'Normal', next: 'Normal', quickFormat: true, run: { font: FONT, size: 24, bold: true, color: ACCENT }, paragraph: { spacing: { before: 240, after: 100 }, keepNext: true, outlineLevel: 1 } },
    ],
  },
  numbering: {
    config: [
      { reference: 'bullets', levels: [{ level: 0, format: LevelFormat.BULLET, text: '•', alignment: AlignmentType.LEFT, style: { paragraph: { indent: { left: 400, hanging: 260 } } } }] },
      { reference: 'numbers', levels: [{ level: 0, format: LevelFormat.DECIMAL, text: '%1.', alignment: AlignmentType.LEFT, style: { paragraph: { indent: { left: 400, hanging: 300 } } } }] },
    ],
  },
  sections: [{
    properties: { page: { size: { width: PAGE_W, height: 16838 }, margin: { top: MARGIN, bottom: MARGIN, left: MARGIN, right: MARGIN, header: 567, footer: 567 } } },
    headers: { default: new Header({ children: [new Paragraph({ alignment: AlignmentType.RIGHT, children: [new TextRun({ text: docTitle, font: FONT, size: 18, color: '6B7785' })] })] }) },
    footers: { default: new Footer({ children: [new Paragraph({ alignment: AlignmentType.CENTER, children: [
      new TextRun({ text: footerText, font: FONT, size: 18, color: '6B7785' }),
      new TextRun({ children: [PageNumber.CURRENT], font: FONT, size: 18, color: '6B7785' }),
    ] })] }) },
    children,
  }],
});
Packer.toBuffer(doc).then((buf) => { fs.writeFileSync(outPath, buf); console.log('wrote', outPath); });
