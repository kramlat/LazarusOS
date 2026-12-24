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
# Mac OS 8.5+ Finder layout. An item whose key is "\x1B" is hierarchical: its markChar is the submenu's ID (as classic
# Menu Manager has it); the submenu is another 'fmn2' (132 Label, 135 Get Info, 136 Arrange, 138 New).
my %menus = (
  129 => ['File', [
     ['new ','New',"\x1B",138], ['open','Open','O'], ['prnt','Print','P'], ['trsh','Move To Trash',''], ['-'],
     ['clos','Close Window','W'], ['info','Get Info',"\x1B",135], ['labl','Label',"\x1B",132], ['wall','Finder Wallpaper',"\x1B",137], ['-'],
     ['dupl','Duplicate','D'], ['alis','Make Alias','M'], ['favs','Add To Favorites',''], ['puta','Put Away','Y'], ['-'],
     ['find',"Find\xC9",'F'], ['fgan','Find Again','G'], ['-'],
     ['shor','Show Original','R'], ['-'], ['pgsu',"Page Setup\xC9",''], ['prtw',"Print Window\xC9",''] ]],
  130 => ['Edit', [
     ['undo','Undo','Z'], ['-'], ['cut ','Cut','X'], ['copy','Copy','C'], ['past','Paste','V'], ['clea','Clear',''], ['sela','Select All','A'], ['-'],
     ['shcb','Show Clipboard',''], ['-'], ['pref',"Preferences\xC9",''] ]],
  131 => ['View', [
     ['vicn','as Icons',''], ['vbtn','as Buttons',''], ['vlst','as List',''], ['-'],
     ['vwin','as Window',''], ['vpop','as Pop-up Window',''], ['-'],
     ['clup','Clean Up',''], ['arng','Arrange',"\x1B",136], ['rcol','Reset Column Positions',''], ['vprm','Show Permissions',''], ['vopt',"View Options\xC9",''] ]],
  132 => ['Label', [
     ['lbl0','None',''], ['-'], ['lbl1','Essential',''], ['lbl2','Hot',''], ['lbl3','In Progress',''], ['lbl4','Cool',''],
     ['lbl5','Personal',''], ['lbl6','Project 1',''], ['lbl7','Project 2',''] ]],
  133 => ['Special', [
     ['empt',"Empty Trash\xC9",''], ['-'], ['ejct','Eject','E'], ['eras',"Erase Disk\xC9",''], ['-'],
     ['logo',"Log Off",''], ['-'], ['slep','Sleep',''], ['hibe','Hibernate',''], ['rest','Restart',''], ['shut','Shut Down',''] ]],
  138 => ['New', [
     ['newf','Folder','N'] ]],                                   # Copland's File > New: Folder now; the other things that can be made go here
  135 => ['Get Info', [
     ['ginf','General Information','I'], ['shar','Sharing',''], ['secu','Security',''], ['memi','Memory',''] ]],   # Sharing and Security are disabled until they exist; more pages will be added here
  136 => ['Arrange', [
     ['vwnm','by Name',''], ['smod','by Date Modified',''], ['scre','by Date Created',''], ['vwsz','by Size',''], ['vwkd','by Kind',''], ['vwlb','by Label',''], ['vwow','by Owner',''], ['vwgr','by Group',''], ['vwac','by Access',''] ]],
);
for my $id (sort keys %menus) {
  my ($title, $items) = @{$menus{$id}};
  my $b = pack('n n n N', 1, $id, 0, 0xFFFFFFFF) . pstr($title) . pack('n', scalar @$items);
  for my $it (@$items) {
    my ($cmd, $text, $key, $sub) = @$it;
    if ($cmd eq '-') { $b .= pack('N n C C C C n', 0, 0, 0, 0, 0, 0, 0) . pstr('-'); next; }
    my $mark = ($cmd eq 'vicn' || $cmd eq 'vwin') ? 0x12 : (defined $sub ? $sub : 0);   # folder windows open in icon view; a submenu item carries its menu ID
    my $mods = ($key ne '' && $key ne "\x1B") ? $C : 0;
    $b .= pack('N n C C C C n', unpack('N', $cmd), $mods, $key ne '' ? ord($key) : 0, $mark, 0, 0, 0) . pstr($text);
  }
  open my $f, '>:raw', "$d/fmn2_$id.bin" or die; print $f $b; close $f;
}
