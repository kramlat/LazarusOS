#!/usr/bin/perl
# Builds a classic Mac resource fork (the format Inside Macintosh describes: 16-byte header, resource
# data, resource map), merging existing forks and loose resources.
#   mkrsrc.pl OUT [-i FORK]... [-r TYPE:ID:NAME:FILE]... [-l]
#     -i  import every resource from an existing resource fork
#     -r  add one resource, its data from FILE (NAME may be empty); TYPE is 4 characters
#     -l  list what was written
use strict; use warnings;
use Getopt::Long qw(:config no_ignore_case);
my (@imports, @adds, @padds, $list);
GetOptions('i=s' => \@imports, 'r=s' => \@adds, 'p=s' => \@padds, 'l' => \$list) or die "bad options\n";
my $out = shift or die "usage: mkrsrc.pl OUT [-i FORK] [-r TYPE:ID:NAME:FILE]\n";

my %res;                                          # "type:id" => { type, id, name, attrs, data }
sub parse_fork {
    my $d = shift;
    my ($dataOff, $mapOff, $dataLen, $mapLen) = unpack('NNNN', $d);
    my $m = substr($d, $mapOff, $mapLen);
    my ($typeListOff, $nameListOff) = unpack('x24nn', $m);
    my $nTypes = unpack('n', substr($m, $typeListOff, 2)) + 1;
    for my $i (0 .. $nTypes - 1) {
        my ($type, $cnt, $refOff) = unpack('a4nn', substr($m, $typeListOff + 2 + 8 * $i, 8));
        for my $j (0 .. $cnt) {
            my ($id, $nameOff, $a, $o1, $o2, $o3) = unpack('nnCCCC', substr($m, $typeListOff + $refOff + 12 * $j, 8));
            $id -= 65536 if $id >= 32768;
            my $off = ($o1 << 16) | ($o2 << 8) | $o3;
            my $len = unpack('N', substr($d, $dataOff + $off, 4));
            my $name = '';
            if ($nameOff != 0xFFFF) { my $l = unpack('C', substr($m, $nameListOff + $nameOff, 1)); $name = substr($m, $nameListOff + $nameOff + 1, $l); }
            $res{"$type:$id"} = { type => $type, id => $id, name => $name, attrs => $a, data => substr($d, $dataOff + $off + 4, $len) };
        }
    }
}
for my $f (@imports) { open my $h, '<:raw', $f or die "$f: $!"; local $/; parse_fork(<$h>); close $h; }
for my $a (@adds, map { "$_" } @padds) {
    my $prot = grep { $_ eq $a } @padds;
    my ($t, $id, $name, $file) = split /:/, $a, 4; die "bad -r $a\n" unless defined $file && length($t) == 4;
    open my $h, '<:raw', $file or die "$file: $!"; local $/; my $data = <$h>; close $h;
    $res{"$t:$id"} = { type => $t, id => $id + 0, name => $name, attrs => $prot ? 8 : 0, data => $data };      # -p: resProtected
}

# ---- write ----
my %byType; push @{ $byType{ $_->{type} } }, $_ for sort { $a->{type} cmp $b->{type} or $a->{id} <=> $b->{id} } values %res;
my @types = sort keys %byType;
my $data = ''; my $names = '';
for my $r (map { @{ $byType{$_} } } @types) {
    $r->{off} = length $data; $data .= pack('N', length $r->{data}) . $r->{data};
    if (length $r->{name}) { $r->{nameOff} = length $names; $names .= pack('C', length $r->{name}) . $r->{name}; } else { $r->{nameOff} = 0xFFFF; }
}
my $typeList = pack('n', @types ? $#types : 0xFFFF);
my $refLists = ''; my $refBase = 2 + 8 * @types;
for my $t (@types) {
    $typeList .= pack('a4nn', $t, $#{ $byType{$t} }, $refBase + length $refLists);
    for my $r (@{ $byType{$t} }) { $refLists .= pack('nnCCCCN', $r->{id} & 0xFFFF, $r->{nameOff}, $r->{attrs}, ($r->{off} >> 16) & 255, ($r->{off} >> 8) & 255, $r->{off} & 255, 0); }
}
my $typeListOff = 28;
my $nameListOff = $typeListOff + length($typeList) + length($refLists);
my $mapLen = $nameListOff + length $names;
# map: 16 bytes copy of the file header, 4 next-map handle, 2 file refnum, 2 attributes, then the two list offsets
my $map = ("\0" x 24) . pack('nn', $typeListOff, $nameListOff);
$map .= $typeList . $refLists . $names;
# the first 16 bytes of the map copy the file header
my $hdr = pack('NNNN', 256, 256 + length $data, length $data, length $map);
substr($map, 0, 16) = $hdr;
my $fork = $hdr . ("\0" x 240) . $data . $map;
open my $o, '>:raw', $out or die "$out: $!"; print $o $fork; close $o;
printf "%s: %d resources, %d types, %d bytes\n", $out, scalar(keys %res), scalar(@types), length $fork;
if ($list) { for my $t (@types) { printf "  %s: %s\n", $t, join(' ', map { $_->{id} } @{ $byType{$t} }) } }
