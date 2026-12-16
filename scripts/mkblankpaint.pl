#!/usr/bin/perl
# A blank MacPaint document (576 x 720, one bit, the classic PNTG layout): the 512-byte header, then 720 PackBits rows of 72 zero
# bytes. It is the data fork of the stationery pad System Folder:Templates:MacPaint Black & White Image.
#   mkblankpaint.pl OUT
use strict; use warnings;
my $out = shift or die "usage: mkblankpaint.pl OUT\n";
my $hdr = "\0" x 512;
substr($hdr, 0, 4) = pack('N', 2);                      # version
my $row = pack('CC', 257 - 72, 0);                      # 72 bytes of 0, one run
open my $f, '>:raw', $out or die "$out: $!";
print $f $hdr, $row x 720;
close $f;
