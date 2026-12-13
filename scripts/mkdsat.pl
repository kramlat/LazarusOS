#!/usr/bin/perl
# Builds DSAT 2, the System Error alert, as a resource body (big-endian), in the Default System Alert
# Table layout: a count, then entries of  int16 id, int16 type, payload (padded to even):
#   1 frame   Rect                              the double-bordered alert box (coordinates below are relative to it)
#   2 icon    Rect + 1-bit bitmap               the Jolly Roger, 64x64, embedded so nothing has to be loaded at a crash
#   3 text    Point(v,h) + Pascal string        plain text; 6 = the same in bold; v is the baseline
#   4 button  int16 procID + Rect + Pascal      the Restart button (the default: ringed)
#   5 map     errorID, textID, iconID, buttonID which entries show for SysError(errorID); errorID 0 = any other
# Entry ids: 0 frame, 1 icon, 10..19 text always shown ("ID = 00" is id 15; its 00 becomes the error number),
# 20 button, 100+n the message for error n. The standard System 7 SysError messages are in the table below.
#   mkdsat.pl OUT.bin
use strict; use warnings;
my $out = shift or die "usage: mkdsat.pl OUT.bin\n";
my $icon = `rsvg-convert resources/icons/jolly_roger.svg | magick png:- -background white -alpha remove -trim +repage -filter Lanczos -resize 62x62 -gravity center -background white -extent 64x64 -colorspace Gray -threshold 50% -depth 8 gray:-`;
die "icon\n" unless length($icon) == 64 * 64;
my $bits = ''; for my $y (0 .. 63) { for my $x (0 .. 7) { my $b = 0; for my $k (0 .. 7) { $b = ($b << 1) | (ord(substr($icon, $y * 64 + $x * 8 + $k, 1)) < 128 ? 1 : 0); } $bits .= chr($b); } }
my %msg = (
     1 => 'bus error',                    2 => 'address error',              3 => 'illegal instruction',
     4 => 'zero divide',                  5 => 'check exception',            6 => 'TrapV exception',
     7 => 'privilege violation',          8 => 'trace exception',            9 => 'line 1010 exception',
    10 => 'line 1111 exception',         11 => 'miscellaneous hardware exception', 12 => 'unimplemented core routine',
    13 => 'uninstalled interrupt',       14 => 'I/O core error',            15 => 'segment loader error',
    16 => 'floating point error',        17 => 'can\'t load package 0',     18 => 'can\'t load package 1',
    19 => 'can\'t load package 2',       20 => 'can\'t load package 3',     21 => 'can\'t load package 4',
    22 => 'can\'t load package 5',       23 => 'can\'t load package 6',     24 => 'can\'t load package 7',
    25 => 'out of memory',               26 => 'segment loader error',      27 => 'file map trashed',
    28 => 'stack overflow error',        41 => 'Finder not found',          42 => 'can\'t find the Finder',
);
sub pstr { my $s = shift; my $p = pack('C/a*', $s); $p .= "\0" if length($p) & 1; $p }
my @e;
sub ent { my ($id, $type, $payload) = @_; push @e, pack('nn', $id, $type) . $payload }
ent(0, 1, pack('n4', 0, 0, 184, 480));                                         # frame: top, left, bottom, right
ent(1, 2, pack('n4', 22, 22, 86, 86) . $bits);                                  # icon rect + bitmap
ent(10, 6, pack('nn', 34, 106) . pstr('Sorry, a system error occurred.'));
ent(15, 3, pack('nn', 76, 106) . pstr('ID = 00'));
ent(11, 3, pack('nn', 102, 106) . pstr('To temporarily turn off extensions,'));
ent(12, 3, pack('nn', 118, 106) . pstr('restart and hold down the shift key.'));
ent(20, 4, pack('n', 0) . pack('n4', 134, 356, 162, 448) . pstr('Restart'));    # procID 0, button rect
for my $n (sort { $a <=> $b } keys %msg) { ent(100 + $n, 3, pack('nn', 58, 106) . pstr($msg{$n})); }
ent(130, 3, pack('nn', 58, 106) . pstr('system error'));                        # any code not in the table
for my $n (sort { $a <=> $b } keys %msg) { ent(200 + $n, 5, pack('n4', $n, 100 + $n, 1, 20)); }
ent(200, 5, pack('n4', 0, 130, 1, 20));                                          # errorID 0 = any other
open my $o, '>:raw', $out or die; print $o pack('n', scalar @e), join('', @e); close $o;
printf "%s: DSAT, %d entries, %d bytes\n", $out, scalar @e, 2 + length join('', @e);
