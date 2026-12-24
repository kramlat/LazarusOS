#!/usr/bin/perl
# mklogin_rsrc.pl OUT - the resource fork base of System Folder:Login: the dialog's DLOG 128 and its item list DITL 128.
# DITL item: 4 bytes (a handle's room), the rect (top left bottom right), the type byte (statText 8, editText 16, button 4;
# +128 disabled), the length byte and the text, padded to an even length. The first editText is the name, the second the password.
use strict; use warnings; use File::Temp qw(tempdir);
my $out = shift or die "usage: mklogin_rsrc.pl OUT\n";
my $t = tempdir(CLEANUP => 1);
sub item { my ($type, $r, $text) = @_; my $d = pack('x4 n4 C C/a*', @$r, $type, $text); $d .= "\0" if length($d) % 2; $d }
my @items = (
    item(8 + 128,  [10, 16, 28, 304],  'Log in to LazarusOS'),
    item(8 + 128,  [46, 16, 64, 96],   'Name:'),
    item(16,       [44, 100, 66, 300], ''),
    item(8 + 128,  [82, 16, 100, 96],  'Password:'),
    item(16,       [80, 100, 102, 300], ''),
    item(4,        [126, 228, 148, 304], 'Log In'),
);
open my $f, '>:raw', "$t/ditl" or die; print $f pack('n', @items - 1), @items; close $f;
# DLOG: bounds, procID (2: plain box), visible, goAway, refCon ('NOFR': no frame, no fill, no shadow), the item list's ID, the title
open my $g, '>:raw', "$t/dlog" or die; print $g pack('n4 n C x C x N n C/a*', 250, 352, 420, 672, 2, 1, 0, 0x4E4F4652, 128, ''); close $g;
system('perl', 'scripts/mkrsrc.pl', $out, '-r', "DITL:128:Login:$t/ditl", '-r', "DLOG:128:Login:$t/dlog") == 0 or die "mkrsrc failed\n";
