#!/usr/bin/perl
# Lists or dumps the resources of a Mac resource fork, read from an AppleDouble file (what `unar -k visible`
# writes next to an extracted file, name.rsrc) or a raw resource fork.
#   rsrcdump.pl FILE              list every type with its resource IDs
#   rsrcdump.pl FILE TYPE         first 64 bytes of every resource of TYPE
#   rsrcdump.pl FILE TYPE ID      all bytes of one resource, as hex + ASCII
# IDs are signed 16-bit. Read-only; never executes anything from the file.
use strict; use warnings;
my ($f, $want, $wid) = @ARGV; die "usage: rsrcdump.pl FILE [TYPE [ID]]\n" unless defined $f;
local $/; open my $h, '<:raw', $f or die "$f: $!"; my $d = <$h>; close $h;
my $rf = $d;
if (unpack('N', $d) == 0x00051607) {                                   # AppleDouble: the resource fork is entry 2
    my $n = unpack('n', substr($d, 24, 2)); my ($ro, $rl);
    for my $i (0 .. $n - 1) { my ($id, $o, $l) = unpack('NNN', substr($d, 26 + 12 * $i, 12)); ($ro, $rl) = ($o, $l) if $id == 2; }
    die "no resource fork entry\n" unless defined $ro;
    $rf = substr($d, $ro, $rl);
}
my ($dO, $mO, $dL, $mL) = unpack('NNNN', $rf);
die "not a resource fork\n" if $mO + $mL > length($rf) || $mL < 30;
my $map = substr($rf, $mO, $mL);
my $tl = unpack('n', substr($map, 24, 2)); my $nt = unpack('n', substr($map, $tl, 2)) + 1;
my $sgn = sub { $_[0] >= 32768 ? $_[0] - 65536 : $_[0] };
for my $t (0 .. $nt - 1) {
    my ($type, $c, $r2) = unpack('a4nn', substr($map, $tl + 2 + 8 * $t, 8)); $c++;
    my @ids;
    for my $r (0 .. $c - 1) {
        my ($id, $no, $ao) = unpack('nnN', substr($map, $tl + $r2 + 12 * $r, 8)); $id = $sgn->($id);
        push @ids, $id;
        next unless defined $want && $type eq $want && (!defined $wid || $id == $wid);
        my $off = $ao & 0xFFFFFF; my $len = unpack('N', substr($rf, $dO + $off, 4)); my $data = substr($rf, $dO + $off + 4, $len);
        my $show = defined $wid ? $data : substr($data, 0, 64);
        print "== $type $id ($len bytes)\n";
        for (my $i = 0; $i < length $show; $i += 16) {
            my $c2 = substr($show, $i, 16); (my $a = $c2) =~ s/[^\x20-\x7e]/./g;
            printf "%04x  %-47s  %s\n", $i, join(' ', unpack('(H2)*', $c2)), $a;
        }
    }
    unless (defined $want) { my @s = @ids[0 .. ($#ids > 11 ? 11 : $#ids)]; print "$type $c: ", join(',', @s), (@ids > 12 ? ' ...' : ''), "\n"; }
}
