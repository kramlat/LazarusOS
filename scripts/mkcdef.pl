#!/usr/bin/perl
# The System file's own control definitions: CDEF 0 (push button) and CDEF 1 (scroll bar).
#   mkcdef.pl OUTDIR   -> OUTDIR/CDEF_0.bin, OUTDIR/CDEF_1.bin and OUTDIR/args.txt (mkdisk "r:" arguments)
#
# LazarusOS's own data records, not Apple's code resources; big-endian, each starting with the signature 'LZDF' so
# the CDEF loader knows not to register them as code (see src/ControlManager/ControlDefProcs.c for the layout).
use strict; use warnings;
my $out = shift or die "usage: mkcdef.pl OUTDIR\n";
mkdir $out;

# CDEF 0: edge, face, gap, pressed, dim
my @button = (0xFF444444, 0xFFCCCCCC, 0xFFA0A0A0, 0xFF8E8E8E, 0xFF888888);
# CDEF 1: margin, then frame, face, face pressed, arrow, arrow off, thumb (purple), thumb pressed
my @bar = (0xFF6D6D6D, 0xFFFFFFFF, 0xFFB5B5B5, 0xFF000000, 0xFFA7A7A7, 0xFF7E43FF, 0xFF5B2DCC);

# CDEF 8 (tabs): padding, then outline, face, face selected, text, text disabled (estimated from the supplied drawing)
my @tab = (0xFF5A5A5A, 0xFFB4B4B4, 0xFFE6E2F6, 0xFF000000, 0xFF808080);
open my $t, '>:raw', "$out/CDEF_8.bin" or die; print $t 'LZDF', pack('nnN5', 1, 12, @tab); close $t;

open my $f, '>:raw', "$out/CDEF_0.bin" or die; print $f 'LZDF', pack('nnN5', 1, 0, @button); close $f;
open $f, '>:raw', "$out/CDEF_1.bin" or die;     print $f 'LZDF', pack('nnN7', 1, 2, @bar);    close $f;

open my $a, '>', "$out/args.txt" or die;
print $a join(' ', "r:CDEF:0:Push_button:$out/CDEF_0.bin", "r:CDEF:1:Scroll_bar:$out/CDEF_1.bin", "r:CDEF:8:Tabs:$out/CDEF_8.bin"), "\n"; close $a;
print "wrote CDEF 0, 1 and 8\n";
