#!/usr/bin/perl
# Builds a LazarusOS Appearance theme file's resource fork (the layout of the 'pltn'/'tthm' theme files Mac OS 8.5 ships, read from
# the frozen Apple platinum / Ensemble Themes files; nothing of their art or data is used).
#   mktheme.pl OUT.rsrc "Theme Name" [scenes]
#   "scenes" makes a scene collection instead (type 'scen', creator 'appr', like Ensemble Themes: ftag, scen, vers - no tthm, tvar, clut),
#   which is what a sound set is here: its scene's 'snds' tag is where the sounds go.
# Resources: ftag 0 (the display name), tthm 0 (one zero byte), tvar 128 (the colour variants), clut 200.. (one accent colour each),
# scen 2000 (the scene: its tag table; the blocks that are decoded are filled, the pattern and colour blocks of a scene are left empty
# until their layout is understood), vers 1 and 2.  The file's Finder type is 'pltn', creator 'tthm' (set by mkdisk.pl).
use strict; use warnings;
my ($out, $name, $mode) = @ARGV; my $scenes = defined $mode && $mode eq 'scenes'; die "usage: mktheme.pl OUT.rsrc NAME\n" unless defined $name;
my $dir = $0; $dir =~ s{[^/]*$}{}; $dir = '.' if $dir eq '';
# ftag 0: 02 01 14 80, u16 name length, the name, zero padding to 34 bytes, 04 00
my $ftag = pack('CCCC n a*', 0x02, 0x01, $scenes ? 0x06 : 0x14, 0x80, length $name, $name); $ftag .= "\0" x (34 - length $ftag); $ftag .= pack('n', $scenes ? 0x0100 : 0x0400);
# tvar 128: u16 0, u16 default variant (0-based), u16 count, then per variant: Pascal name, u16 clut ID, three 16-bit colour words
my @var = (['Zinc', 0x7A50F0], ['Slate', 0x6A7B8C], ['Rose', 0x9A5A6A], ['Moss', 0x5F7F4F], ['Sand', 0xB39B6A]);
my $tvar = pack('nnn', 0, 0, scalar @var); my %clut;
for my $i (0 .. $#var) {
    my ($n, $rgb) = @{$var[$i]}; my ($r, $g, $b) = (($rgb >> 16) & 255, ($rgb >> 8) & 255, $rgb & 255); my $id = 200 + $i;
    $tvar .= pack('C/a* n nnn', $n, $id, $r * 257, $g * 257, $b * 257);
    $clut{$id} = pack('Nnn nnnn', 0, 0, 0, 0, $r * 257, $g * 257, $b * 257);          # a 1-entry colour table: the variant's accent
}
# scen 2000: u32 0x00010000 first, then 16-byte rows (0, 0x40000000, offset, tag); a closing row; u32 length of the blocks; the blocks.
# An offset counts from the length word, so the first block is at 4. Every block starts with a u32 length.
my @tags = qw(coll epic hcnm hcol lgsf name patn patt sbar sbth smoo smos smsf snds varn vfnt vfsz);
my $blocks = ''; my %off;
sub block { my ($tag, $bytes) = @_; $off{$tag} = 4 + length $blocks; $blocks .= pack('N', length $bytes) . $bytes; }
block('varn', pack('C/a*', $name));                       # the theme's own name
block('epic', pack('C/a*', $name));                       # the scene's name
my $empty = 4 + length $blocks; $blocks .= pack('N', 0);  # what a tag with no data points at
$off{$_} //= $empty for @tags;
my $scen = '';
for my $i (0 .. $#tags) { $scen .= pack('N N N', $i ? 0 : 0x00010000, 0x40000000, $off{$tags[$i]}) . $tags[$i]; }
$scen .= pack('N N N', 0, 0x40000000, $empty) . pack('N', length $blocks) . $blocks;
my $vers = pack('CCCC', 1, 0x00, 0x80, 0) . pack('n', 0) . pack('C/a* C/a*', '1.0', '1.0, LazarusOS');
my $vers2 = $vers;
my $tmp = "$out.d"; mkdir $tmp unless -d $tmp;
my @r = (['ftag', 0, $ftag, ''], ['scen', $scenes ? 2100 : 2000, $scen, $name], ['vers', 1, $vers, ''], ['vers', 2, $vers2, '']);
unless ($scenes) { push @r, ['tthm', 0, "\0", ''], ['tvar', 128, $tvar, '']; push @r, ['clut', $_, $clut{$_}, ''] for sort { $a <=> $b } keys %clut; }
my @args;
for my $r (@r) { my $f = "$tmp/$r->[0]_$r->[1].bin"; $f =~ s/ /_/g; open my $h, '>:raw', $f or die; print $h $r->[2]; close $h; push @args, "-r", "$r->[0]:$r->[1]:$r->[3]:$f"; }
system('perl', "${dir}mkrsrc.pl", $out, @args) == 0 or die "mkrsrc failed\n";
system('rm', '-rf', $tmp);
