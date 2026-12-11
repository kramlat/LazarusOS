# System font: GNU Unifont 18.0.02 (Basic Multilingual Plane)

`unifont-18.0.02-bmp.hex` is the BMP part of `unifont_all-18.0.02.hex` from
https://ftp.gnu.org/gnu/unifont/unifont-18.0.02/ (GPL-2.0-or-later with the GNU font
embedding exception, or SIL OFL 1.1 — see UNIFONT-COPYING and OFL-1.1.txt).
`scripts/gen_unifont.pl` packs it into build/unifont.bin, which the Toolbox ROM embeds.
It replaced the Apple Chicago strike as the system font.

## Outline fonts (classic font IDs)

TrueType files in `ttf/`, embedded by `rom/fonts_blob.S`, rendered by stb_truetype
(`include/FontManager/stb_truetype.h`, public domain / MIT). The table that maps font IDs to
files is `src/FontManager/OutlineFontTable.inc`. Licenses: `OFL-*.txt`.

| ID | Classic name | Now | License |
|----|--------------|-----|---------|
| 0  | Chicago      | System (Unifont, bitmap) | GPL-2.0+ w/ font exception / OFL |
| 2  | New York     | EB Garamond | OFL |
| 3  | Geneva       | Liberation Mono | OFL |
| 4  | Monaco       | Inconsolata | OFL |
| 5  | Venice       | Dancing Script | OFL |
| 6  | London       | UnifrakturCook | OFL |
| 7  | Athens       | Cinzel | OFL |
| 8  | San Francisco| Fira Sans Compressed | OFL |
| 9  | Toronto      | Fira Sans | OFL |
| 11 | Cairo        | Noto Sans Symbols | OFL |
| 12 | Los Angeles  | Caveat | OFL |
| 20 | Times        | Liberation Serif | OFL |
| 21 | Helvetica    | Liberation Sans | OFL |
| 22 | Courier      | Courier Prime | OFL |
| 23 | Symbol       | Noto Sans Symbols 2 | OFL |
| 24 | Mobile       | Noto Serif | OFL |
