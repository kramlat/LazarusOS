#!/usr/bin/perl
# Builds a classic PICT v2 resource (indexed colour, PackBitsRect) from an image, so Mac tools and the
# Toolbox can read it: picSize, picFrame, the version/header opcodes, one PackBitsRect with a colour
# table, and the end opcode. 8 bits per pixel, at most 256 colours (quantized without dithering).
#   mkpict.pl IMAGE OUT.pict [MAXCOLORS]
use strict; use warnings;
my ($img, $out, $maxc) = @ARGV; die "usage: mkpict.pl IMAGE OUT.pict [MAXCOLORS]\n" unless defined $out; $maxc ||= 64;
my ($w, $h) = split ' ', `magick identify -format '%w %h' '$img'`;
my $rgb = `magick '$img' -background white -alpha remove -dither None -colors $maxc -depth 8 rgb:-`;
die "bad image data\n" unless length($rgb) == $w * $h * 3;
my (%idx, @pal, @pix);
for my $i (0 .. $w * $h - 1) {
    my $c = substr($rgb, $i * 3, 3);
    unless (exists $idx{$c}) { $idx{$c} = scalar @pal; push @pal, $c; }
    push @pix, $idx{$c};
}
die "too many colours\n" if @pal > 256;
sub packbits {                                    # PackBits: runs as (1-n, byte), literals as (n-1, bytes...)
    my @r = @_; my $o = ''; my $i = 0;
    while ($i < @r) {
        my $run = 1; $run++ while $i + $run < @r && $r[$i + $run] == $r[$i] && $run < 128;
        if ($run >= 3) { $o .= pack('cC', 1 - $run, $r[$i]); $i += $run; next; }
        my $j = $i; my $n = 0;
        while ($j < @r && $n < 128) { last if $j + 2 < @r && $r[$j] == $r[$j + 1] && $r[$j] == $r[$j + 2]; $j++; $n++; }
        $n ||= 1; $o .= pack('C', $n - 1) . pack('C*', @r[$i .. $i + $n - 1]); $i += $n;
    }
    return $o;
}
my $rowBytes = $w;
my $body = '';
for my $y (0 .. $h - 1) {
    my $p = packbits(@pix[$y * $w .. $y * $w + $w - 1]);
    $body .= ($rowBytes > 250 ? pack('n', length $p) : pack('C', length $p)) . $p;
}
$body .= "\0" if length($body) & 1;
my $ct = pack('NnnC0', 0, 0, $#pal) . join('', map { pack('n', $_) . join('', map { pack('n', ord($_) * 257) } split //, $pal[$_]) } 0 .. $#pal);
my $pm = pack('n n4 nnNNN nnnn NNN', 0x8000 | $rowBytes, 0, 0, $h, $w, 0, 0, 0, 0x00480000, 0x00480000, 0, 8, 1, 8, 0, 0, 0);
die "pixmap size ", length($pm) unless length($pm) == 46;
my $ops = pack('nn', 0x0011, 0x02FF) . pack('n', 0x0C00) . pack('nnNNn4N', 0xFFFE, 0, 0x00480000, 0x00480000, 0, 0, $h, $w, 0)
        . pack('n', 0x0098) . $pm . $ct . pack('n4', 0, 0, $h, $w) . pack('n4', 0, 0, $h, $w) . pack('n', 0) . $body
        . pack('n', 0x00FF);
my $pict = pack('n n4', 0, 0, 0, $h, $w) . $ops;
substr($pict, 0, 2) = pack('n', length($pict) & 0xFFFF);
open my $o, '>:raw', $out or die; print $o $pict; close $o;
printf "%s: PICT %dx%d, %d colours, %d bytes\n", $out, $w, $h, scalar @pal, length $pict;
