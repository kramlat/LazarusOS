#!/usr/bin/perl
# The startup card's other depths and sizes, as the real System has them for its "Mac OS" logo:
#   -16506 colour (the Makefile's startup_sun.pict)    -16503 colour, smaller
#   -16505 four greys                                   -16502 four greys, smaller
#   -16504 1-bit black and white                        -16501 1-bit, smaller
#   mksunvars.pl STARTUP_SUN.png OUTDIR   -> OUTDIR/<id>.pict and OUTDIR/args.txt (mkdisk "r:" arguments)
# Needs ImageMagick (magick) and scripts/mkpict.pl.
use strict; use warnings;
my ($png, $out) = @ARGV; die "usage: mksunvars.pl STARTUP_SUN.png OUTDIR\n" unless defined $out;
mkdir $out;
my $SMALL = "65%";                                                     # the real smaller card is about two thirds the size
my @v = (
    # id,    size,    filter chain,                                                                  colours, name
    [-16505, '100%', '-colorspace Gray -dither None -colors 4',        4, 'Startup logo, grey'],
    [-16504, '100%', '-colorspace Gray -threshold 40%',                2, 'Startup logo, black and white'],
    [-16503, $SMALL, '',                                              48, 'Startup logo, small'],
    [-16502, $SMALL, '-colorspace Gray -dither None -colors 4',        4, 'Startup logo, small grey'],
    [-16501, $SMALL, '-colorspace Gray -threshold 40%',                2, 'Startup logo, small black and white'],
);
my @args;
for my $v (@v) {
    my ($id, $size, $chain, $colors, $name) = @$v;
    my $n = -$id;
    my $tmp = "$out/$n.png";
    system("magick '$png' -background white -alpha remove -filter Lanczos -resize $size $chain '$tmp'") == 0 or die "magick failed\n";
    system("perl scripts/mkpict.pl '$tmp' '$out/$n.pict' $colors") == 0 or die "mkpict failed\n";
    (my $nm = $name) =~ s/ /_/g;                                       # the args file is split on spaces
    push @args, "r:PICT:$id:$nm:$out/$n.pict";
}
open my $a, '>', "$out/args.txt" or die; print $a join(' ', @args), "\n"; close $a;
print "wrote ", scalar(@v), " startup logo PICTs\n";
