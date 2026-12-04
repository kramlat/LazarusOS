#!/usr/bin/perl
# Writes a minimal PEF container (architecture 'LO64') for the CFM test: one code section ("add" at offset 0, "sub" at 8),
# a loader section exporting both, and one imported library ("InterfaceLib") with no relocations.
#   mkpef.pl OUT.pef
use strict; use warnings;
my $out = shift or die "usage: mkpef.pl OUT.pef\n";
my $code = pack('C*', 0x48,0x8D,0x04,0x37,0xC3,0x90,0x90,0x90, 0x48,0x89,0xF8,0x48,0x29,0xF0,0xC3,0x90);   # lea rax,[rdi+rsi]; ret; mov rax,rdi; sub rax,rsi; ret
my @exports = (['add', 0], ['sub', 8]);
my $strings = "InterfaceLib\0"; my %nameOff = ();
for my $e (@exports) { $nameOff{$e->[0]} = length $strings; $strings .= $e->[0]; }
my $power = 0;                                                                 # one hash slot
my $loaderHdr = pack('NNNNNN NNNN NNNN N', 0, 0, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0,   # main section 0 offset 0, no init/term
                     1, 0, 0, 0,                                               # 1 library, 0 imported symbols, 0 reloc sections, reloc offset
                     0, 0, 0, 0, 0);                                           # placeholders, fixed below
my $libEntry = pack('NNNN NCCn', 0, 0, 0, 0, 0, 0, 0, 0);                      # name offset 0 in strings
my $hdrLen = 56; my $libLen = 24;
my $stringsOff = $hdrLen + $libLen;
my $hashOff = $stringsOff + length($strings); $hashOff += (4 - $hashOff % 4) % 4;
my $keyOff = $hashOff + 4 * (1 << $power);
my $slot = pack('N', (scalar(@exports) << 18) | 0);                            # chain count, first key 0
my $keys = join '', map { pack('N', (length($_->[0]) << 16) | 0) } @exports;
my $syms = join '', map { pack('NNn', $nameOff{$_->[0]}, $_->[1], 0) } @exports;   # class 0 (code), value, section 0
my $loader = pack('NNNNNN', 0, 0, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0)
           . pack('NNNN', 1, 0, 0, 0)
           . pack('NNNN', $stringsOff, $hashOff, $power, scalar @exports);
$loader .= $libEntry . $strings; $loader .= "\0" x ($hashOff - length $loader); $loader .= $slot . $keys . $syms;
die "layout" unless length($loader) >= $keyOff;
my $secHdrs = pack('NNNNNNCCCC', 0xFFFFFFFF, 0, length $code, length $code, length $code, 40 + 56, 0, 4, 2, 0)
            . pack('NNNNNNCCCC', 0xFFFFFFFF, 0, length $loader, length $loader, length $loader, 40 + 56 + length $code, 4, 4, 2, 0);
my $hdr = 'Joy!peff' . 'LO64' . pack('N', 1) . pack('NNNN', 0, 0, 0, 0) . pack('nnN', 2, 2, 0);
open my $o, '>:raw', $out or die; print $o $hdr, $secHdrs, $code, $loader; close $o;
