#!/usr/bin/perl
# The System file's own window definitions: WDEF 0 (document windows) and WDEF 1 (dialog boxes).
#   mkwindef.pl OUTDIR   -> OUTDIR/WDEF_0.bin, OUTDIR/WDEF_1.bin and OUTDIR/args.txt (mkdisk "r:" arguments)
#
# LazarusOS's own data records, not Apple's code resources (all fields big-endian):
#   int16 version (1), int16 reserved (0), then eight 0xAARRGGBB colours:
#   outline, body, edge, accent, accent light, accent dark, accent edge, slate
# WindowDefProcs.c loads them at boot and keeps its built-in palette if one is missing or malformed.
use strict; use warnings;
my $out = shift or die "usage: mkwindef.pl OUTDIR\n";
mkdir $out;
my @pal = (0xFF6D6D6D, 0xFFD9D9D9, 0xFF7A7A7A, 0xFF7E43FF, 0xFFA582FF, 0xFF4B22B8, 0xFF5B2DCC, 0xFF708090);
my @args;
for my $id (0, 1) {
    open my $f, '>:raw', "$out/WDEF_$id.bin" or die; print $f pack('nnN8', 1, 0, @pal); close $f;
    push @args, "r:WDEF:$id:" . ($id ? 'Dialog_box' : 'Document_window') . ":$out/WDEF_$id.bin";
}
open my $a, '>', "$out/args.txt" or die; print $a join(' ', @args), "\n"; close $a;
print "wrote WDEF 0 and WDEF 1\n";
