#!/usr/bin/perl
# A PEF ('LO64') with relocations, packed data and imports, for the CFM test.   mkpef2.pl OUT.pef [strong]
# Sections: 0 code (16 bytes), 1 data (128 bytes, 8-byte words), 2 packed data (unpacks to 25 bytes in 32).
# Imports from "TestLib": alpha, beta, and (weak, or with "strong": not weak) gamma.
use strict; use warnings;
my ($out, $mode) = @ARGV; die "usage\n" unless $out; my $weak = (defined $mode && $mode eq 'strong') ? 0 : 0x80;
my $code = pack('C*', (0x90) x 16);
my @w = (8, 0x10, 0, 0, 0, 0x20, 0x30, 0, 0, 0, 0, 0, 0, 0, 0, 0);           # data words, 8 bytes each
my $data = join '', map { pack('Q<', $_) } @w;
my $packed = pack('C*', 3)                                                   # zero 3
           . pack('C', (1 << 5) | 4) . 'ABCD'                                # block copy 4
           . pack('C', (2 << 5) | 2) . pack('C', 2) . 'xy'                   # 'xy' repeated 2+1 times
           . pack('C', (3 << 5) | 1) . pack('C', 2) . pack('C', 2) . 'Z' . 'ab' . 'cd'   # common 'Z', custom 'ab','cd' x2
           . pack('C', (4 << 5) | 1) . pack('C', 1) . pack('C', 2) . 'p' . 'q';          # zeros(1), custom 'p','q'
# relocation instructions for section 1
my @r;
push @r, 0x4000 | (0x0 << 9) | 0;                  # BySectC run 1: w0 += sectionC (code)
push @r, 0x4000 | (0x1 << 9) | 0;                  # BySectD run 1: w1 += sectionD (data)
push @r, 0x6000 | (0x0 << 9) | 0;                  # SmByImport 0 (alpha): w2
push @r, 0x4000 | (0x5 << 9) | 1;                  # ImportRun 2 (beta, gamma): w3, w4
push @r, 0x4000 | (0x3 << 9) | 0;                  # TVector8 x1: w5 += C, w6 += D
push @r, 0x8000 | (8 - 1);                         # IncrPosition 8 bytes: skip w7
push @r, 0x6000 | (0x3 << 9) | 2;                  # SmBySection 2 (packed): w8
push @r, 0x4000 | (0x1 << 9) | 0;                  # BySectD run 1: w9
push @r, 0x9000 | (0 << 8) | (2 - 1);              # SmRepeat: previous 1 block, repeated 2 more times -> w10, w11 (stored repeat-1)
push @r, 0xA000 | (0x0 << 0);                      # SetPosition (two chunks): high 10 bits 0 ...
push @r, 12 * 8;                                   #   ... low 16 bits = byte 96 (word 12)
push @r, 0x0000 | (1 << 6) | 2;                    # BySectDWithSkip: skip 1 word (w12), add sectionD to 2 words (w13, w14)
my $rel = join '', map { pack('n', $_) } @r;
my $strings = "TestLib\0"; my %no;
for my $n ('alpha', 'beta', 'gamma') { $no{$n} = length $strings; $strings .= "$n\0"; }   # library and imported names end in NUL
for my $n ('code', 'data', 'packed') { $no{$n} = length $strings; $strings .= $n; }       # exported names are length-delimited
my @exports = (['code', 0, 0], ['data', 0, 1], ['packed', 0, 2]);
my $power = 0;
my $impSyms = pack('N', $no{alpha}) . pack('N', $no{beta}) . pack('N', ($weak << 24) | $no{gamma});
my $hdrs = 56 + 24; my $impOff = $hdrs; my $relHdrOff = $impOff + length $impSyms; my $relInsOff = $relHdrOff + 12;
my $stringsOff = $relInsOff + length $rel;
my $hashOff = $stringsOff + length $strings; $hashOff += (4 - $hashOff % 4) % 4;
my $loader = pack('N6', 0, 0, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0)
           . pack('N4', 1, 3, 1, $relInsOff)
           . pack('N4', $stringsOff, $hashOff, $power, scalar @exports);
$loader .= pack('NNNN', 0, 0, 0, 0) . pack('NCCn', 3, 0, 0, 0);                # library: name 0, versions 0, count 3, first 0 (below)
substr($loader, 56, 24) = pack('N5', 0, 0, 0, 3, 0) . pack('CCn', 0, 0, 0);   # name, oldImp, cur, symbolCount, firstSymbol, options
$loader .= $impSyms . pack('nnNN', 1, 0, scalar @r, 0) . $rel . $strings;
$loader .= "\0" x ($hashOff - length $loader);
$loader .= pack('N', (scalar(@exports) << 18) | 0) . join('', map { pack('N', (length($_->[0]) << 16)) } @exports)
         . join('', map { pack('NNn', $no{$_->[0]}, $_->[1], $_->[2]) } @exports);
my $off = 40 + 4 * 28;
my @sec = ([0, length $code, length $code, length $code, $off, 0], [0, length $data, length $data, length $data, $off + length $code, 1],
           [0, 32, 32, length $packed, $off + length($code) + length($data), 2],
           [0, length $loader, length $loader, length $loader, $off + length($code) + length($data) + length($packed), 4]);
my $sh = join '', map { pack('NNNNNN', 0xFFFFFFFF, $_->[0], $_->[1], $_->[2], $_->[3], $_->[4]) . pack('CCCC', $_->[5], 4, 2, 0) } @sec;
my $hdr = 'Joy!peff' . 'LO64' . pack('N', 1) . pack('N4', 0, 0, 0, 0) . pack('nnN', 4, 3, 0);
open my $o, '>:raw', $out or die; print $o $hdr, $sh, $code, $data, $packed, $loader; close $o;
