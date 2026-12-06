#!/usr/bin/perl
# Temporary stand-in icons for IDs that Mac OS 8.1/9.2 define (System, Finder,
# Appearance Extension lists) but that LazarusOS has no 32x32 icon for yet.
#
# Writes src/Resources/generated/icon_standins.c with
#   - 2x upscales of the 16x16 SICN where only the small icon was imported,
#   - 32x32 renders of resources/icons/alert_*.svg for the three alert icons,
#   - an alias table: ID -> an existing icon that looks like it.
# IconStandIn_Find() is consulted only after the real imported table misses, so
# dropping real art into the imported table replaces a stand-in automatically.
#
# Resource IDs are keyed by magnitude in the imported table (-3999 is stored as 3999).
use strict; use warnings;
use FindBin;
chdir "$FindBin::Bin/.." or die;

# ID => existing icon it stands in for (judged from the icon list screenshots).
my %ALIAS = (
    -32507 => -32509,  -20194 => 16494,  -20192 => 16494,  
    -16510 => -16509,  -20233 => -3998,
    -3851 => -16415,   -3850 => -16415,  -3832 => -3998,    -3831 => -3998,
    -3828 => -3996,    -3824 => -3998,   -3817 => -3998,
    -3812 => -3999,    -3811 => -3999,
    -3810 => 14000,    -3809 => 12500,   -3808 => 14501,    -3807 => 14500,
    -3806 => 14750,    -3805 => 15750,   -3804 => 15500,
    -3803 => 14000,    -3802 => -4000,   -3801 => -4000,    -3800 => -4000,
    -3774 => -3999,    -3773 => -3999,   -3942 => -4000,
);
# ICON / cicn lists (System): look-alikes
$ALIAS{$_->[0]} = $_->[1] for (
    [-20542,-16482],[-20275,-16482],[-16573,-16482],[-20024,-16482],[-20020,-16482],  # TVs / smiling Macs
    [-20534,-4000],[-20184,-4000],[-20183,-4000],[-16561,-4000],[-16560,-4000],[-16557,-4000],[-16526,-4000],[-16480,-4000],
    [-20185,-3987],[-16523,-3987],                                                      # CD / disc
    [-16563,-16565],[-16570,-16565],[-16525,-16565],[-16524,-16565],                                    # Mac + sound
    [-16527,-3998],[-16412,-3998],[-6079,-3998],                                        # disks
    [-16500,-3822],[1,-3820],[2,-3821],                                                 # stop / note / caution
    [-20028,-16492],[-20019,-16492],[-20018,-16491],[-20017,-16490],[-20016,-16489],[-20015,-16488],[-20014,-16487],
);
$ALIAS{-20024} = -16482;                                                                # smiling Macintosh, not -16396
$ALIAS{-$_} = -3999 for 3943 .. 3966;           # the folder variants with glyphs

my %SVG = (-3822 => 'alert_stop', -3821 => 'alert_caution', -3820 => 'alert_note');
my @SICN_ONLY = (-3995, -3992, -3988, -3987, -3972, -3970, -3969, -3997);

