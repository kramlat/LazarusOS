#!/usr/bin/perl
# Builds the icon families of the icons we draw ourselves (resources/icons/*.svg) as classic resources, so the System file
# carries them the way Mac OS 8/9 does: 24-bit colour with an 8-bit mask as well as the old 1-, 4- and 8-bit depths.
#   mkicons.pl OUT.rsrc
# For each icon ID in @ICONS below, resource ID = the icon ID (negative for the System file's own icons), it writes
#   'icns'                the Icon Services family: ih32/h8mk (48x48), il32/l8mk (32x32), is32/s8mk (16x16) -- 24-bit RGB, RLE
#                         packed, with an 8-bit alpha mask -- plus ICN#, ics#, icl4, icl8, ics4, ics8
#   ICN# icl4 icl8        32x32: 1-bit + mask, 4-bit, 8-bit (the standard Mac palettes)
#   ics# ics4 ics8        16x16: the same
#   icm# icm4 icm8        the mini icons, 16x12: the same
# Needs ImageMagick (magick), rsvg-convert and scripts/mkrsrc.pl. As in scripts/gen_folder_icon.sh the dark outline of the
# art is thickened before it is scaled down, so it survives at small sizes (DILATE = radius in source pixels, per size).
use strict;
use warnings;
use File::Temp qw(tempdir);

# Another program's icons (see scripts/mkmacpaint_rsrc.pl): mkicons.pl OUT.rsrc --icon ID:SVGFILE:D32:D16 ... [--res TYPE:ID:NAME:FILE ...]
# builds just those families (SVGFILE is a path), and carries the extra raw resources along.
my $out = shift or die "usage: mkicons.pl OUT.rsrc [--icon ID:SVGFILE:D32:D16 ...] [--res TYPE:ID:NAME:FILE ...]\n";
my (@extraIcons, @extraRes);
while (@ARGV) {
    my $a = shift;
    if ($a eq '--icon') { push @extraIcons, [ split /:/, shift ] }
    elsif ($a eq '--res') { push @extraRes, shift }
    else { die "mkicons.pl: unknown argument $a\n" }
}
my $here = $0 =~ s{[^/]*$}{}r;
my $tmp = tempdir(CLEANUP => 1);

# resource ID, SVG, outline dilation at 32 px, at 16 px (also used for the 16x12 mini icon)
my @ICONS = (
    [-3800, 'clipping',                    4, 8],
    [-3801, 'clipping_picture',            4, 8],
    [-3802, 'clipping_text',               4, 8],
    [-3803, 'clipping_sound',              4, 8],
    [-3700, 'suitcase',                    2, 3],
    [-3701, 'da_suitcase',                 2, 3],
    [-3702, 'folder_help',                 4, 8],
    [-3703, 'folder_appearance',           4, 8],
    [-3704, 'folder_application_support',  4, 8],
    [-3705, 'folder_applications',         4, 8],
    [-3706, 'folder_colorsync_profiles',            4, 8],
    [-3707, 'folder_contextual_menu_items',         4, 8],
    [-3708, 'folder_control_strip_modules',         4, 8],
    [-3709, 'folder_documents',                     4, 8],
    [-3710, 'control_strip_module',                 4, 8],
    [-3711, 'folder_templates',                     4, 8],
    [-3712, 'optical',                              4, 8],
    [-3713, 'monitors_sound',                       4, 8],
    [-3992, 'desktop',                     4, 8],
    [-3991, 'desk_accessory',              2, 3],
    [-3996, 'application',                 2, 3],
    [-3989, 'shlb',                        2, 3],               # shared libraries ('shlb': CarbonLib, POSIXLib ...): a stack of books
    [-3990, 'gibbly',                      2, 3],               # 'gbly' files: a patch for the System (see scripts/mkfref.pl)
);

