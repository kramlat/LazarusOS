#!/usr/bin/perl
# Builds the resource fork that gives a file its own icon, the classic way: a BNDL (bundle) naming the file's creator,
# a FREF (file reference) mapping its file type to a local icon number, and the icon family itself.
#   mkbundle.pl OUT.rsrc CREATOR TYPE ICON.svg|png [NAME]
# Resources written (all ID 128): BNDL, FREF, ICN# + ics# (1-bit, with mask), icl8 + ics8 (8-bit, the standard Mac
# palette), and the signature resource (type CREATOR, ID 0, a version-less Pascal string of NAME).
# Needs ImageMagick (magick), rsvg-convert (for SVG art) and scripts/mkrsrc.pl. The outline of the artwork is thickened before it is scaled so it
# survives at 32 and 16 pixels (as scripts/gen_folder_icon.sh does).
use strict; use warnings; use File::Temp qw(tempdir);
my ($out, $creator, $type, $png, $name) = @ARGV;
die "usage: mkbundle.pl OUT.rsrc CREATOR TYPE ICON.svg|png [NAME]\n" unless defined $png;
die "creator and type are four characters\n" unless length($creator) == 4 && length($type) == 4;
$name //= $creator;
my $t = tempdir(CLEANUP => 1);

# The standard Macintosh 8-bit palette: the 6x6x6 colour cube from white (index 0), then 10-step ramps of red, green, blue
# and gray, and black last.
my @pal;
for my $r (0 .. 5) { for my $g (0 .. 5) { for my $b (0 .. 5) {
    next if $r == 5 && $g == 5 && $b == 5;                                   # black is the last entry
    push @pal, [ map { 255 - 51 * $_ } ($r, $g, $b) ];
} } }
my @ramp = (0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11);
push @pal, [$_, 0, 0] for @ramp; push @pal, [0, $_, 0] for @ramp; push @pal, [0, 0, $_] for @ramp; push @pal, [$_, $_, $_] for @ramp;
push @pal, [0, 0, 0];
die "palette is " . scalar(@pal) . " entries\n" unless @pal == 256;
sub nearest { my ($r, $g, $b) = @_; my ($best, $bd) = (0, 1e12);
    for my $i (0 .. 255) { my $d = ($r - $pal[$i][0]) ** 2 + ($g - $pal[$i][1]) ** 2 + ($b - $pal[$i][2]) ** 2; if ($d < $bd) { $bd = $d; $best = $i; } }
    return $best; }

# the artwork at SIZE x SIZE: RGBA bytes, alpha thresholded (the icon port writes pixels without blending)
sub render {
    my ($size, $dilate) = @_;
    my $pad = "$t/pad.png"; my $rgba = "$t/r$size.rgba";
    my $src = $png =~ /\.svg$/ ? "rsvg-convert '$png' | magick png:-" : "magick '$png'";
    system("$src -bordercolor none -border 24 '$pad'") == 0 or die;
    my $dims = `magick identify -format '%wx%h' '$pad'`;
    system("magick '$pad' \\( -size $dims xc:black \\) \\( '$pad' -background white -alpha remove -colorspace Gray -threshold 25% -negate -morphology Dilate Disk:$dilate \\) "
         . "-composite -trim +repage -filter Lanczos -resize " . ($size - 2) . "x" . ($size - 2) . " -gravity center -background none -extent ${size}x$size "
         . "-channel A -threshold 50% +channel -depth 8 rgba:'$rgba'") == 0 or die "magick failed\n";
    open my $h, '<:raw', $rgba or die; local $/; my $d = <$h>; close $h;
    return $d;
}
sub icons {
    my ($size, $dilate) = @_;
    my $d = render($size, $dilate); my $n = $size * $size;
    my ($pix, $img, $mask) = ('', '', '');
    my @bitsI = (0) x $n; my @bitsM = (0) x $n;
    for my $i (0 .. $n - 1) {
        my ($r, $g, $b, $a) = unpack('C4', substr($d, $i * 4, 4));
        if ($a == 0) { $pix .= chr(0); next; }                                 # transparent: white, outside the mask
        $pix .= chr(nearest($r, $g, $b)); $bitsM[$i] = 1;
        $bitsI[$i] = (0.299 * $r + 0.587 * $g + 0.114 * $b < 124) ? 1 : 0;
    }
    $img  .= pack('B*', join '', @bitsI[$_ * $size .. $_ * $size + $size - 1]) for 0 .. $size - 1;
    $mask .= pack('B*', join '', @bitsM[$_ * $size .. $_ * $size + $size - 1]) for 0 .. $size - 1;
    return ($img . $mask, $pix);
}
my ($icn, $icl8) = icons(32, 4);
my ($ics, $ics8) = icons(16, 8);

# BNDL: owner name, owner ID, (types - 1), then per type: its name, (count - 1), (local ID, resource ID) pairs
my $bndl = pack('a4 n n', $creator, 0, 1) . pack('a4 n n n', 'ICN#', 0, 0, 128) . pack('a4 n n n', 'FREF', 0, 0, 128);
my $fref = pack('a4 n C', $type, 0, 0); $fref .= "\0" if length($fref) % 2;     # the file type, its icon's local ID, an empty name
my %file = ('BNDL' => $bndl, 'FREF' => $fref, 'ICN#' => $icn, 'ics#' => $ics, 'icl8' => $icl8, 'ics8' => $ics8);
my @args;
for my $k (sort keys %file) { my $f = "$t/$k.bin"; $f =~ s/#/_/; open my $h, '>:raw', $f or die; print $h $file{$k}; close $h; push @args, "-r '$k:128:$name:$f'"; }
my $sig = "$t/sig.bin"; open my $s, '>:raw', $sig or die; print $s pack('C/a*', $name); close $s;
push @args, "-r '$creator:0:$name:$sig'";
system("perl " . ($0 =~ s{[^/]*$}{}r) . "mkrsrc.pl '$out' " . join(' ', @args) . " >/dev/null") == 0 or die "mkrsrc failed\n";
print "wrote $out ($creator/$type bundle, 32 and 16 pixel icons)\n";
