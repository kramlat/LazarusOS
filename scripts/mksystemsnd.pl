#!/usr/bin/perl
# Builds the alert sounds that live in the System file's resource fork: LazarusOS's own, synthesized here with FM synthesis as 8-bit 22.05 kHz
# 'snd ' resources (format 1, one buffer command, a standard sampled-sound header). Named, so the suitcase window and the
# Monitors & Sound panel can list them.   mksystemsnd.pl OUT.rsrc
use strict; use warnings;
my ($out) = @ARGV; die "usage: mksystemsnd.pl OUT.rsrc\n" unless defined $out;
my $dir = $0; $dir =~ s{[^/]*$}{}; $dir = '.' if $dir eq '';
my $RATE = 22050; my $PI = 3.14159265358979;
sub render { my ($sec, $f) = @_; return map { my $v = $f->($_ / $RATE); $v = 1 if $v > 1; $v = -1 if $v < -1; $v } 0 .. int($sec * $RATE) - 1; }
sub env { my ($t, $a, $d) = @_; return 0 if $t < 0; my $x = $t < $a ? $t / $a : 1; return $x * exp(-$t / $d); }
# Two-operator FM: a carrier phase-modulated by a sine at fc*ratio; the modulation index decays with its own envelope, so the attack is bright
# and the tail mellows (as in a DX-style electric piano or bell).
sub fm { my ($t, $fc, $ratio, $index, $idecay, $a, $d) = @_;
    return env($t, $a, $d) * sin(2*$PI*$fc*$t + $index * exp(-$t / $idecay) * sin(2*$PI*$fc*$ratio*$t)); }
my @snd = (                                   # [ID, name, samples]
  [256,  'Simple Beep', [ render(0.25, sub { my $t = shift; 0.8 * fm($t, 880, 2, 2.0, 0.05, 0.003, 0.08) }) ]],
  [512,  'Chime',       [ render(1.0,  sub { my $t = shift; 0.6 * (fm($t, 659.25, 3.5, 3.0, 0.3, 0.004, 0.3) + 0.7 * fm($t - 0.13, 987.77, 3.5, 3.0, 0.3, 0.004, 0.35)) }) ]],
  [768,  'Ping',        [ render(0.55, sub { my $t = shift; 0.8 * fm($t, 1318.5, 1.4142, 4.0, 0.06, 0.002, 0.14) }) ]],
  [1024, 'Bubble',      [ render(0.32, sub { my $t = shift; my $f = 300 + 2200 * $t; 0.8 * env($t, 0.005, 0.1) * sin(2*$PI*$f*$t + 1.5 * sin(2*$PI*$f*0.5*$t)) }) ]],
  [1280, 'Tap',         [ render(0.1,  sub { my $t = shift; 0.9 * fm($t, 180, 1.5, 6.0, 0.012, 0.001, 0.025) }) ]],
  # the camera click of Command-Shift-6: two short bursts of high-passed noise, the shutter opening and closing, with a little body
  [2048, 'Camera Click', [ do { my ($seed, $lp) = (12345, 0); render(0.16, sub { my $t = shift;
        $seed = ($seed * 1103515245 + 12345) & 0x7FFFFFFF; my $n = ($seed / 0x3FFFFFFF) - 1; my $hp = $n - $lp; $lp += 0.35 * $hp;
        0.95 * ($hp * env($t, 0.0004, 0.006) + 0.6 * $hp * env($t - 0.055, 0.0004, 0.011)) + 0.45 * sin(2*$PI*1800*$t) * env($t, 0.0004, 0.004)
            + 0.35 * sin(2*$PI*900*($t - 0.055)) * env($t - 0.055, 0.0004, 0.006) }) } ]],
  [1536, 'Warble',      [ render(0.5,  sub { my $t = shift; 0.7 * env($t, 0.01, 0.3) * sin(2*$PI*700*$t + (1.5 + 1.2 * sin(2*$PI*9*$t)) * sin(2*$PI*1400*$t)) }) ]],
);
sub snd_res {
    my @s = @{$_[0]}; my $data = pack('C*', map { int($_ * 120) + 128 } @s);
    return pack('n n n N n  n n N', 1, 1, 5, 0x80, 1, 0x8051, 0, 20) . pack('N N N N N C C', 0, scalar @s, $RATE << 16, 0, 0, 0, 60) . $data;
}
my @res; my $tmp = "$out.d"; mkdir $tmp;
for my $s (@snd) { my $f = "$tmp/snd_$s->[0].bin"; open my $h, '>:raw', $f or die; print $h snd_res($s->[2]); close $h; push @res, '-r', "snd :$s->[0]:$s->[1]:$f"; }
system('perl', "${dir}mkrsrc.pl", $out, @res) == 0 or die "mkrsrc failed\n";
system('rm', '-rf', $tmp);
