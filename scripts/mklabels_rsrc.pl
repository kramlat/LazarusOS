#!/usr/bin/perl
# Writes the default Finder label resources as binary files for mkrsrc.pl:
#   OUTDIR/labels_str.bin  the STR# -16505 body (seven Pascal strings, Label-menu order)
#   OUTDIR/labels_clut.bin the clut -16505 body (seven ColorSpecs)
# Keep the defaults in step with src/Finder/finder_labels.c.
use strict; use warnings;
my $d = shift or die "usage: mklabels_rsrc.pl OUTDIR\n";
my @names = ('Essential', 'Hot', 'In Progress', 'Cool', 'Personal', 'Project 1', 'Project 2');
my @rgb = (0xFF8000, 0xE01010, 0xF0188C, 0x10A8F0, 0x1818D8, 0x107018, 0x6A3A10);
open my $s, '>:raw', "$d/labels_str.bin" or die; print $s pack('n', 7), map { pack('C/a*', $_) } @names; close $s;
open my $c, '>:raw', "$d/labels_clut.bin" or die;
print $c pack('NnN', 0, 0, 0) =~ s/^(.{6}).*/$1/sr, pack('n', 6);        # ctSeed, ctFlags, ctSize = 6
for my $i (0 .. 6) { my ($r, $g, $b) = (($rgb[$i] >> 16) & 255, ($rgb[$i] >> 8) & 255, $rgb[$i] & 255); print $c pack('nnnn', $i, $r * 257, $g * 257, $b * 257); }
close $c;
