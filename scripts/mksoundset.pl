#!/usr/bin/perl
# Builds a LazarusOS sound set - an Appearance "sound theme" file's resource fork, in the layout of the 'tsnd'/'tthm' files Mac OS 8.5 ships
# (read from the frozen Platinum Sounds file; none of its samples or data are used): the sounds are LazarusOS's own, synthesized here
# (the same recipes as scripts/gen_sounds.pl), as 8-bit 22.05 kHz 'snd ' resources.
#   mksoundset.pl OUT.rsrc "Set Name"
# Resources: ftag 0 (01 01 10 80, u16 length, the name, zero padded to 38 bytes), 'snd ' 130.. (format 1, one buffer command,
# a standard sampled-sound header), 'snd#' 1000 (menu and window events) and 1001 (move/scroll/drag events): a u16 version (1), a u16
# event count, then per event a 4-character code, u16 version, u16 slot count (5) and five 8-byte slots (u16 delay, u16 0, u16 'snd ' ID,
# u16 parameter) - slot 0 is the sound to play; vers 1 and 2. Finder type 'tsnd', creator 'tthm' (set by mkdisk.pl).
use strict; use warnings;
my ($out, $name) = @ARGV; die "usage: mksoundset.pl OUT.rsrc NAME\n" unless defined $name;
my $dir = $0; $dir =~ s{[^/]*$}{}; $dir = '.' if $dir eq '';
my $RATE = 22050; my $PI = 3.14159265358979;
sub render { my ($sec, $f) = @_; return map { my $v = $f->($_ / $RATE); $v = 1 if $v > 1; $v = -1 if $v < -1; $v } 0 .. int($sec * $RATE) - 1; }
sub env { my ($t, $a, $d) = @_; my $x = $t < $a ? $t / $a : 1; return $x * exp(-$t / $d); }
sub bell { my ($t, $f, $a, $d) = @_; return env($t, $a, $d) * (sin(2*$PI*$f*$t) + 0.35*sin(2*$PI*2*$f*$t) + 0.15*sin(2*$PI*3.01*$f*$t)) / 1.5; }
my @snd = (                                   # [ID, name, samples]
  [130, 'Tick',    [ render(0.07, sub { my $t = shift; my $f = 1400 - 6000 * $t; 0.6 * env($t, 0.001, 0.02) * sin(2*$PI*$f*$t) }) ]],
  [131, 'Simple Beep', [ render(2.2, sub { my $t = shift; my $s = 0; $s += bell($t, $_, 0.004, 0.55) for (392.00, 493.88, 587.33, 783.99); $s / 3.2 }) ]],   # the startup chime
  [132, 'Caution', [ render(0.36, sub { my $t = shift; my $f = $t < 0.18 ? 660 : 880; my $l = $t < 0.18 ? $t : $t - 0.18; 0.7 * env($l, 0.004, 0.09) * (sin(2*$PI*$f*$t) + 0.3*sin(2*$PI*2*$f*$t)) }) ]],
  [133, 'Stop',    [ render(0.34, sub { my $t = shift; my $l = $t < 0.17 ? $t : $t - 0.17; my $ph = 2*$PI*196*$t; 0.7 * env($l, 0.003, 0.07) * (sin($ph) + 0.5*sin(2*$ph) + 0.25*sin(3*$ph)) / 1.5 }) ]],
  [134, 'Note',    [ render(0.5, sub { my $t = shift; my @n = (523.25, 659.25, 783.99); my $i = int($t / 0.1); $i = 2 if $i > 2; my $l = $t - 0.1 * $i; ($i < 2 ? 0.7 : 0.8) * bell($l, $n[$i], 0.003, $i < 2 ? 0.08 : 0.22) }) ]],
);
sub snd_res {                                 # format 1: one synth (sampledSynth), one bufferCmd, a standard sound header, 8-bit unsigned samples
    my @s = @{$_[0]}; my $data = pack('C*', map { int($_ * 120) + 128 } @s);
    return pack('n n n N n  n n N', 1, 1, 5, 0x80, 1, 0x8051, 0, 20) . pack('N N N N N C C', 0, scalar @s, $RATE << 16, 0, 0, 0, 60) . $data;
}
my @res; my $dirtmp = "$out.d"; mkdir $dirtmp;
sub add { my ($t, $id, $nm, $bytes) = @_; my $f = "$dirtmp/${t}_$id.bin"; $f =~ s/[ #]/_/g; open my $h, '>:raw', $f or die; print $h $bytes; close $h; push @res, '-r', "$t:$id:$nm:$f"; }
my $ftag = pack('CCCC n a*', 0x01, 0x01, 0x10, 0x80, length $name, $name); $ftag .= "\0" x (38 - length $ftag);
add('ftag', 0, '', $ftag);
add('snd ', $_->[0], $_->[1], snd_res($_->[2])) for @snd;
# events -> the sound to play (a 'snd ' ID above; 0 = none). The events are how controls are used: pressing and releasing a push
# button, ticking a check box, choosing a radio button, opening and choosing from a pop-up, switching a tab, opening a disclosure
# triangle, choosing in a list, dragging a slider, using a scroll bar; then the menus, and a window's own close/zoom/collapse/drag.
sub events { my @e = @_; my $b = pack('nn', 1, scalar @e);
    for my $e (@e) { my ($tag, $ver, $id) = @$e; $b .= pack('a4 n n', $tag, $ver, 5) . pack('n4', 0, 0, $id, 0) . ("\0" x 32); } return $b; }
add('snd#', 1000, 'Control events', events(
    ['bpsh', 1, 130], ['brel', 1, 0],                     # push button: pressed, released inside
    ['cbon', 1, 130], ['cbof', 1, 130], ['cbmx', 1, 130], # check box: on, off, mixed
    ['rdsl', 1, 130],                                     # radio button chosen
    ['pmop', 1, 130], ['pmsl', 1, 130], ['pmcn', 1, 0],   # pop-up: opened, item chosen, cancelled
    ['tbsl', 1, 130],                                     # tab chosen
    ['dsop', 1, 130], ['dscl', 1, 130],                   # disclosure triangle opened, closed
    ['lbsl', 1, 0], ['lbdc', 1, 130],                     # list: item selected, double-clicked
    ['slmv', 1, 0], ['slup', 1, 130],                     # slider: moved, released
    ['sbar', 1, 0], ['sbpg', 1, 0], ['sbth', 1, 0], ['sbup', 1, 0],   # scroll bar: arrow, page area, thumb, released
    ['edfc', 1, 0],                                       # edit field gets the focus
    ['alrt', 1, 0]));                                     # a dialog's alert: the Monitors & Sound alert sound, not this set
add('snd#', 1001, 'Menu and window events', events(
    ['mnuo', 2, 0], ['mnuc', 2, 0], ['mnui', 2, 0], ['mnus', 2, 130],
    ['wclp', 1, 130], ['wcle', 1, 0], ['wzmp', 1, 130], ['wzme', 1, 0], ['wcop', 1, 130], ['wcoe', 1, 0],
    ['wmov', 1, 0], ['wgro', 1, 0], ['drag', 1, 0]));
my $vers = pack('CCCC n', 1, 0x00, 0x80, 0, 0) . pack('C/a* C/a*', '1.0', '1.0, LazarusOS');
add('vers', 1, '', $vers); add('vers', 2, '', $vers);
system('perl', "${dir}mkrsrc.pl", $out, @res) == 0 or die "mkrsrc failed\n";
system('rm', '-rf', $dirtmp);
