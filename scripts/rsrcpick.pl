#!/usr/bin/perl
# Writes a new resource fork holding only the listed resource types of an existing one (or an AppleDouble file's).
#   rsrcpick.pl IN OUT TYPE [TYPE...]      TYPE is 4 characters, '#' allowed ("ICN#"); "-l" as TYPE lists IN instead
use strict; use warnings; use File::Temp qw(tempdir);
my ($in, $out, @want) = @ARGV; die "usage: rsrcpick.pl IN OUT TYPE...\n" unless @want;
open my $h, '<:raw', $in or die "$in: $!"; local $/; my $d = <$h>; close $h;
if (unpack('N', $d) == 0x00051607) {              # AppleDouble: the resource fork is entry 2
    my $n = unpack('x24n', $d);
    for my $i (0 .. $n - 1) { my ($id, $off, $len) = unpack('NNN', substr($d, 26 + 12 * $i, 12)); $d = substr($d, $off, $len), last if $id == 2; }
}
my ($dataOff, $mapOff, $dataLen, $mapLen) = unpack('NNNN', $d);
my $m = substr($d, $mapOff, $mapLen);
my ($typeListOff, $nameListOff) = unpack('x24nn', $m);
my $nTypes = unpack('n', substr($m, $typeListOff, 2)) + 1;
my $tmp = tempdir(CLEANUP => 1); my @args;
for my $i (0 .. $nTypes - 1) {
    my ($type, $cnt, $refOff) = unpack('a4nn', substr($m, $typeListOff + 2 + 8 * $i, 8));
    for my $j (0 .. $cnt) {
        my ($id, $nameOff, $a, $o1, $o2, $o3) = unpack('nnCCCC', substr($m, $typeListOff + $refOff + 12 * $j, 8));
        $id -= 65536 if $id >= 32768;
        if ($want[0] eq '-l') { print "$type $id\n"; next; }
        next unless grep { $_ eq $type } @want;
        my $off = ($o1 << 16) | ($o2 << 8) | $o3; my $len = unpack('N', substr($d, $dataOff + $off, 4));
        my $name = ''; if ($nameOff != 0xFFFF) { my $l = unpack('C', substr($m, $nameListOff + $nameOff, 1)); $name = substr($m, $nameListOff + $nameOff + 1, $l); }
        my $f = "$tmp/" . scalar(@args); open my $o, '>:raw', $f or die; print $o substr($d, $dataOff + $off + 4, $len); close $o;
        push @args, '-r', "$type:$id:$name:$f";
    }
}
exit 0 if $want[0] eq '-l';
system('perl', 'scripts/mkrsrc.pl', $out, @args, '-l') == 0 or die "mkrsrc failed\n";