# The standard Macintosh 8-bit palette: the 6x6x6 colour cube from white (index 0), then 10-step ramps of red, green, blue
# and gray, and black last.
my @pal8;
for my $r (0 .. 5) { for my $g (0 .. 5) { for my $b (0 .. 5) {
    next if $r == 5 && $g == 5 && $b == 5;                                   # black is the last entry
    push @pal8, [ map { 255 - 51 * $_ } ($r, $g, $b) ];
} } }
my @ramp = (0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11);
push @pal8, [$_, 0, 0] for @ramp; push @pal8, [0, $_, 0] for @ramp; push @pal8, [0, 0, $_] for @ramp; push @pal8, [$_, $_, $_] for @ramp;
push @pal8, [0, 0, 0];
die "8-bit palette is " . scalar(@pal8) . " entries\n" unless @pal8 == 256;
# The standard 4-bit palette, in the order of the System's 'clut' 4: white, yellow, orange, red, magenta, purple, blue, cyan,
# green, dark green, brown, tan, light gray, medium gray, dark gray, black.
my @pal4 = map { [ map { hex } /(..)(..)(..)/ ] } qw(FFFFFF FCF305 FF6402 DD0806 F20884 4600A5 0000D4 02ABEA
                                                     1FB714 006412 562C05 90713A C0C0C0 808080 404040 000000);

sub nearest {
    my ($pal, $r, $g, $b) = @_;
    my ($best, $bd) = (0, 1e12);
    for my $i (0 .. $#$pal) {
        my $d = ($r - $pal->[$i][0]) ** 2 + ($g - $pal->[$i][1]) ** 2 + ($b - $pal->[$i][2]) ** 2;
        ($best, $bd) = ($i, $d) if $d < $bd;
    }
    return $best;
}

# the art at W x H as straight RGBA bytes (the picture is fitted inside, a pixel narrower on every side, and centred)
sub render {
    my ($svg, $w, $h, $dilate) = @_;
    my $pad = "$tmp/pad.png";
    my $rgba = "$tmp/r.rgba";
    system("rsvg-convert '$svg' | magick png:- -bordercolor none -border 24 '$pad'") == 0 or die "rsvg-convert/magick: $svg\n";
    my $dims = `magick identify -format '%wx%h' '$pad'`;
    system("magick '$pad' \\( -size $dims xc:black \\) \\( '$pad' -background white -alpha remove -colorspace Gray -threshold 25% -negate "
         . "-morphology Dilate Disk:$dilate \\) -composite -trim +repage -filter Lanczos -resize " . ($w - 2) . 'x' . ($h - 2)
         . " -gravity center -background none -extent ${w}x$h -depth 8 rgba:'$rgba'") == 0 or die "magick failed: $svg\n";
    open my $f, '<:raw', $rgba or die;
    local $/;
    my $d = <$f>;
    close $f;
    return $d;
}

# the 1-bit image and mask (rows padded to whole bytes), from the pixels at alpha >= 128
sub bits {
    my ($px, $w, $h) = @_;
    my (@img, @mask);
    for my $i (0 .. $w * $h - 1) {
        my ($r, $g, $b, $a) = @{ $px->[$i] };
        push @mask, $a >= 128 ? 1 : 0;
        push @img, ($a >= 128 && 0.299 * $r + 0.587 * $g + 0.114 * $b < 124) ? 1 : 0;
    }
    my ($im, $mk) = ('', '');
    for my $y (0 .. $h - 1) {
        $im .= pack('B*', join '', @img[$y * $w .. $y * $w + $w - 1]);
        $mk .= pack('B*', join '', @mask[$y * $w .. $y * $w + $w - 1]);
    }
    return ($im, $mk);
}

# indexed pixels: BITS = 8 or 4; transparent pixels are index 0 (white)
sub indexed {
    my ($px, $w, $h, $bits) = @_;
    my $pal = $bits == 8 ? \@pal8 : \@pal4;
    my @idx = map { $_->[3] >= 128 ? nearest($pal, @{$_}[0 .. 2]) : 0 } @$px;
    return $bits == 8 ? pack('C*', @idx) : pack('(H2)*', map { sprintf('%x%x', $idx[$_ * 2], $idx[$_ * 2 + 1]) } 0 .. @idx / 2 - 1);
}

