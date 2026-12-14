#!/usr/bin/perl
# Writes the Folder Manager's descriptor resources as binary files for mkrsrc.pl:
#   OUTDIR/fld.bin  'fld#' 0: records of  OSType folderType, uint16 version, Pascal name, padded to an even length.
#                   (Folders inside the System Folder; 'macs', 'empt' and 'temp' sit at the volume's root. The Desktop Folder
#                   'desk' and the Trash 'trsh' are 'ufd#' records now.)
#   OUTDIR/nfd.bin  'nfd#' 0: records of  OSType folderType, OSType parentType, uint32 flags, Pascal name, padded to an even length.
#                   (Nested and later folders; parent 0 = the volume's root, 'macs' = the System Folder.)
#   OUTDIR/ufd.bin  'ufd#' 0: like 'nfd#', for the user's folders and the root level, and each record also names its icon:
#                   OSType folderType, OSType parentType, uint32 flags, SInt16 iconID, Pascal name, padded to an even length.
#                   iconID is an 'ICN#' resource ID in the System file (0 = no special icon). Applications and Documents live here.
use strict; use warnings;
my $d = shift or die "usage: mkfld.pl OUTDIR\n";
my @fld = (
  ['macs','System Folder'], ['empt','Trash'], ['temp','Temporary Items'],
  ['prnt','PrintMonitor Documents'], ['strt','Startup Items'], ['ctrl','Control Panels'], ['extn','Extensions'],
  ['pref','Preferences'], ['font','Fonts'], ['amnu','Apple Menu Items'], ['sdic','Speakable Items'], ['shdf','Shutdown Items'],
);
my @nfd = (
  ['asup','macs','Application Support'], ['appr','macs','Appearance'], ['thme','appr','Theme Files'], ['dspt','appr','Desktop Pictures'],
  ['prof','macs','ColorSync Profiles'], ['cmnu','macs','Contextual Menu Items'], ['cdis','macs','Control Strip Modules'], ['tmpl','macs','Templates'], ['fhlp','macs','Help'],
  ['ilnk','macs','Internet Plug-Ins'], ['mscr','macs','Mac OS ReadMe Files'], ['slib','macs','Shared Libraries'],
  ['scrp','macs','Scripting Additions'], ['text','macs','Text Encodings'], ['favs','macs','Favorites'], ['vinf','sdic','Voices'],
  ['usrs','','Users'], ['cusr','usrs','User'],            # the Users folder, and the user's home folder inside it
);
# type, parent ('' = the volume's root), icon ID ('ICN#' in the System file), name
# (Pictures, Videos and Downloads live in the user's home folder, 'cusr'; Applications and Documents at the root.)
# 'desk', the Desktop Folder, uses the desktop's own icon (-3992, the classic kDesktopIconResource); a per-user Desktop folder can
# be added later beside this one, for the common desktop items and the user's own.
my @ufd = (
  ['desk','',-3992,'Desktop Folder'], ['trsh','',0,'Trash'],       # the Trash gets no icon from here: the Finder draws it as the trash can
  ['apps','',-3705,'Applications'], ['docs','',-3709,'Documents'],
  ['pdoc','cusr',142,'Pictures'], ['mdoc','cusr',143,'Videos'], ['down','cusr',144,'Downloads'],
);
sub pstr { my $s = pack('C/a*', $_[0]); $s .= "\0" if length($s) % 2; $s }
open my $f, '>:raw', "$d/fld.bin" or die; print $f $_->[0], pack('n', 0), pstr($_->[1]) for @fld; close $f;
open my $n, '>:raw', "$d/nfd.bin" or die;
print $n $_->[0], ($_->[1] eq '' ? "\0\0\0\0" : $_->[1]), pack('N', 0), pstr($_->[2]) for @nfd; close $n;
open my $u, '>:raw', "$d/ufd.bin" or die;
print $u $_->[0], ($_->[1] eq '' ? "\0\0\0\0" : $_->[1]), pack('N', 0), pack('n', $_->[2]), pstr($_->[3]) for @ufd; close $u;
