#!/usr/bin/perl
# Derive the colour watch frames (resources/cursors/crsr_N.png) from the CURS
# frames (watch_N.png).
#
# What is the same in every frame (strap and case outline) stays; what differs
# is the hand, so the hand is coloured and the strap gets a fill. The face is the
# white inside the case. If an exact colour frame is supplied as
# resources/cursors/crsr_src.png (with its CURS frame number in crsr_src.frame),
# its colours are used instead of the built-in palette.
use strict; use warnings;
use FindBin;
chdir "$FindBin::Bin/.." or die;

my $N = scalar(() = glob "resources/cursors/watch_*.png");
my %PAL = (outline => [0,0,0], strap => [0x5E,0x6E,0x9E], face => [255,255,255], hand => [0xC0,0x30,0x30]);

# Optional: take the palette from a supplied exact frame.
if (-f "resources/cursors/crsr_src.png") {
    my $f = 0;
    if (open my $fh, '<', "resources/cursors/crsr_src.frame") { $f = <$fh> + 0; close $fh }
    my %src = readpng("resources/cursors/crsr_src.png");
    my %cur = readpng("resources/cursors/watch_$f.png");
    my %all;  # pixels black in every CURS frame = static outline/strap
    my @fr = map { { readpng("resources/cursors/watch_$_.png") } } 0..$N-1;
    for my $k (keys %{$fr[0]}) { $all{$k} = 1 if $fr[0]{$k} eq 'B' and !grep { $fr[$_]{$k} ne 'B' } 1..$N-1 }
    for my $k (keys %cur) {
        next unless $cur{$k} eq 'B' and !$all{$k};
        $PAL{hand} = $src{$k} if $src{$k};          # a hand pixel in the supplied frame
    }
    for my $k (keys %src) { $PAL{face} = $src{$k} if $cur{$k} eq 'W' and !$all{$k} and ref $src{$k} }
}

# classify each frame's pixels: B black, W white, '.' transparent
my @fr = map { { readpng("resources/cursors/watch_$_.png") } } 0..$N-1;
my %static;
for my $k (keys %{$fr[0]}) {
    $static{$k} = 1 if $fr[0]{$k} eq 'B' and !grep { $fr[$_]{$k} ne 'B' } 1..$N-1;
}
for my $i (0..$N-1) {
    my @lines;
    for my $y (0..15) { for my $x (0..15) {
        my $k = "$x,$y"; my $c = $fr[$i]{$k}; my @rgba;
        if ($c eq '.')                { @rgba = (0,0,0,0) }
        elsif ($c eq 'W')             { @rgba = (@{$PAL{face}}, 255) }
        elsif (!$static{$k})          { @rgba = (@{$PAL{hand}}, 255) }          # the hand
        else {                                                                  # outline or strap
            my $edge = 0;
            for my $d ([1,0],[-1,0],[0,1],[0,-1]) {
                my $n = ($x+$d->[0]).",".($y+$d->[1]);
                $edge = 1 if !defined $fr[$i]{$n} or $fr[$i]{$n} eq '.';
            }
            my $strap = ($y < 4 or $y > 11);
            @rgba = ($strap && !$edge) ? (@{$PAL{strap}}, 255) : (@{$PAL{outline}}, 255);
        }
        push @lines, sprintf("%d,%d: (%d,%d,%d,%d)", $x, $y, @rgba);
    } }
    open my $o, '>', "/tmp/crsr_$i.txt" or die; print $o "# ImageMagick pixel enumeration: 16,16,255,srgba\n", join("\n", @lines), "\n"; close $o;
    system("magick txt:/tmp/crsr_$i.txt resources/cursors/crsr_$i.png") == 0 or die "magick failed";
}
print "wrote $N colour frames\n";

sub readpng {   # -> pixel map "x,y" => 'B' | 'W' | '.'  (or [r,g,b] for colour files)
    my ($f) = @_; my %m;
    open my $p, '-|', "magick $f -alpha on txt:-" or die;
    <$p>;
    while (<$p>) {
        next unless /^(\d+),(\d+): \((\d+),(\d+),(\d+),(\d+)\)/;
        my ($x,$y,$r,$g,$b,$a) = ($1,$2,$3,$4,$5,$6);
        $m{"$x,$y"} = $a < 128 ? '.' : ($r+$g+$b < 60 ? 'B' : ($r > 200 && $g > 200 && $b > 200 ? 'W' : [$r,$g,$b]));
    }
    close $p; return %m;
}