# Icon Services run-length packing of one channel: a control byte below 0x80 copies (n + 1) bytes, 0x80 and up repeats the
# next byte (n - 0x80 + 3) times.
sub rle {
    my @b = unpack('C*', shift);
    my $o = '';
    my $i = 0;
    while ($i < @b) {
        my $run = 1;
        $run++ while $i + $run < @b && $b[$i + $run] == $b[$i] && $run < 130;
        if ($run >= 3) {
            $o .= pack('CC', 0x80 + $run - 3, $b[$i]);
            $i += $run;
        } else {
            my $j = $i;
            my $n = 0;
            while ($j + $n < @b && $n < 128) {
                last if $j + $n + 2 < @b && $b[$j + $n] == $b[$j + $n + 1] && $b[$j + $n] == $b[$j + $n + 2];
                $n++;
            }
            $n = 1 if $n == 0;
            $o .= pack('C', $n - 1) . pack('C*', @b[$j .. $j + $n - 1]);
            $i += $n;
        }
    }
    return $o;
}

sub rgb32 {   # is32/il32/ih32: the red, green and blue planes, each packed on its own
    my ($px) = @_;
    my @pl = ('', '', '');
    for my $p (@$px) { my $a = $p->[3] ? 1 : 0; $pl[$_] .= chr($a ? $p->[$_] : 0) for 0 .. 2 }
    return join '', map { rle($_) } @pl;
}

sub element { my ($type, $data) = @_; return pack('a4 N', $type, 8 + length $data) . $data }

my @args;
sub add {
    my ($type, $id, $name, $data) = @_;
    (my $file = "$tmp/${type}_$id.bin") =~ s/#/_/g;
    open my $h, '>:raw', $file or die;
    print $h $data;
    close $h;
    push @args, "-r '$type:$id:$name:$file'";
}

@ICONS = @extraIcons if @extraIcons;
for my $ic (@ICONS) {
    my ($id, $name, $d32, $d16, $rname) = @$ic;                # $rname: the resource's name, if it is not the SVG's path
    my $svg = @extraIcons ? $name : "resources/icons/$name.svg";
    my %px;
    for my $s ([48, 48, int($d32 * 1.5 + 0.5)], [32, 32, $d32], [16, 16, $d16], [16, 12, $d16]) {
        my ($w, $h, $d) = @$s;
        my $raw = render($svg, $w, $h, $d);
        $px{"${w}x$h"} = [ map { [ unpack('C4', substr($raw, $_ * 4, 4)) ] } 0 .. $w * $h - 1 ];
    }
    my %res;
    my ($im32, $mk32) = bits($px{'32x32'}, 32, 32);
    my ($im16, $mk16) = bits($px{'16x16'}, 16, 16);
    my ($im12, $mk12) = bits($px{'16x12'}, 16, 12);
    $res{'ICN#'} = $im32 . $mk32;
    $res{'icl4'} = indexed($px{'32x32'}, 32, 32, 4);
    $res{'icl8'} = indexed($px{'32x32'}, 32, 32, 8);
    $res{'ics#'} = $im16 . $mk16;
    $res{'ics4'} = indexed($px{'16x16'}, 16, 16, 4);
    $res{'ics8'} = indexed($px{'16x16'}, 16, 16, 8);
    $res{'icm#'} = $im12 . $mk12;
    $res{'icm4'} = indexed($px{'16x12'}, 16, 12, 4);
    $res{'icm8'} = indexed($px{'16x12'}, 16, 12, 8);
    my $alpha = sub { pack('C*', map { $_->[3] } @{ $px{ $_[0] } }) };
    my $family = join '', map { element(@$_) } (
        ['ih32', rgb32($px{'48x48'})], ['h8mk', $alpha->('48x48')],
        ['il32', rgb32($px{'32x32'})], ['l8mk', $alpha->('32x32')],
        ['is32', rgb32($px{'16x16'})], ['s8mk', $alpha->('16x16')],
        ['ICN#', $res{'ICN#'}], ['icl4', $res{'icl4'}], ['icl8', $res{'icl8'}],
        ['ics#', $res{'ics#'}], ['ics4', $res{'ics4'}], ['ics8', $res{'ics8'}],
    );
    $res{'icns'} = pack('a4 N', 'icns', 8 + length $family) . $family;
    add($_, $id, $rname // $name, $res{$_}) for sort keys %res;
}

push @args, map { "-r '$_'" } @extraRes;
system("perl ${here}mkrsrc.pl '$out' " . join(' ', @args) . ' >/dev/null') == 0 or die "mkrsrc failed\n";
print "wrote $out (" . scalar(@ICONS) . " icon families)\n";
