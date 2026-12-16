#!/usr/bin/perl
# Regenerate src/Apps/MacPaint/resources/MacPaint.icons.rsrc: the bundle ('MPNT' BNDL, FREFs) and the icon families made from
# the SVGs beside it. Needs what scripts/mkicons.pl needs (rsvg-convert, magick).
#   application.svg -> 128 (the program, APPL)    document.svg -> 129 PNTG, 131 PNT8, 132 PN24    stationary.svg -> 130 (PSTA)
#   and the same stationery icon for 'sNTG', PNTG's stationery (FREF 133 -> local ID 5 -> icon 130), so a stationery pad is known as such
use strict; use warnings; use FindBin; use File::Temp qw(tempdir);
chdir "$FindBin::Bin/.." or die;
my $dir = 'src/Apps/MacPaint/resources';
my $tmp = tempdir(CLEANUP => 1);
my @types = (['APPL', 128, 'application'], ['PNTG', 129, 'document'], ['PSTA', 130, 'stationary'], ['PNT8', 131, 'document'], ['PN24', 132, 'document']);
sub file { my ($n, $d) = @_; open my $h, '>:raw', "$tmp/$n" or die; print $h $d; close $h; return "$tmp/$n" }
my @res;
my @local = ((map { [$_ - 128, $_] } 128 .. 132), [5, 133]);                              # local ID, resource ID (the FREF's; the icon is the type's, below)
my $imap = join '', map { pack('nn', $_ - 128, $_) } 128 .. 132; $imap .= pack('nn', 5, 130);   # sNTG wears the stationery icon
my $fmap = join '', map { pack('nn', @$_) } @local;
my $bndl = pack('a4 n', 'MPNT', 0) . pack('n', 1) . 'ICN#' . pack('n', 5) . $imap . 'FREF' . pack('n', 5) . $fmap;
push @res, '--res', 'BNDL:128::' . file('bndl', $bndl);
for my $t (@types, ['sNTG', 133, '']) { push @res, '--res', "FREF:$t->[1]::" . file("fref$t->[1]", pack('a4 n C', $t->[0], $t->[1] == 133 ? 5 : $t->[1] - 128, 0)) }
my @icons = map { ('--icon', "$_->[1]:$dir/$_->[2].svg:2:3") } @types;
system('perl', 'scripts/mkicons.pl', "$dir/MacPaint.icons.rsrc", @icons, @res) == 0 or die "mkicons failed\n";