my $gen = do { local $/; open my $f, '<', 'src/Resources/generated/icons_generated.c' or die; <$f> };
my %big = map { $_ => 1 } $gen =~ /\{\d+, "(?:ICN#|cicn)_(-?\d+)_/g;

my (@arrays, @fams, @rows, %OWN);
sub emit {
    my ($id, $name, $px) = @_;
    push @arrays, sprintf("static const uint32_t s_%s[] = {\n%s\n};\n", $name,
        join(",\n", map { "    " . join(", ", map { sprintf "0x%08X", $_ } @$px[$_*8 .. $_*8+7]) } 0 .. 127));
    push @fams, "static const IconFamily f_$name = {\n    .large = {32,32,kIconColor32, NULL, NULL, s_$name},\n"
              . "    .small = {0,0,kIconColor32, NULL, NULL, NULL},\n    .hasSmall = false,\n};\n";
    push @rows, "    {" . abs($id) . ", &f_$name},"; $OWN{abs $id} = 1;
}
(my $nm = sub { my $i = shift; $i < 0 ? "n".-$i : "p$i" });

for my $id (@SICN_ONLY) {
    next if $big{$id};
    my ($body) = $gen =~ /static const uint32_t icon_SICN_${\ abs($id)}_16_16\[\] = \{(.*?)\};/s
        or do { warn "no SICN for $id\n"; next };
    my @s = map { hex } $body =~ /0x([0-9A-Fa-f]+)/g;
    die "SICN $id has " . scalar(@s) . " pixels" unless @s == 256;
    my @p;
    for my $y (0 .. 31) { for my $x (0 .. 31) { push @p, $s[(int($y/2))*16 + int($x/2)] } }
    emit($id, $nm->($id), \@p);
}

for my $id (sort keys %SVG) {
    my $f = "resources/icons/$SVG{$id}.svg"; die "missing $f" unless -f $f;
    open my $p, '-|', "magick -background none -density 512 $f -resize 32x32 -alpha on txt:-" or die;
    my @px = (0) x 1024; <$p>;
    while (<$p>) {
        next unless /^(\d+),(\d+): \((\d+),(\d+),(\d+),(\d+)\)/;
        my ($x, $y, $r, $g, $b, $a) = ($1, $2, $3, $4, $5, $6);
        $px[$y*32 + $x] = $a < 128 ? 0x00FFFFFF : (0xFF000000 | $r << 16 | $g << 8 | $b);
    }
    close $p;
    emit($id, $nm->($id), \@px);
}


# Simple drawn glyphs (speaker levels, suns, contrast circles), rendered with ImageMagick.
my $SPK = q{-fill black -stroke none -draw "polygon 4,12 9,12 15,6 15,26 9,20 4,20"};
sub arcs { my $n = shift; join ' ', map { my $r = (2 + 4*$_); sprintf('-fill none -stroke black -strokewidth 2 -draw "arc %d,%d %d,%d -50,50"', 15-$r, 16-$r, 15+$r, 16+$r) } 1..$n }
my $RAYS = join ' ', map { my $a = $_ * 3.14159265 / 4; sprintf('-draw "line %.1f,%.1f %.1f,%.1f"', 16+10.5*cos($a), 16+10.5*sin($a), 16+14*cos($a), 16+14*sin($a)) } 0..7;
my %DRAW = (
    -16487 => "$SPK",
    -16488 => "$SPK " . arcs(1),
    -16489 => "$SPK " . arcs(2),
    -16490 => "$SPK " . arcs(3),
    -16491 => "$SPK " . arcs(3) . q{ -stroke black -strokewidth 2 -draw "line 29,7 29,25"},
    -16492 => "$SPK " . arcs(3) . q{ -stroke black -strokewidth 2 -draw "line 29,7 29,25" -draw "line 31,9 31,23"},
    -20029 => "$SPK " . q{-stroke "#DD0806" -strokewidth 2 -draw "line 19,10 29,22" -draw "line 29,10 19,22"},
    -20013 => q{-fill none -stroke black -strokewidth 1 -draw "circle 16,16 16,12" } . $RAYS,
    -20012 => q{-fill "#FCF305" -stroke black -strokewidth 1 -draw "circle 16,16 16,8" } . $RAYS,
    -20011 => q{-fill white -stroke black -strokewidth 1 -draw "circle 16,16 16,7"},
    -20010 => q{-fill white -stroke black -strokewidth 1 -draw "circle 16,16 16,7" -fill black -draw "path 'M 16,7 A 9,9 0 0 0 16,25 Z'"},
);
for my $id (sort { $a <=> $b } keys %DRAW) {
    open my $p, '-|', "magick -size 32x32 xc:none +antialias $DRAW{$id} -alpha on txt:-" or die;
    my @px = (0x00FFFFFF) x 1024; <$p>;
    while (<$p>) {
        next unless /^(\d+),(\d+): \(\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+)\)/;
        my ($x, $y, $r, $g, $b, $a) = ($1, $2, $3, $4, $5, $6);
        $px[$y*32 + $x] = $a < 128 ? 0x00FFFFFF : (0xFF000000 | $r << 16 | $g << 8 | $b);
    }
    close $p;
    emit($id, $nm->($id), \@px);
}

my @alias;
for my $id (sort { $a <=> $b } keys %ALIAS) {
    my $base = $ALIAS{$id};
    die "alias base $base for $id has no 32x32 icon" unless $big{$base} || $big{-$base} || $big{abs $base} || exists $OWN{abs $base};
    push @alias, sprintf("    {%d, %d},", abs($id), abs($base));
}

open my $o, '>', 'src/Resources/generated/icon_standins.c' or die;
print $o <<"H";
/* Auto-generated by scripts/gen_icon_standins.pl. Do not edit.
 *
 * TEMPORARY stand-in icons for IDs the classic System/Finder/Appearance files
 * define but that have no imported art yet. Real art in the imported table
 * always wins; this file is only consulted after that lookup misses.
 */
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "Finder/Icon/icon_types.h"
#include "Resources/icons_generated.h"
#include "Finder/Icon/icon_standins.h"

H
print $o join("\n", @arrays), "\n", join("\n", @fams), "\n";
print $o "static const struct { int16_t id; const IconFamily* fam; } kOwn[] = {\n", join("\n", @rows), "\n    {0, NULL}\n};\n\n";
print $o "static const struct { int16_t id; int16_t base; } kAlias[] = {\n", join("\n", @alias), "\n    {0, 0}\n};\n\n";
print $o <<'C';
bool IconStandIn_Find(int16_t id, IconFamily* out) {
    int16_t key = id < 0 ? -id : id;
    for (int i = 0; kOwn[i].fam; i++)
        if (kOwn[i].id == key) { if (out) memcpy(out, kOwn[i].fam, sizeof(IconFamily)); return true; }
    for (int i = 0; kAlias[i].id; i++)
        if (kAlias[i].id == key) {
            int16_t b = kAlias[i].base;
            if (IconGen_FindByID(b, out) && out->large.w) return true;
            for (int j = 0; kOwn[j].fam; j++)
                if (kOwn[j].id == b) { if (out) memcpy(out, kOwn[j].fam, sizeof(IconFamily)); return true; }
            return false;
        }
    return false;
}
C
close $o;
printf "wrote icon_standins.c: %d own, %d alias\n", scalar(@rows), scalar(@alias);
