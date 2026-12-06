#!/usr/bin/perl
# The System file's own menu definitions: MBDF 0 (the menu bar) and MDEF 0 (a pull-down menu).
#   mkmenudef.pl OUTDIR   -> OUTDIR/MBDF_0.bin, OUTDIR/MDEF_0.bin and OUTDIR/args.txt (mkdisk "r:" arguments)
#
# These are LazarusOS's own data records, not Apple's code resources (all fields big-endian):
#   MBDF: int16 version (1), int16 bar height in pixels
#   MDEF: int16 version (1), int16 shadow thickness, then five 0xAARRGGBB colours:
#         face, separator dark, separator light, shadow, selection
# MenuDefProcs.c loads them at boot and falls back to its built-in values if one is missing or malformed.
use strict; use warnings;
my $out = shift or die "usage: mkmenudef.pl OUTDIR\n";
mkdir $out;

my $height = 20;
my $shadow = 3;
my @colours = (0xFFD6D6D6, 0xFF9A9A9A, 0xFFF2F2F2, 0xFF434343, 0xFF7E43FF);   # face, rule dark, rule light, shadow, selection (purple)

open my $f, '>:raw', "$out/MBDF_0.bin" or die; print $f pack('nn', 1, $height); close $f;
open $f, '>:raw', "$out/MDEF_0.bin" or die; print $f pack('nnN5', 1, $shadow, @colours); close $f;

open my $a, '>', "$out/args.txt" or die;
print $a join(' ', "r:MBDF:0:Menu_bar:$out/MBDF_0.bin", "r:MDEF:0:Pull-down_menu:$out/MDEF_0.bin"), "\n"; close $a;
print "wrote MBDF 0 and MDEF 0\n";
