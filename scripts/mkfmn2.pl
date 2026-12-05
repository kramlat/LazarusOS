#!/usr/bin/perl
# Writes the Finder's menus as 'fmn2' resources, one binary file per menu: OUTDIR/fmn2_<menuID>.bin
#   uint16 version (1), int16 menuID, int16 procID, uint32 enableFlags, Pascal title, padded even,
#   uint16 itemCount, then per item: uint32 commandID, uint16 modifiers (bit 0 = Command), uint8 keyEquiv, uint8 markChar,
#   uint8 style, uint8 iconType, int16 iconID, Pascal text padded even.
# A rule is text "-" with command 0. Text here is the English default; the Finder substitutes the localized string for
# the commands it has one for. (Big-endian throughout, like every classic resource.)
use strict; use warnings;
my $d = shift or die "usage: mkfmn2.pl OUTDIR\n";
sub pstr { my $s = pack('C/a*', $_[0]); $s .= "\0" if length($s) % 2; $s }
my $C = 1;
my %menus = (
  129 => ['File', [
     ['newf','New Folder','N'], ['open','Open','O'], ['prnt','Print','P'], ['clos','Close','W'], ['-'],
     ['info','Get Info','I'], ['shar','Sharing...',''], ['dupl','Duplicate','D'], ['alis','Make Alias','M'], ['puta','Put Away','Y'], ['-'],
     ['find',"Find\xC9",'F'], ['fgan','Find Again','G'] ]],
  130 => ['Edit', [
     ['undo','Undo','Z'], ['-'], ['cut ','Cut','X'], ['copy','Copy','C'], ['past','Paste','V'], ['clea','Clear',''], ['-'], ['sela','Select All','A'] ]],
  131 => ['View', [
     ['vwic','by Icon',''], ['vwnm','by Name',''], ['vwsz','by Size',''], ['vwkd','by Kind',''], ['vwlb','by Label',''], ['vwdt','by Date',''] ]],
  132 => ['Label', [
     ['lbl0','None',''], ['-'], ['lbl1','Essential',''], ['lbl2','Hot',''], ['lbl3','In Progress',''], ['lbl4','Cool',''],
     ['lbl5','Personal',''], ['lbl6','Project 1',''], ['lbl7','Project 2',''] ]],
  133 => ['Special', [
     ['clup','Clean Up Desktop',''], ['empt','Empty Trash',''], ['-'], ['ejct','Eject','E'], ['eras','Erase Disk',''], ['-'],
     ['rest','Restart',''], ['shut','Shut Down',''] ]],
);
for my $id (sort keys %menus) {
  my ($title, $items) = @{$menus{$id}};
  my $b = pack('n n n N', 1, $id, 0, 0xFFFFFFFF) . pstr($title) . pack('n', scalar @$items);
  for my $it (@$items) {
    my ($cmd, $text, $key) = @$it;
    if ($cmd eq '-') { $b .= pack('N n C C C C n', 0, 0, 0, 0, 0, 0, 0) . pstr('-'); next; }
    my $mark = $cmd eq 'vwic' ? 0x12 : 0;                          # folder windows open in icon view
    $b .= pack('N n C C C C n', unpack('N', $cmd), $key ne '' ? $C : 0, $key ne '' ? ord($key) : 0, $mark, 0, 0, 0) . pstr($text);
  }
  open my $f, '>:raw', "$d/fmn2_$id.bin" or die; print $f $b; close $f;
}
