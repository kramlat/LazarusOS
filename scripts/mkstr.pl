#!/usr/bin/perl
# Writes a 'STR ' resource body: a Pascal string (length byte, then the text; MacRoman-safe ASCII here).
#   mkstr.pl OUT "text"
use strict; use warnings;
my ($out, $text) = @ARGV;
die "usage: mkstr.pl OUT TEXT\n" unless defined $text;
die "string longer than 255 bytes\n" if length($text) > 255;
open my $f, '>:raw', $out or die "$out: $!";
print $f pack('C', length $text), $text;
close $f;
