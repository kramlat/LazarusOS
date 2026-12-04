#!/usr/bin/perl
# Generates the Desktop Patterns control panel's extra colour tiles as original, procedurally drawn
# 32x32 / 64x64 images (no third-party art, so they ship under the project's own licence), then
# converts each to a 'ppat' with mkppat.pl.   gen_patterns.pl OUTDIR
# Files are named NNN_Name.ppat; NNN is the ppat resource ID (129 up; 128 is the marble).
use strict; use warnings;
my $out = shift or die "usage: gen_patterns.pl OUTDIR\n";
mkdir $out; my $here = $0; $here =~ s{[^/]*$}{}; $here ||= './';
my @pal = (   # [name, dark, mid, light]
  ['Slate', [0x36,0x42,0x54], [0x6B,0x7D,0x94], [0xC4,0xD0,0xDE]],
  ['Rose',  [0x7A,0x2E,0x4B], [0xC2,0x5A,0x7E], [0xF3,0xC9,0xD6]],
  ['Moss',  [0x2F,0x4A,0x2B], [0x6E,0x93,0x55], [0xCF,0xE3,0xB4]],
  ['Sand',  [0x7A,0x5A,0x32], [0xC9,0xA3,0x62], [0xF1,0xE3,0xBD]],
);
sub mix { my ($a, $b, $t) = @_; return [map { int($a->[$_] + ($b->[$_] - $a->[$_]) * $t + 0.5) } 0..2]; }
# each family: size, name, pixel function (x, y, size, dark, mid, light) -> colour
my @fam = (
 ['Checks', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; (int($x/8)+int($y/8))%2 ? $m : $l }],
 ['Pinstripes', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; $x%8==0 ? $d : ($x%8==1 ? $m : $l) }],
 ['Diagonals', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; my $k=($x+$y)%16; $k<3 ? $d : ($k<5 ? $m : $l) }],
 ['Polka', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; my ($cx,$cy)=(($x+8)%16-8,($y+8)%16-8); my $r=sqrt($cx*$cx+$cy*$cy); $r<3.5 ? $d : ($r<4.5 ? $m : $l) }],
 ['Bricks', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; my $row=int($y/8); my $xx=($x+($row%2)*8)%16; ($y%8==0 || $xx==0) ? $d : (($x*3+$y*5)%7<2 ? $m : $l) }],
 ['Weave', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; my ($bx,$by)=(int($x/4),int($y/4)); my $over=($bx+$by)%2; my $e=($over ? $x%4 : $y%4); $e==0 ? $d : ($e==3 ? $m : $l) }],
 ['Plaid', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; my $a=($x%16)<4; my $b=($y%16)<4; ($a&&$b) ? $d : (($a||$b) ? $m : $l) }],
 ['Waves', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; my $yy=($y+int(3.5*sin($x*6.2832/16)+0.5))%16; $yy<2 ? $d : ($yy<4 ? $m : $l) }],
 ['Diamonds', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; my ($u,$v)=(abs(($x%16)-8),abs(($y%16)-8)); my $k=$u+$v; $k==8 ? $d : ($k<8 && $k>5 ? $m : $l) }],
 ['Scales', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; my $row=int($y/8); my ($cx,$cy)=((($x+($row%2)*8)%16)-8, ($y%8)-0); my $r=sqrt($cx*$cx+$cy*$cy); $r>=7.5 ? $d : ($r>5.5 ? $m : $l) }],
 ['Paper', 64, sub { my ($x,$y,$n,$d,$m,$l)=@_; my $h=(($x*374761393+$y*668265263)^($x*$y*2246822519))&0xFFFFFFFF; my $t=($h>>8)%100/100; mix($m,$l,0.55+0.45*$t) }],
 ['Crosses', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; my ($u,$v)=(($x%16)-8,($y%16)-8); (($u==0&&abs($v)<=3)||($v==0&&abs($u)<=3)) ? $d : ((abs($u)+abs($v)<=1)?$m:$l) }],
 ['Zigzag', 32, sub { my ($x,$y,$n,$d,$m,$l)=@_; my $z=abs(($x%16)-8); my $k=($y+$z)%12; $k<2 ? $d : ($k<4 ? $m : $l) }],
);
my $id = 129; my @args;
for my $f (@fam) {
  my ($fname, $n, $fn) = @$f;
  for my $p (@pal) {
    last if $id > 129 + 40;   # 41 tiles
    my ($pn, $d, $m, $l) = @$p;
    my $ppm = "$out/t$id.ppm"; open my $o, '>:raw', $ppm or die; print $o "P6\n$n $n\n255\n";
    for my $y (0..$n-1) { for my $x (0..$n-1) { my $c = $fn->($x,$y,$n,$d,$m,$l); print $o pack('CCC', @$c); } }
    close $o;
    (my $nm = "$pn $fname") =~ s/ /_/g;
    my $ppat = sprintf("%s/%d_%s.ppat", $out, $id, $nm);
    system("magick $ppm png:$out/t$id.png") == 0 or die;
    system("perl ${here}mkppat.pl $out/t$id.png $ppat >/dev/null") == 0 or die;
    unlink $ppm, "$out/t$id.png";
    push @args, sprintf('r:ppat:%d:%s:%s', $id, $nm, $ppat);
    $id++;
  }
}
open my $af, '>', "$out/args.txt" or die; print $af join(" ", @args), "\n"; close $af;
print "generated ", $id - 129, " tiles\n";
