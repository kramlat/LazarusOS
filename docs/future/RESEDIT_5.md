# ResEdit 5.0

A resource editor for LazarusOS in the spirit of ResEdit 2.1.3, written from scratch (no Apple code or binaries are in this
repository; 2.1.3 is only a checklist of behaviour). It assumes the 64-bit LazarusOS toolbox, not classic.

## What 5.0 changes over 2.1.3

| # | Change |
|---|--------|
| 1 | Proper Appearance Manager support (themed windows, controls, dialogs) |
| 2 | Icon editor for `icns` that also edits `icl8 icl4 ICN# ics8 ics4 ics# icm8 icm4 icm#`, masks included |
| 3 | `icns` files instead of the old legacy icons |
| 4 | Expanded `TMPL` support |
| 5 | More advanced editors per type |
| 6 | Built-in disassembler: read-only assembly next to hex edit mode |
| 7 | Plain text view |
| 8 | `<DF>`: edit the data fork as if it were a resource (only when the data fork has content); hex, asm or text view only |

## Checklist from 2.1.3

2.1.3's own resource fork has 53 types. The ones that show what the editors have to cover:
`ALRT DLOG DITL` (dialogs) · `MENU MBAR` (menus) · `WIND` · `CNTL` · `STR STR#` · `PICT` · `ICON cicn crsr CURS SICN PAT PAT# ppat` ·
`icl4 icl8 ics# ics4 ics8 ICN#` · `clut pltt` · `snd` · `vers` · `BNDL FREF` · `SIZE` · `CODE` (disassembler) · `TMPL` (80 templates).

## Stages

1. **Skeleton**: `src/Apps/ResEdit/`, built like SimpleText (in-kernel C, `ResEdit.rsrc`, `APPL/RSED`). Open a file, list its
   types, list the resources of a type, open one in a hex editor, save. Themed windows from the start.
2. **Templates**: a `TMPL` interpreter with the classic codes (`DBYT DWRD DLNG HBYT HWRD HLNG PSTR CSTR WSTR LSTR ESTR OCNT LSTC
   LSTB LSTE FBYT FWRD FLNG HEXD BBIT BFnn Cnnn Hnnn AWRD ALNG RECT FIXD FRAC TNAM CASE COLR` ...), nested lists, switch cases,
   validation. LazarusOS ships its own templates for its own types; none are copied from Apple.
3. **Icon editor**: one family editor with a tab per depth, pencil/eraser/fill/line/rect/oval/select, palettes (system 1/4/8,
   millions for `icns`), mask editing, drag between depths, Paste/Clear, import/export `icns`.
4. **Specialised editors**: dialogs (`DLOG ALRT DITL`), menus, windows, controls, strings, pictures, cursors, sounds, `vers`, `BNDL`.
5. **Disassembler + text view + `<DF>`**: read-only 68k (`CODE`) first, then PowerPC (`PEF`), then x86-64 for native code;
   plain text view for any resource; data fork shown as a pseudo-resource.

Each stage is committed and boot-tested before the next one.
