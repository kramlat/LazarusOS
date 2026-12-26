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
# The built-in templates (TMPL resources named for the type they describe): written here, not taken from anywhere.
# Each entry is [label, code]; see src/Apps/ResEdit/tmpl_engine.h for the codes.
my @bits = ("Saves the screen", "Accepts suspend and resume events", "Disables the option", "Can run in the background", "Activates on foreground switch", "Only background", "Wants front clicks", "Accepts app died events", "32-bit compatible", "High-level event aware", "Local and remote high-level events", "Stationery aware", "Uses TextEdit services", "Reserved", "Reserved", "Reserved");
my %tmpl = (
    'STR ' => [ ['String', 'PSTR'] ],
    'STR#' => [ ['Number of strings', 'OCNT'], ['*****', 'LSTC'], ['String', 'PSTR'], ['*****', 'LSTE'] ],
    'vers' => [ ['Major revision', 'HBYT'], ['Minor revision', 'BB04'], ['Bug fix revision', 'BB04'], ['Release stage (20 dev, 40 alpha, 60 beta, 80 final)', 'HBYT'],
                    ['Non-release revision', 'HBYT'], ['Region code', 'DWRD'], ['Short version string', 'PSTR'], ['Long version string', 'PSTR'] ],
    'FREF' => [ ['File type', 'TNAM'], ['Local ID of the icon', 'DWRD'], ['File name', 'PSTR'] ],
    'BNDL' => [ ['Signature', 'TNAM'], ['ID of the signature resource', 'DWRD'], ['Number of types', 'ZCNT'], ['*****', 'LSTC'],
                    ['Type', 'TNAM'], ['Number of entries', 'ZCNT'], ['*****', 'LSTC'], ['Local ID', 'DWRD'], ['Resource ID', 'DWRD'], ['*****', 'LSTE'], ['*****', 'LSTE'] ],
    'SIZE' => [ (map { [$_, 'BBIT'] } @bits), ['Preferred size', 'ULNG'], ['Minimum size', 'ULNG'] ],
    'TMPL' => [ ['*****', 'LSTB'], ['Label', 'PSTR'], ['Type', 'TNAM'], ['*****', 'LSTE'] ],
    'PICK' => [ ['Type', 'TNAM'], ['Flags (1 = show names)', 'HWRD'], ['Cell width', 'DWRD'], ['Cell height', 'DWRD'], ['LDEF (icon, pat )', 'TNAM'] ],
);
# One number per resource type, for its template and its icon alike (scripts/gen_resedit_typeicons.pl draws the icons and writes
# the table); the icon's resource name is the type itself, so the file window finds it by name as well as by number.
my (%typeId, @typeIcons);
open my $idx, '<', "$dir/types/index.txt" or die "run scripts/gen_resedit_typeicons.pl first\n";
while (<$idx>) { chomp; my ($id, $ostype, $svg) = split /\t/; $typeId{$ostype} = $id; push @typeIcons, '--icon', "$id:$svg:2:3:$ostype" }
close $idx;
for my $type (sort keys %tmpl) {
    my $id = $typeId{$type} // die "no type ID for $type\n";
    my $data = join '', map { pack('C/a* a4', $_->[0], $_->[1]) } @{ $tmpl{$type} };
    push @res, '--res', "TMPL:$id:$type:" . file("tmpl_$id", $data);
}
# The pickers: a PICK named for a type, with that type's ID, turns the type's list into a grid (see src/Apps/ResEdit/picker.h).
# type => [cell width, cell height, LDEF]: the icon LDEF draws the resource as an icon, the 'pat ' LDEF as a pattern.
my %pick = ((map { $_ => [66, 56, 'icon'] } qw(icns ICN# ICON icl4 icl8)), (map { $_ => [50, 40, 'icon'] } qw(ics# ics4 ics8 icm# icm4 icm8 kcs# kcs4 kcs8)), 'PAT ' => [52, 56, 'pat ']);
for my $type (sort keys %pick) {
    my $id = $typeId{$type} // die "no type ID for $type\n";
    push @res, '--res', "PICK:$id:$type:" . file("pick_$id", pack('a4 n n n a4', $type, 0, @{ $pick{$type} }[0, 1], $pick{$type}[2]));
}
my @icons = ('--icon', "128:$dir/application.svg:2:3", '--icon', "129:$dir/document.svg:2:3", '--icon', "130:$dir/stationary.svg:2:3", @typeIcons);
system('perl', 'scripts/mkicons.pl', "$dir/ResEdit.icons.rsrc", @icons, @res) == 0 or die "mkicons failed\n";
