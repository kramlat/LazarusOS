#!/usr/bin/perl
# rom_imports.pl - the kernel services the Toolbox ROM calls that are not in the host table.
# Every symbol the ROM objects leave undefined becomes a stub jumping through a slot the kernel fills at boot.
# usage: rom_imports.pl <nm> <gen-dir> <object>...   -> <gen-dir>/rom_imports.txt, rom_imports.S, rom_imports_kernel.c
use strict; use warnings;
my ($nm, $gen, @obj) = @ARGV;
die "usage: $0 nm gen-dir objects...\n" unless @obj;
my (%defined, %undef);
open(my $d, '-|', $nm, '-g', '--defined-only', @obj) or die "$nm: $!\n";
while (<$d>) { my @f = split; $defined{$f[2]} = 1 if @f == 3; }
close $d;
open(my $u, '-|', $nm, '-u', @obj) or die "$nm: $!\n";
while (<$u>) { my @f = split; $undef{$f[1]} = 1 if @f == 2; }
close $u;
my @imports = sort grep { !$defined{$_} && !/^__rom_/ } keys %undef;
open(my $o, '>', "$gen/rom_imports.txt") or die; print $o "$_\n" for @imports; close $o;
system($^X, "scripts/gen_rom_imports.pl", "$gen/rom_imports.txt", "$gen/rom_imports.S", "$gen/rom_imports_kernel.c") == 0 or die "gen_rom_imports.pl failed\n";
