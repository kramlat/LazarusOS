#!/usr/bin/perl
# png2svg.pl - trace a flat-colour PNG icon into a layered SVG (ImageMagick + potrace).
#   perl scripts/png2svg.pl [-c COLORS] [-s SCALE] IN.png OUT.svg
# The image is reduced to COLORS flat colours (default 12); transparent pixels stay empty. Colours are
# painted largest first, and each layer's mask is its colour plus every colour painted after it, so
# the layers overlap and no hairline gaps show. SCALE (default 4) enlarges the bitmap before tracing
# so potrace has sub-pixel edges to follow; the SVG keeps the original width/height.
use strict;
use warnings;
use File::Temp qw(tempdir);

my ($colors, $scale) = (12, 4);
while (@ARGV && $ARGV[0] =~ /^-([cs])$/) {
    my $o = shift; my $v = shift;
    if ($o eq '-c') { $colors = $v } else { $scale = $v }
}
my ($in, $out) = @ARGV;
die "usage: png2svg.pl [-c COLORS] [-s SCALE] IN.png OUT.svg\n" unless defined $out;

my $tmp = tempdir(CLEANUP => 1);
my ($w, $h) = split ' ', `magick identify -format '%w %h' "$in"`;
my ($bw, $bh) = ($w * $scale, $h * $scale);

sub run { system(@_) == 0 or die "failed: @_\n" }

run('magick', $in, '-filter', 'Lanczos', '-resize', "${bw}x${bh}!", "$tmp/big.png");
run('magick', "$tmp/big.png", '-alpha', 'extract', '-threshold', '50%', "$tmp/alpha.png");   # white = opaque
run('magick', "$tmp/big.png", '-background', 'white', '-alpha', 'remove', '-alpha', 'off',
    '+dither', '-colors', $colors, '-depth', '8', "$tmp/q.png");

# the reduced colours, counted over opaque pixels only
sub histogram {
    my %area;
    open(my $hist, '-|', 'magick', "$tmp/q.png", "$tmp/alpha.png", '-compose', 'CopyOpacity', '-composite',
         '-format', '%c', 'histogram:info:-') or die;
    while (<$hist>) {
        next unless /^\s*(\d+):.*?(#[0-9A-Fa-f]{8})/;
        my ($n, $c) = ($1, uc $2);
        next unless substr($c, 7) eq 'FF';
        $area{substr($c, 0, 7)} += $n;
    }
    close $hist;
    return %area;
}
my %area = histogram();
# Outlines are thin, so scaling and quantizing leaves them dark grey; anything this dark is meant to be black.
my @dark = grep { my @c = map { hex } /^#(..)(..)(..)$/; 0.299 * $c[0] + 0.587 * $c[1] + 0.114 * $c[2] < 64 } keys %area;
if (@dark) {
    run('magick', "$tmp/q.png", (map { ('-fill', 'black', '-opaque', $_) } @dark), "$tmp/q2.png");
    rename "$tmp/q2.png", "$tmp/q.png" or die;
    %area = histogram();
}
my @order = sort { $area{$b} <=> $area{$a} || $a cmp $b } keys %area;

# Small sources are pixel art: draw the traced shapes without anti-aliasing so they land on the same pixels.
my $crisp = ($w <= 128 && $h <= 128) ? ' shape-rendering="crispEdges"' : '';
my $svg = qq{<svg xmlns="http://www.w3.org/2000/svg"$crisp width="$w" height="$h" viewBox="0 0 $w $h">\n};
# one mask per colour (black = that colour), built one colour at a time so replacements cannot collide
for my $i (0 .. $#order) {
    run('magick', "$tmp/q.png", '-alpha', 'set', '-fuzz', '0', '-transparent', $order[$i], '-alpha', 'extract',
        '-colorspace', 'Gray', "$tmp/s$i.png");     # transparent -> black: the pixels of this colour
}
my $acc;
my @mask;
for my $i (reverse 0 .. $#order) {      # layer i = colour i plus every colour painted after it
    my $m = "$tmp/m$i.pbm";
    if (defined $acc) {
        run('magick', $acc, "$tmp/s$i.png", '-compose', 'Multiply', '-composite', "$tmp/acc$i.png");
    } else {
        run('magick', "$tmp/s$i.png", "$tmp/acc$i.png");
    }
    $acc = "$tmp/acc$i.png";
    run('magick', $acc, '(', "$tmp/alpha.png", '-negate', ')', '-compose', 'Lighten', '-composite',
        '-threshold', '50%', $m);
    $mask[$i] = $m;
}
for my $i (0 .. $#order) {
    my $m = $mask[$i];
    run('potrace', '-b', 'svg', '--flat', '-t', '3', '-a', '1.0', '-O', '0.3',
        '-W', "${w}pt", '-H', "${h}pt", '-o', "$tmp/l$i.svg", $m);
    open(my $f, '<', "$tmp/l$i.svg") or die;
    my $t = do { local $/; <$f> };
    close $f;
    $t =~ m{(<g .*?</g>)}s or die "no path group in layer $i\n";
    (my $g = $1) =~ s/fill="#000000"/fill="$order[$i]"/;
    $svg .= "  $g\n";
}
$svg .= "</svg>\n";
open(my $o, '>', $out) or die "$out: $!";
print $o $svg;
close $o;
