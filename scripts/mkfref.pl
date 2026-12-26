#!/usr/bin/perl
# The System file's bundle: BNDL 0 (owner 'MACS'), its eight FREF resources and the 'MACS' signature resource,
# laid out exactly as the real System's (read from its resource fork).
#   mkfref.pl OUTDIR   -> OUTDIR/*.bin and OUTDIR/args.txt (mkdisk "r:" arguments)
#
# FREF: OSType file type, int16 icon local ID, Pascal string (empty).  BNDL: owner OSType, int16 signature
# resource ID, int16 type count - 1, then per type: OSType, int16 pair count - 1, (local ID, resource ID) pairs.
# The 'FREF' pairs map FREF local IDs 0-7 to FREF resource IDs 0-7; the 'ICN#' pairs map each icon local ID to
# the icon family that holds it. Local icon 3 is the Finder's icon (ZSYS, FNDR and FDOC use it; gbly has its own, local icon 6: the System icon with a bandaid):
# LazarusOS draws its own Finder icon for those instead of the original smiley Mac.
use strict; use warnings;
my $out = shift or die "usage: mkfref.pl OUTDIR\n";
mkdir $out;

my @fref = (                    # [type, icon local ID]
    ['ZSYS', 3], ['FNDR', 3], ['INIT', -16415], ['CLIP', -16509],
    ['FDOC', 3], ['help', 5], ['zsys', -16494], ['gbly', 6],
);
my @icn = ([3, 3], [-16415, -16415], [5, -5696], [-16494, -16494], [-16509, -16509], [6, -3990]);   # local ID -> ICN# resource ID

my @args;
for my $i (0 .. $#fref) {
    my ($t, $local) = @{$fref[$i]};
    open my $f, '>:raw', "$out/FREF_$i.bin" or die;
    print $f $t, pack('n', $local & 0xFFFF), pack('C', 0);
    close $f;
    push @args, "r:FREF:$i:$t:$out/FREF_$i.bin";
}

my $b = 'MACS' . pack('nn', 0, 1);
$b .= 'FREF' . pack('n', $#fref) . join('', map { pack('nn', $_, $_) } 0 .. $#fref);
$b .= 'ICN#' . pack('n', $#icn) . join('', map { pack('nn', $_->[0] & 0xFFFF, $_->[1] & 0xFFFF) } @icn);
open my $f, '>:raw', "$out/BNDL_0.bin" or die; print $f $b; close $f;
die "BNDL is " . length($b) . " bytes, the real one is 72 plus our gbly icon pair (4)\n" unless length($b) == 72 + 4;
push @args, "r:BNDL:0:System_bundle:$out/BNDL_0.bin";

my $sig = 'LazarusOS';                                    # 'MACS' 0: the signature resource, a Pascal string
open $f, '>:raw', "$out/MACS_0.bin" or die; print $f pack('C', length $sig), $sig; close $f;
push @args, "r:MACS:0:System_signature:$out/MACS_0.bin";

open my $a, '>', "$out/args.txt" or die; print $a join(' ', @args), "\n"; close $a;
print "wrote ", scalar(@fref), " FREF, BNDL 0 and the MACS signature\n";
