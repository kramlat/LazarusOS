#!/usr/bin/perl
# Builds a classic 'ppat' (pixel pattern) resource from an image, in the layout Inside Macintosh /
# the Desktop Patterns control panel use: a 28-byte PixPat header, a 50-byte PixMap, the pixel data,
# and (for indexed depths) a color table. Direct color is stored as 32-bit xRGB, so the tile keeps every
# colour exactly; the tile keeps the image's own size (power-of-two sides, 8..128).
#   mkppat.pl IMAGE OUT.ppat
use strict; use warnings;
my ($img, $out) = @ARGV; die "usage: mkppat.pl IMAGE OUT.ppat\n" unless defined $out;
my ($w, $h) = split ' ', `magick identify -format '%w %h' '$img'`;
for my $d ($w, $h) { die "tile sides must be powers of two between 8 and 128 (got ${w}x$h)\n" unless $d >= 8 && $d <= 128 && ($d & ($d - 1)) == 0; }
my $rgb = `magick '$img' -background white -alpha remove -depth 8 rgb:-`;
die "bad image data\n" unless length($rgb) == $w * $h * 3;
# 8x8 1-bit fallback for 1-bit displays: the tile scaled to 8x8 and thresholded at mid-grey
my $gray = `magick '$img' -background white -alpha remove -resize 8x8! -colorspace Gray -depth 8 gray:-`;
my $pat1 = ''; for my $y (0 .. 7) { my $b = 0; for my $x (0 .. 7) { $b = ($b << 1) | (ord(substr($gray, $y * 8 + $x, 1)) < 128 ? 1 : 0); } $pat1 .= chr($b); }
my $rowBytes = $w * 4;
my $pixels = ''; for my $i (0 .. $w * $h - 1) { my ($r, $g, $b) = unpack('CCC', substr($rgb, $i * 3, 3)); $pixels .= pack('CCCC', 0, $r, $g, $b); }
my $mapOff = 28; my $dataOff = $mapOff + 50;
my $header = pack('nNNNnN', 2, $mapOff, $dataOff, 0, 0xFFFF, 0) . $pat1;               # patType 2 = RGB (direct color) pattern; indexed ones are patType 1
my $pixmap = pack('Nn n4 nnNNN nnnn NNN', 0, 0x8000 | $rowBytes, 0, 0, $h, $w,        # baseAddr, rowBytes|0x8000, bounds t,l,b,r
                  0, 0, 0, 0x00480000, 0x00480000,                                      # version, packType, packSize, hRes, vRes (72 dpi)
                  16, 32, 3, 8, 0, 0, 0);                                               # RGBDirect, 32 bpp, 3 components of 8 bits, planeBytes, pmTable, reserved
die "header size\n" unless length($header) == 28 && length($pixmap) == 50;
open my $o, '>:raw', $out or die "$out: $!"; print $o $header . $pixmap . $pixels; close $o;
printf "%s: ppat %dx%d, 32-bit, %d bytes\n", $out, $w, $h, 78 + length $pixels;
