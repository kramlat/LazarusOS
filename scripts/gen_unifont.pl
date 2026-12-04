#!/usr/bin/perl
# Pack a Unifont .hex file into the ROM's glyph table.
# Usage: gen_unifont.pl IN.hex OUT.bin
# Layout (little endian): "UNIF", u32 count, u16 cp[count], u32 off[count], glyph bytes.
# off = byte offset from the start of the glyph data; bit 31 set = 16 px wide (32 bytes),
# otherwise 8 px wide (16 bytes). Rows are top to bottom, 16 rows, MSB = leftmost pixel.
use strict; use warnings;
my ($in, $out) = @ARGV;
open my $f, '<', $in or die "$in: $!";
my (@cp, @off, $data); $data = '';
while (<$f>) {
    chomp; next unless /^([0-9A-Fa-f]{4,6}):([0-9A-Fa-f]+)$/;
    my ($c, $h) = (hex $1, $2);
    my $bytes = pack 'H*', $h; my $n = length $bytes;
    die "bad glyph size for $1" unless $n == 16 || $n == 32;
    push @cp, $c; push @off, length($data) | ($n == 32 ? 0x80000000 : 0); $data .= $bytes;
}
close $f;
my @ix = sort { $cp[$a] <=> $cp[$b] } 0..$#cp;
open my $o, '>:raw', $out or die;
print $o 'UNIF', pack('V', scalar @ix);
print $o pack('v*', map { $cp[$_] } @ix);
print $o pack('V*', map { $off[$_] } @ix);
print $o $data; close $o;
