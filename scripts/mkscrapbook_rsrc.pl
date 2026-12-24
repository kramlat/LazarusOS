#!/usr/bin/perl
# Regenerate src/Apps/Scrapbook/resources/Scrapbook.icons.rsrc: the Scrapbook's bundle for its real Mac OS codes
# (creator 'movr'; the program is 'APPL', its Scrapbook File 'sfil', a clipping 'scbk') and the document icon made from
# document.svg beside it. The program's own icon (128) and the clipping bundle are kept from the fork already there.
# Needs what scripts/mkicons.pl needs (rsvg-convert, magick).
use strict; use warnings; use FindBin; use File::Temp qw(tempdir); use File::Copy qw(move);
chdir "$FindBin::Bin/.." or die;
my $dir = 'src/Apps/Scrapbook/resources'; my $fork = "$dir/Scrapbook.icons.rsrc";
my $tmp = tempdir(CLEANUP => 1);
sub file { my ($n, $d) = @_; open my $h, '>:raw', "$tmp/$n" or die; print $h $d; close $h; return "$tmp/$n" }
my @res = ('--res', 'BNDL:0::' . file('bndl', pack('a4 n n', 'movr', 0, 1) . 'FREF' . pack('n', 2) . pack('nn' x 3, 0, 128, 1, 129, 2, 130)
                                              . 'ICN#' . pack('n', 2) . pack('nn' x 3, 0, 128, 1, 129, 2, 129)),
           '--res', 'FREF:128::' . file('f128', pack('a4 n C', 'APPL', 0, 0)),
           '--res', 'FREF:129::' . file('f129', pack('a4 n C', 'sfil', 1, 0)),
           '--res', 'movr:0:Scrapbook 1.0:' . file('own', "\x0cScrapbook 1.0"));
system('perl', 'scripts/mkicons.pl', "$tmp/new.rsrc", '--icon', "129:$dir/document.svg:2:3", @res) == 0 or die "mkicons failed\n";
system('perl', 'scripts/mkrsrc.pl', "$tmp/out.rsrc", '-i', $fork, '-i', "$tmp/new.rsrc") == 0 or die "mkrsrc failed\n";
move("$tmp/out.rsrc", $fork) or die "$fork: $!";
