#!/usr/bin/perl
# Builds the fat kernel: one file holding a kernel image per CPU, each at its own 4096-aligned offset (see efi/fatkernel.h).
# Usage: mkfat.pl OUT.fat MACHINE=KERNEL.elf ...      (MACHINE is the ELF e_machine: 62 x86_64, 183 aarch64, 243 riscv64)
use strict; use warnings;
my ($out, @slices) = @ARGV;
die "usage: mkfat.pl OUT MACHINE=FILE ...\n" unless defined $out && @slices;
my @img;
for my $s (@slices) {
    my ($m, $f) = $s =~ /^(\d+)=(.+)$/ or die "bad slice '$s'\n";
    open my $fh, '<:raw', $f or die "$f: $!\n"; local $/; my $d = <$fh>; close $fh;
    die "$f: not an ELF64 file\n" unless substr($d, 0, 5) eq "\x7fELF\x02";
    push @img, [$m, $d];
}
my $hdrsize = 8 + 12 * @img;
die "too many slices\n" if $hdrsize > 4096;
my ($table, $body, $at) = (pack('NN', 0x4C5A4654, scalar @img), '', 4096);
for my $i (@img) {
    $table .= pack('NNN', $i->[0], $at, length $i->[1]);
    $body .= $i->[1] . "\0" x ((4096 - length($i->[1]) % 4096) % 4096);
    $at += length($i->[1]) + (4096 - length($i->[1]) % 4096) % 4096;
}
open my $o, '>:raw', $out or die "$out: $!\n";
print $o $table, "\0" x (4096 - length $table), $body;
close $o or die;
printf "fat kernel %s: %d slices, %d bytes\n", $out, scalar @img, $at;
