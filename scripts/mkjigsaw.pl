#!/usr/bin/perl
# Builds Jigsaw Puzzle's resource fork: its icons (the committed fork) plus three 'snd ' sounds, synthesized here:
#   128 the pieces hitting the table, 129 two pieces joining (a thunk), 130 the puzzle complete (a small fanfare).
#   mkjigsaw.pl OUT ICONS_FORK
use strict; use warnings; use File::Temp qw(tempdir);
my ($out, $icons) = @ARGV; die "usage: mkjigsaw.pl OUT ICONS_FORK\n" unless defined $icons;
my $pi = 3.14159265358979; my $rate = 22050; my $seed = 12345;
sub noise { $seed = ($seed * 1103515245 + 12345) & 0x7FFFFFFF; return (($seed >> 8) & 0xFFFF) / 32768 - 1; }
sub env { my ($t, $a, $d) = @_; return $t < $a ? $t / $a : exp(-($t - $a) / $d); }
sub snd {                                                    # a standard 'snd ' (format 1) of 8-bit samples, scaled to be as loud as it can be
    my ($secs, $f) = @_; my @v = map { $f->($_ / $rate) } 0 .. int($secs * $rate) - 1;
    my $peak = 0; for (@v) { $peak = abs($_) if abs($_) > $peak; }
    my $gain = $peak > 0 ? 0.97 / $peak : 1;
    my @s = map { int($_ * $gain * 127) + 128 } @v;
    return pack('n n n N n  n n N', 1, 1, 5, 0x80, 1, 0x8051, 0, 20) . pack('N N N N N C C', 0, scalar @s, $rate << 16, 0, 0, 0, 60) . pack('C*', @s);
}
sub tone { my ($t, $hz, $a, $d) = @_; return env($t, $a, $d) * (sin(2 * $pi * $hz * $t) + 0.35 * sin(4 * $pi * $hz * $t)); }
sub lp { my ($state, $x, $k) = @_; $$state += $k * ($x - $$state); return $$state; }    # a one-pole low-pass: duller, like cardboard and wood
my ($lpA, $lpB) = (0, 0);
sub thump { my ($t, $hz, $d) = @_; return env($t, 0.0008, $d) * sin(2 * $pi * ($hz + 90 * exp(-$t / 0.02)) * $t); }
my @hits = ([0.00, 1.0, 190], [0.07, 0.8, 230], [0.13, 0.9, 170], [0.22, 0.6, 250], [0.27, 0.7, 200], [0.36, 0.5, 220], [0.41, 0.4, 180], [0.50, 0.3, 240]);
my %sound = (
    128 => snd(0.7, sub { my $t = shift; my $v = 0;                        # pieces landing on a table: soft, low taps, each a thump with a little paper in it
        for my $h (@hits) { my $l = $t - $h->[0]; next if $l < 0 || $l > 0.12;
            $v += $h->[1] * (0.7 * thump($l, $h->[2], 0.03) + 0.6 * env($l, 0.0005, 0.008) * lp(\$lpA, noise(), 0.5)); }
        return 0.8 * $v; }),
    129 => snd(0.2, sub { my $t = shift;                                   # a thunk: a low note dropping fast, with a dull knock
        return 0.9 * thump($t, 110, 0.05) + 0.5 * env($t, 0.0005, 0.01) * lp(\$lpB, noise(), 0.35); }),
    130 => snd(1.1, sub { my $t = shift;                                   # a small fanfare: three short notes and a held one, brassy
        my @n = ([0, 392.0, 0.11], [0.15, 392.0, 0.11], [0.30, 392.0, 0.11], [0.48, 523.25, 0.55]); my $v = 0;
        for my $k (@n) { my $l = $t - $k->[0]; next if $l < 0; my $ph = 2 * $pi * $k->[1] * $l;
            $v += env($l, 0.012, $k->[2]) * (sin($ph) + 0.5 * sin(2 * $ph) + 0.33 * sin(3 * $ph) + 0.2 * sin(4 * $ph)) / 2; }
        return 0.6 * $v; }),
);
my $tmp = tempdir(CLEANUP => 1); my @args = ('-i', $icons);
for my $id (sort keys %sound) {
    open my $h, '>:raw', "$tmp/$id.snd" or die; print $h $sound{$id}; close $h;
    push @args, '-r', "snd :$id:" . {128 => 'Scatter', 129 => 'Join', 130 => 'Win'}->{$id} . ":$tmp/$id.snd";
}
system('perl', 'scripts/mkrsrc.pl', $out, @args) == 0 or die "mkrsrc failed\n";
