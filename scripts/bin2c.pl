#!/usr/bin/perl
# bin2c.pl - embed a file as a C array: const unsigned char <name>_data[] and const unsigned int <name>_size.
# usage: bin2c.pl <input> <output.c> <name>
use strict; use warnings;
die "usage: $0 input output.c name\n" unless @ARGV == 3;
my ($in, $out, $name) = @ARGV;
open(my $fh, '<:raw', $in) or die "$in: $!\n";
my $data = do { local $/; <$fh> }; close $fh;
open(my $o, '>', $out) or die "$out: $!\n";
print $o "/* Generated from $in by scripts/bin2c.pl. */\n";
print $o "const unsigned char ${name}_data[] = {\n";
my @b = unpack('C*', $data);
for (my $i = 0; $i < @b; $i += 12) {
    my $e = $i + 11 < $#b ? $i + 11 : $#b;
    print $o '  ', join(', ', map { sprintf '0x%02x', $_ } @b[$i .. $e]), ($e < $#b ? ',' : ''), "\n";
}
print $o "};\nconst unsigned int ${name}_size = sizeof(${name}_data);\n";
close $o;
