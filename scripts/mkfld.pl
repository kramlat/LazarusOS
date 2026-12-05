#!/usr/bin/perl
# Writes the Folder Manager's descriptor resources as binary files for mkrsrc.pl:
#   OUTDIR/fld.bin  'fld#' 0: records of  OSType folderType, uint16 version, Pascal name, padded to an even length.
#                   (Folders inside the System Folder; 'macs', 'desk', 'trsh', 'empt' and 'temp' sit at the volume's root.)
#   OUTDIR/nfd.bin  'nfd#' 0: records of  OSType folderType, OSType parentType, uint32 flags, Pascal name, padded to an even length.
#                   (Nested and later folders; parent 0 = the volume's root, 'macs' = the System Folder.)
use strict; use warnings;
my $d = shift or die "usage: mkfld.pl OUTDIR\n";
my @fld = (
  ['macs','System Folder'], ['desk','Desktop Folder'], ['trsh','Trash'], ['empt','Trash'], ['temp','Temporary Items'],
  ['prnt','PrintMonitor Documents'], ['strt','Startup Items'], ['ctrl','Control Panels'], ['extn','Extensions'],
  ['pref','Preferences'], ['font','Fonts'], ['amnu','Apple Menu Items'], ['sdic','Speakable Items'], ['shdf','Shutdown Items'],
);
my @nfd = (
  ['asup','macs','Application Support'], ['appr','macs','Appearance'], ['thme','appr','Theme Files'], ['dspt','appr','Desktop Pictures'],
  ['cmnu','macs','Contextual Menu Items'], ['cdis','macs','Control Strip Modules'], ['fhlp','macs','Help'],
  ['ilnk','macs','Internet Plug-Ins'], ['mscr','macs','Mac OS ReadMe Files'], ['slib','macs','Shared Libraries'],
  ['scrp','macs','Scripting Additions'], ['text','macs','Text Encodings'], ['favs','macs','Favorites'], ['vinf','sdic','Voices'],
  ['docs','','Documents'], ['apps','','Applications'],
);
sub pstr { my $s = pack('C/a*', $_[0]); $s .= "\0" if length($s) % 2; $s }
open my $f, '>:raw', "$d/fld.bin" or die; print $f $_->[0], pack('n', 0), pstr($_->[1]) for @fld; close $f;
open my $n, '>:raw', "$d/nfd.bin" or die;
print $n $_->[0], ($_->[1] eq '' ? "\0\0\0\0" : $_->[1]), pack('N', 0), pstr($_->[2]) for @nfd; close $n;
