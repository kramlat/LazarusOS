#!/usr/bin/perl
# Writes the Finder's file-type tables as binary files for mkrsrc.pl:
#   OUTDIR/fmap_icons.bin  'fmap' -6046: the type -> icon table, in the System file's own format: rows of OSType, SInt16 icon ID
#                          (normal), SInt16 icon ID (the same here), ended by a row of zeros. The IDs are the classic Icon
#                          Services ones for clippings, so the art goes in as 'ICN#' (and icl4, icl8, ics#...) with these IDs:
#                          clpu -3800 (unknown), clpp -3801 (picture), clpt -3802 (text), clps -3803 (sound); and the desk accessories
#                          (dfil, APPD, DRVR, deka) -3991.
#   OUTDIR/fmap_kinds.bin  'fmap' 9710: type -> kind: rows of OSType, UInt32 index (from 0) into 'STR#' 9700, ended by zeros.
#   OUTDIR/kinds_str.bin   'STR#' 9700: the kind names, as a clipping is called in a Finder list.
use strict; use warnings;
my $d = shift or die "usage: mkfmap.pl OUTDIR\n";
my @clip = (['clpu', -3800, 'clipping'], ['clpp', -3801, 'picture clipping'], ['clpt', -3802, 'text clipping'], ['clps', -3803, 'sound clipping']);
sub out { my ($n, $bytes) = @_; open my $f, '>:raw', "$d/$n" or die "$d/$n: $!"; print $f $bytes; close $f; }
my @icons = ((map { [$_->[0], $_->[1]] } @clip), (map { [$_, -3991] } qw(dfil APPD DRVR deka)), ["suit", -3700], ["DFIL", -3701], ["sdev", -3710]);
out('fmap_icons.bin', join('', map { pack('a4 n n', $_->[0], $_->[1] & 0xFFFF, $_->[1] & 0xFFFF) } @icons) . "\0" x 8);
out('fmap_kinds.bin', join('', map { pack('a4 N', $clip[$_][0], $_) } 0 .. $#clip) . "\0" x 8);
out('kinds_str.bin', pack('n', scalar @clip) . join('', map { pack('C a*', length $_->[2], $_->[2]) } @clip));
