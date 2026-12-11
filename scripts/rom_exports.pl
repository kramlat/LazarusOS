#!/usr/bin/perl
# rom_exports.pl - the symbols the kernel links against: everything global the ROM's exported part defines (code, data, bss,
# read-only data, weak, common), plus qd and the import table. Writes the list and a copy of the ROM ELF keeping only those.
# usage: rom_exports.pl <nm> <objcopy> <rom.elf> <exports.txt> <exports.elf> <exported-object>...
use strict; use warnings;
my ($nm, $objcopy, $rom, $txt, $elf, @obj) = @ARGV;
die "usage: $0 nm objcopy rom.elf exports.txt exports.elf objects...\n" unless @obj;
my %sym = map { $_ => 1 } qw(qd rom_import_slots rom_import_count);
open(my $d, '-|', $nm, '-g', '--defined-only', @obj) or die "$nm: $!\n";
while (<$d>) { my @f = split; $sym{$f[2]} = 1 if @f == 3 && $f[1] =~ /[TDBRVWC]/; }
close $d;
open(my $o, '>', $txt) or die; print $o "$_\n" for sort keys %sym; close $o;
system($objcopy, "--keep-global-symbols=$txt", $rom, $elf) == 0 or die "objcopy failed\n";
