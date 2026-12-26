#!/usr/bin/perl
# Regenerate src/Apps/ResEdit/resources/ResEdit.icons.rsrc: the bundle ('RSED' BNDL, FREFs) and the icon families made from
# the SVGs beside it, at every depth and size mkicons.pl makes (1/4/8-bit and the 'icns' family: 32, 16 and mini icons).
# Needs what scripts/mkicons.pl needs (rsvg-convert, magick).
#   application.svg -> 128 (the program, APPL)    document.svg -> 129 (a resource file, 'rsrc')
#   stationary.svg -> 130 (PSTA, and the stationery of a resource file, 'sSRC': local ID 3, FREF 131)
use strict; use warnings; use FindBin;
chdir "$FindBin::Bin/.." or die;
my $dir = 'src/Apps/ResEdit/resources';
use File::Temp qw(tempdir);
my $tmp = tempdir(CLEANUP => 1);
sub file { my ($n, $d) = @_; open my $h, '>:raw', "$tmp/$n" or die; print $h $d; close $h; return "$tmp/$n" }
my @res;
# local IDs 0 (APPL), 1 ('rsrc'), 2 (PSTA) and 3 ('sSRC'): the icon is the resource ID's own, and the stationery types wear the stationery icon (130)
my $bndl = pack('a4 n', 'RSED', 0) . pack('n', 1) . 'ICN#' . pack('n', 3) . pack('nn', 0, 128) . pack('nn', 1, 129) . pack('nn', 2, 130) . pack('nn', 3, 130) . 'FREF' . pack('n', 3) . pack('nn', 0, 128) . pack('nn', 1, 129) . pack('nn', 2, 130) . pack('nn', 3, 131);
push @res, '--res', 'BNDL:128::' . file('bndl', $bndl);
push @res, '--res', 'FREF:128::' . file('fref128', pack('a4 n C', 'APPL', 0, 0));
push @res, '--res', 'FREF:129::' . file('fref129', pack('a4 n C', 'rsrc', 1, 0));
push @res, '--res', 'FREF:130::' . file('fref130', pack('a4 n C', 'PSTA', 2, 0));
push @res, '--res', 'FREF:131::' . file('fref131', pack('a4 n C', 'sSRC', 3, 0));
my @icons = ('--icon', "128:$dir/application.svg:2:3", '--icon', "129:$dir/document.svg:2:3", '--icon', "130:$dir/stationary.svg:2:3");
system('perl', 'scripts/mkicons.pl', "$dir/ResEdit.icons.rsrc", @icons, @res) == 0 or die "mkicons failed\n";
