#!/usr/bin/perl
# The System file's FREF (file reference) resources, read off the rows of its BNDL 0 (signature MACS).
# Each FREF is: OSType file type, int16 local icon number, Pascal string (the file name; empty here).
#   mkfref.pl OUTDIR   -> OUTDIR/FREF_<id>.bin and OUTDIR/args.txt (mkdisk "r:" arguments)
# FREF IDs and local numbers follow the order the rows appear in the Finder-icon list; rows between the two
# screenshots that were not seen are still missing, so the numbers are provisional until the real BNDL is dumped.
# The BNDL itself (which maps these local numbers to icon resource IDs) comes with the icon art.
use strict; use warnings;
my $out = shift or die "usage: mkfref.pl OUTDIR\n";
mkdir $out;
my @types = qw(ZSYS FNDR INIT CLIP FDOC help zsys gbly);
# In this System file a FREF's icon local ID is the icon's own resource ID (BNDL maps it to itself). Known from the real
# FREF 2: INIT -> -16415. CLIP -> -16509 is read off the clipboard art. The others keep the provisional row number
# until their real IDs are seen.
my %LOCAL = (INIT => -16415, CLIP => -16509);
my @args;
for my $i (0 .. $#types) {
    my $t = $types[$i];
    open my $f, '>:raw', "$out/FREF_$i.bin" or die;
    print $f $t, pack('n', (exists $LOCAL{$t} ? $LOCAL{$t} : $i) & 0xFFFF), pack('C', 0);       # type, local ID, empty name
    close $f;
    push @args, "r:FREF:$i:$t:$out/FREF_$i.bin";
}
open my $a, '>', "$out/args.txt" or die; print $a join(' ', @args), "\n"; close $a;
print "wrote ", scalar(@types), " FREF resources\n";
