#!/usr/bin/perl
# Draws ResEdit's resource-type icons: one SVG per resource type in src/Apps/ResEdit/resources/types/, plus index.txt
# (ID <TAB> OSType <TAB> svg). scripts/mkresedit_rsrc.pl turns them into icon families whose resource name is the OSType and
# whose ID is the ID of the type's TMPL, so one number finds a type's icon and its template.
# Each icon is a page with a folded corner and a glyph that says what the type is; the glyph's colour is the type's family
# (the Office accents: text blue, pictures orange, colour tables purple, interface green, code red, system teal, other light blue).
#   perl scripts/gen_resedit_typeicons.pl
# Append new types at the END of @TYPES: the IDs are positions, and existing resources already carry them.
use strict; use warnings; use FindBin;
chdir "$FindBin::Bin/.." or die;
my $dir = 'src/Apps/ResEdit/resources/types';
mkdir $dir unless -d $dir;

my %COL = (text => '#2B579A', pic => '#D24726', clr => '#7719AA', ui => '#217346', code => '#A4373A', sys => '#077568', misc => '#0078D4', gen => '#8A8A8A');
my $K = '#000000';

# ---- drawing helpers (a 400x400 page; glyphs live in roughly x 105..295, y 130..340) --------------------------------------------
sub rr { my ($x, $y, $w, $h, $r, $f, $sw) = @_; $sw //= 12; return qq{<rect x="$x" y="$y" width="$w" height="$h" rx="$r" fill="$f" stroke="$K" stroke-width="$sw" stroke-linejoin="round"/>} }
sub circ { my ($x, $y, $r, $f, $sw) = @_; $sw //= 12; return qq{<circle cx="$x" cy="$y" r="$r" fill="$f" stroke="$K" stroke-width="$sw"/>} }
sub pth { my ($d, $f, $sw) = @_; $sw //= 12; return qq{<path d="$d" fill="$f" stroke="$K" stroke-width="$sw" stroke-linejoin="round" stroke-linecap="round"/>} }
sub thick {                                                         # an outlined thick line: black underneath, colour on top
    my ($d, $c, $w) = @_; $w //= 22;
    my $o = $w + 16;
    return qq{<path d="$d" fill="none" stroke="$K" stroke-width="$o" stroke-linecap="round" stroke-linejoin="round"/><path d="$d" fill="none" stroke="$c" stroke-width="$w" stroke-linecap="round" stroke-linejoin="round"/>};
}
sub bar { my ($x, $y, $w, $c) = @_; return rr($x, $y, $w, 18, 9, $c, 9) }
sub place { my ($g, $cx, $cy, $s) = @_; my ($tx, $ty) = ($cx - 200 * $s, $cy - 235 * $s); return qq{<g transform="translate($tx,$ty) scale($s)">$g</g>} }

my @RAIN = ('#E81123', '#F2C811', '#217346', '#0078D4', '#7719AA', '#D24726', '#00B7C3', '#8A8A8A', '#FFFFFF');
sub cells {                                                         # a grid of cells: ($cols, $rows, $size, $x, $y, fill-sub)
    my ($nc, $nr, $sz, $x0, $y0, $fill) = @_; my $o = '';
    for my $j (0 .. $nr - 1) { for my $i (0 .. $nc - 1) { $o .= rr($x0 + $i * $sz, $y0 + $j * $sz, $sz, $sz, 0, $fill->($i, $j), 7) } }
    return $o;
}

# ---- glyphs: each is ($colour) -> SVG ---------------------------------------------------------------------------------------------
my %G;
$G{text} = sub { my $c = shift; my @w = (170, 150, 170, 110, 150); join '', map { bar(115, 140 + $_ * 42, $w[$_], $c) } 0 .. 4 };
$G{str} = sub {
    my $c = shift; my $o = '';
    for my $x (145, 210) { $o .= thick("M$x,185 q-4,40 -30,58", $c, 18) . circ($x, 172, 20, $c) }
    return $o . bar(115, 275, 170, $c) . bar(115, 310, 110, $c);
};
$G{strs} = sub { my $c = shift; join '', map { rr(115, 140 + $_ * 62, 30, 30, 5, $c, 9) . bar(160, 146 + $_ * 62, 125, '#DADADA') } 0 .. 2 };
$G{styl} = sub { my $c = shift; thick('M122,310 L200,140 L278,310', $c, 26) . thick('M152,250 H248', $c, 22) };
$G{vers} = sub { my $c = shift; pth('M108,170 H240 L296,235 L240,300 H108 Z', $c) . circ(140, 235, 14, '#FFFFFF', 9) . bar(172, 226, 70, '#FFFFFF') };
$G{aa} = sub { my $c = shift; thick('M112,320 L172,150 L232,320', $c, 24) . thick('M133,262 H212', $c, 20) . thick('M303,294 A26,26 0 1 0 251,294 A26,26 0 1 0 303,294', $c, 12) . thick('M303,262 V322', $c, 12) };
$G{pixa} = sub {
    my $c = shift; my @p = ('01110', '10001', '11111', '10001', '10001');
    return cells(5, 5, 36, 110, 145, sub { substr($p[$_[1]], $_[0], 1) ? $c : '#FFFFFF' });
};
my @BIT1 = ('0110', '1001', '1001', '0110');
$G{bmp1} = sub { my ($c, $nc, $nr) = @_; $nc //= 4; $nr //= 4; my $s = $nc == 3 ? 52 : 40; cells($nc, $nr, $s, 200 - $nc * $s / 2, 235 - $nr * $s / 2, sub { ($_[0] + $_[1]) % 2 == 0 ? '#000000' : '#FFFFFF' }) };
$G{bmp4} = sub { my ($c, $nc, $nr) = @_; $nc //= 4; $nr //= 4; my $s = $nc == 3 ? 52 : 40; my @k = ($c, '#F2C811', '#FFFFFF', '#444444'); cells($nc, $nr, $s, 200 - $nc * $s / 2, 235 - $nr * $s / 2, sub { $k[($_[0] + 2 * $_[1]) % 4] }) };
$G{bmp8} = sub { my ($c, $nc, $nr) = @_; $nc //= 4; $nr //= 4; my $s = $nc == 3 ? 52 : 40; cells($nc, $nr, $s, 200 - $nc * $s / 2, 235 - $nr * $s / 2, sub { $RAIN[($_[0] * 3 + $_[1] * 2) % 8] }) };
$G{icns} = sub { my $c = shift; rr(150, 195, 140, 140, 8, $c) . rr(125, 170, 110, 110, 8, '#F2C811') . rr(105, 150, 70, 70, 6, '#FFFFFF') };
$G{curs} = sub { my ($c, $fill) = @_; pth('M135,145 L135,320 L178,282 L206,345 L238,330 L210,268 L268,268 Z', $fill // '#FFFFFF') };
$G{acur} = sub { my $c = shift; $G{curs}->($c, $c) . thick('M285,178 a32,32 0 1 1 -12,-24', '#F2C811', 12) . pth('M258,138 L290,148 L270,172 Z', '#F2C811', 8) };
$G{pict} = sub { my $c = shift; rr(112, 150, 176, 165, 10, '#FFFFFF') . circ(160, 200, 17, '#F2C811', 9) . pth('M122,305 L188,222 L228,268 L252,238 L278,305 Z', $c, 10) };
$G{pat} = sub { my $c = shift; cells(4, 4, 40, 120, 155, sub { ($_[0] + $_[1]) % 2 == 0 ? $c : '#FFFFFF' }) };
$G{ppat} = sub { my $c = shift; cells(4, 4, 40, 120, 155, sub { ($_[0] + $_[1]) % 2 == 0 ? $RAIN[($_[0] + 2 * $_[1]) % 6] : '#FFFFFF' }) };
$G{patn} = sub { my $c = shift; cells(3, 3, 34, 105, 140, sub { ($_[0] + $_[1]) % 2 == 0 ? $c : '#FFFFFF' }) . cells(3, 3, 34, 190, 226, sub { ($_[0] + $_[1]) % 2 == 0 ? '#000000' : '#FFFFFF' }) };
$G{swatch} = sub { cells(3, 3, 54, 119, 148, sub { $RAIN[$_[0] + 3 * $_[1]] }) };
$G{wind} = sub { my $c = shift; rr(112, 150, 176, 165, 6, '#FFFFFF') . rr(112, 150, 176, 36, 6, $c) . rr(124, 159, 18, 18, 2, '#FFFFFF', 7) . bar(150, 220, 110, '#DADADA') . bar(130, 255, 130, '#DADADA') };
$G{dlog} = sub { my $c = shift; rr(112, 140, 176, 180, 8, '#FFFFFF') . bar(132, 165, 136, '#DADADA') . bar(132, 200, 100, '#DADADA') . rr(132, 262, 60, 38, 14, '#FFFFFF', 9) . rr(205, 262, 70, 38, 16, $c, 9) };
$G{alrt} = sub { pth('M200,135 L298,320 H102 Z', '#F2C811', 14) . rr(190, 195, 20, 65, 8, $K, 4) . circ(200, 288, 12, $K, 4) };
$G{ditl} = sub { my $c = shift; rr(112, 145, 36, 36, 5, '#FFFFFF', 9) . thick('M120,163 l10,10 l20,-22', $c, 10) . bar(160, 154, 125, '#DADADA') . rr(112, 205, 120, 44, 16, $c, 10) . circ(130, 295, 18, '#FFFFFF', 9) . circ(130, 295, 7, $K, 2) . bar(165, 286, 118, '#DADADA') };
$G{cntl} = sub { my $c = shift; rr(110, 150, 180, 56, 20, $c) . bar(150, 169, 100, '#FFFFFF') . rr(110, 240, 180, 36, 6, '#FFFFFF') . rr(150, 246, 64, 24, 5, $c, 8) . rr(110, 296, 180, 28, 14, '#FFFFFF', 9) . circ(200, 310, 11, $c, 6) };
$G{menu} = sub { my $c = shift; rr(108, 135, 184, 34, 4, $c) . bar(120, 143, 40, '#FFFFFF') . bar(172, 143, 40, '#FFFFFF') . rr(128, 169, 150, 150, 4, '#FFFFFF') . bar(145, 190, 100, '#DADADA') . bar(145, 228, 100, '#DADADA') . bar(145, 266, 70, '#DADADA') };
$G{mbar} = sub { my $c = shift; rr(108, 150, 184, 40, 4, $c) . bar(122, 160, 36, '#FFFFFF') . bar(170, 160, 36, '#FFFFFF') . bar(218, 160, 36, '#FFFFFF') . rr(108, 215, 184, 100, 6, '#FFFFFF') };
$G{braces} = sub {
    my $c = shift;
    return thick('M178,140 C146,140 150,188 150,212 C150,236 134,240 118,240 C134,240 150,244 150,268 C150,292 146,340 178,340', $c, 24)
         . thick('M222,140 C254,140 250,188 250,212 C250,236 266,240 282,240 C266,240 250,244 250,268 C250,292 254,340 222,340', $c, 24);
};
$G{power} = sub { my $c = shift; thick('M150,195 A75,75 0 1 0 250,195', $c, 26) . thick('M200,140 V240', $c, 26) };
$G{chip} = sub {
    my $c = shift; my $o = '';
    for my $y (190, 225, 260) { $o .= rr(112, $y, 36, 16, 5, '#DADADA', 8) . rr(252, $y, 36, 16, 5, '#DADADA', 8) }
    return $o . rr(145, 160, 110, 160, 8, $c) . rr(172, 205, 56, 70, 4, '#FFFFFF', 9);
};
$G{layers} = sub { my $c = shift; join '', map { rr(110, 145 + $_ * 62, 180, 50, 12, $c) . bar(130, 161 + $_ * 62, 80, '#FFFFFF') } 0 .. 2 };
$G{patch} = sub { my $c = shift; qq{<g transform="rotate(-45 200 235)">} . rr(102, 205, 196, 62, 30, $c) . rr(166, 205, 68, 62, 0, '#FFFFFF', 9) . circ(138, 236, 5, $K, 2) . circ(262, 236, 5, $K, 2) . '</g>' };
$G{snd} = sub { my $c = shift; pth('M112,205 H150 L204,158 V312 L150,265 H112 Z', $c) . thick('M232,200 Q256,235 232,270', $c, 14) . thick('M252,172 Q300,235 252,298', $c, 14) };
$G{kbd} = sub {
    my $c = shift; my $o = rr(100, 170, 200, 140, 14, '#FFFFFF');
    for my $r (0 .. 1) { for my $k (0 .. 5) { $o .= rr(112 + $k * 30, 184 + $r * 38, 22, 26, 4, $c, 6) } }
    return $o . rr(140, 262, 120, 26, 4, $c, 6);
};
$G{globe} = sub {
    my $c = shift;
    return circ(200, 235, 92, $c) . qq{<ellipse cx="200" cy="235" rx="44" ry="92" fill="none" stroke="$K" stroke-width="10"/>}
         . qq{<path d="M108,235 H292 M122,180 H278 M122,290 H278" fill="none" stroke="$K" stroke-width="10"/>};
};
$G{chain} = sub {
    my $c = shift; my $o = '<g transform="rotate(-45 200 235)">';
    for my $x (82, 190) { $o .= qq{<rect x="$x" y="197" width="128" height="76" rx="38" fill="none" stroke="$K" stroke-width="32"/>} }
    for my $x (82, 190) { $o .= qq{<rect x="$x" y="197" width="128" height="76" rx="38" fill="none" stroke="$c" stroke-width="16"/>} }
    return $o . '</g>';
};
$G{fref} = sub { my $c = shift; rr(112, 140, 108, 140, 6, '#FFFFFF') . bar(128, 165, 74, '#DADADA') . bar(128, 200, 74, '#DADADA') . thick('M180,305 H280', $c, 20) . thick('M254,278 L282,305 L254,332', $c, 20) };
$G{size} = sub {
    my $c = shift; my $o = '';
    for my $s ([-1, -1], [1, -1], [-1, 1], [1, 1]) {
        my ($sx, $sy) = @$s; my ($tx, $ty) = (200 + $sx * 88, 235 + $sy * 98); my ($fx, $fy) = (200 + $sx * 46, 235 + $sy * 50);
        $o .= thick("M$fx,$fy L$tx,$ty", $c, 16) . thick('M' . ($tx - $sx * 34) . ",$ty L$tx,$ty L$tx," . ($ty - $sy * 34), $c, 16);
    }
    return $o . rr(165, 195, 70, 80, 4, '#FFFFFF');
};
$G{tmpl} = sub { my $c = shift; rr(112, 145, 176, 175, 6, '#FFFFFF') . rr(112, 145, 176, 38, 6, $c) . qq{<path d="M196,183 V320 M112,235 H288 M112,278 H288" fill="none" stroke="$K" stroke-width="9"/>} . bar(124, 156, 52, '#FFFFFF') };
$G{help} = sub { my $c = shift; pth('M150,268 L128,326 L196,268 Z', '#FFFFFF') . rr(110, 142, 180, 130, 34, '#FFFFFF') . thick('M170,200 q0,-30 30,-30 q30,0 30,26 q0,20 -30,32 v10', $c, 18) . circ(200, 255, 9, $K, 2) };
$G{folder} = sub { my $c = shift; pth('M108,300 V160 H168 L190,185 H292 V300 Z', $c) . pth('M108,300 L128,215 H300 L282,300 Z', '#F2C811') };
$G{info} = sub { my $c = shift; circ(200, 235, 92, $c) . circ(200, 175, 13, '#FFFFFF', 6) . rr(184, 205, 32, 85, 8, '#FFFFFF', 6) };
$G{pick} = sub { my $c = shift; cells(3, 3, 54, 119, 148, sub { ($_[0] == 1 && $_[1] == 1) ? $c : '#FFFFFF' }) };
$G{tool} = sub { my $c = shift; join '', map { my ($i, $j) = ($_ % 2, int($_ / 2)); rr(120 + $i * 85, 150 + $j * 85, 70, 70, 10, $_ == 1 ? $c : '#FFFFFF') } 0 .. 3 };
$G{gen} = sub {
    my $c = shift; my $o = '';
    for my $j (0 .. 4) { for my $i (0 .. 4) { my $w = ($i * 7 + $j * 3) % 3 ? 14 : 28; $o .= rr(112 + $i * 36, 150 + $j * 36, $w, 22, 4, $c, 7) } }
    return $o;
};

# ---- the types: [OSType, glyph, family, args...]; a trailing 'badge:GLYPH' puts a small second glyph in the corner ------------------
my @TYPES = (
    ['TEXT', 'text', 'text'], ['STR ', 'str', 'text'], ['STR#', 'strs', 'text'], ['styl', 'styl', 'text'], ['vers', 'vers', 'sys'],
    ['TMPL', 'tmpl', 'sys'], ['BNDL', 'chain', 'sys'], ['FREF', 'fref', 'sys'], ['SIZE', 'size', 'sys'], ['cfrg', 'layers', 'code'],
    ['CODE', 'braces', 'code'], ['INIT', 'power', 'code'], ['DRVR', 'chip', 'code'], ['PTCH', 'patch', 'code'],
    ['CDEF', 'braces', 'code', 'badge:cntl'], ['LDEF', 'braces', 'code', 'badge:ditl'], ['MDEF', 'braces', 'code', 'badge:menu'], ['WDEF', 'braces', 'code', 'badge:wind'],
    ['ICN#', 'bmp1', 'pic'], ['icl4', 'bmp4', 'pic'], ['icl8', 'bmp8', 'pic'], ['ICON', 'bmp1', 'pic'],
    ['ics#', 'bmp1', 'pic', 3, 3], ['ics4', 'bmp4', 'pic', 3, 3], ['ics8', 'bmp8', 'pic', 3, 3],
    ['icm#', 'bmp1', 'pic', 4, 3], ['icm4', 'bmp4', 'pic', 4, 3], ['icm8', 'bmp8', 'pic', 4, 3],
    ['icns', 'icns', 'pic'], ['cicn', 'bmp8', 'pic', 4, 4, 'badge:swatch'],
    ['kcs#', 'bmp1', 'misc', 3, 3, 'badge:kbd'], ['kcs4', 'bmp4', 'misc', 3, 3, 'badge:kbd'], ['kcs8', 'bmp8', 'misc', 3, 3, 'badge:kbd'],
    ['CURS', 'curs', 'pic'], ['crsr', 'curs', 'pic', 'fill'], ['acur', 'acur', 'pic'], ['PICT', 'pict', 'pic'],
    ['PAT ', 'pat', 'pic'], ['PAT#', 'patn', 'pic'], ['ppat', 'ppat', 'pic'],
    ['clut', 'swatch', 'clr'], ['pltt', 'swatch', 'clr', 'badge:pict'],
    ['wctb', 'swatch', 'clr', 'badge:wind'], ['cctb', 'swatch', 'clr', 'badge:cntl'], ['dctb', 'swatch', 'clr', 'badge:dlog'], ['actb', 'swatch', 'clr', 'badge:alrt'],
    ['mctb', 'swatch', 'clr', 'badge:menu'], ['fctb', 'swatch', 'clr', 'badge:aa'], ['ictb', 'swatch', 'clr', 'badge:bmp8'],
    ['WIND', 'wind', 'ui'], ['DLOG', 'dlog', 'ui'], ['ALRT', 'alrt', 'ui'], ['DITL', 'ditl', 'ui'], ['CNTL', 'cntl', 'ui'], ['MENU', 'menu', 'ui'], ['MBAR', 'mbar', 'ui'],
    ['hdlg', 'help', 'ui', 'badge:dlog'], ['hmnu', 'help', 'ui', 'badge:menu'], ['hrct', 'help', 'ui', 'badge:pat'], ['hwin', 'help', 'ui', 'badge:wind'],
    ['FOND', 'aa', 'misc'], ['FONT', 'pixa', 'misc'], ['NFNT', 'pixa', 'misc'], ['sfnt', 'aa', 'misc'],
    ['snd ', 'snd', 'misc'], ['KCHR', 'kbd', 'misc'],
    ['itl0', 'globe', 'misc'], ['itl1', 'globe', 'misc'], ['itl2', 'globe', 'misc'], ['itlb', 'globe', 'misc'], ['itlc', 'globe', 'misc'],
    ['DSAT', 'alrt', 'sys', 'badge:text'], ['FKEY', 'braces', 'code', 'badge:kbd'], ['PACK', 'layers', 'code'], ['SICN', 'bmp1', 'pic', 3, 3, 'badge:strs'],
    ['fmnu', 'menu', 'ui', 'badge:folder'], ['fmn2', 'mbar', 'ui', 'badge:folder'], ['finf', 'styl', 'misc', 'badge:info'], ['fld#', 'folder', 'sys', 'badge:strs'],
    ['PICK', 'pick', 'sys'], ['RSSC', 'wind', 'sys', 'badge:braces'], ['TOOL', 'tool', 'sys'],      # ResEdit's own: the pickers, the editors' scripts, the tool palettes           # the Finder's own menu formats
);
my %seen; for (@TYPES) { die "duplicate $_->[0]\n" if $seen{$_->[0]}++ }
push @TYPES, ['????', 'gen', 'gen'];                                 # the icon for a type with none of its own

sub art {
    my ($g, $fam, @a) = @_;
    my $badge; my @args = grep { /^badge:(.*)/ ? (($badge = $1), 0)[1] : 1 } @a;
    my $c = $COL{$fam};
    my $main = $G{$g}->($c, @args);
    my $glyph = $badge ? place($main, 175, 215, 0.82) . place($G{$badge}->($c), 272, 300, 0.48) : $main;
    return <<"SVG";
<?xml version="1.0" encoding="UTF-8"?>
<svg xmlns="http://www.w3.org/2000/svg" width="400" height="400" viewBox="0 0 400 400">
  <path d="M68,22 H262 L332,92 V378 H68 Z" fill="#f4f4f4" stroke="$K" stroke-width="14" stroke-linejoin="round"/>
  <path d="M262,22 V92 H332 Z" fill="#cbcbcb" stroke="$K" stroke-width="14" stroke-linejoin="round"/>
  $glyph
</svg>
SVG
}

open my $idx, '>', "$dir/index.txt" or die;
my $id = 1000;
for my $t (@TYPES) {
    my ($ostype, $g, $fam, @a) = @$t;
    (my $f = $ostype) =~ s/#/n/g; $f =~ s/ /_/g; $f =~ s/\?/q/g;
    $f = (($f =~ /^[a-z]/ && grep { lc($_->[0] =~ s/#/n/gr =~ s/ /_/gr) eq lc $f && $_->[0] ne $ostype } @TYPES) ? "lc_$f" : $f);
    open my $h, '>', "$dir/$f.svg" or die; print $h art($g, $fam, @a); close $h;
    print $idx join("\t", $ostype eq '????' ? 1999 : $id++, $ostype, "$dir/$f.svg"), "\n";            # the generic icon has no template: its ID stays put as types are added
}
close $idx;
print "wrote ", scalar(@TYPES), " icons to $dir\n";
