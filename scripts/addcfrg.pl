#!/usr/bin/perl
# addcfrg.pl [--lib] OUT BASE.rsrc PEF NAME [CREATOR TITLE] - the resource fork of a program or a shared library whose code is a
# resource: BASE (its icons and bundle; empty is fine) plus the PEF container as the resource 'rseg' 0 and the 'cfrg' (ID 0) that names
# it (kOnDiskSegmented), as a classic fragment has it: one member for the architecture in the PEF's header, an application's by default,
# a library's with --lib. The data fork stays empty, as a classic file's does when its code is a resource.
# An application also carries the owner resource: type CREATOR, ID 0, a Pascal string, the program's about string ("TITLE for LazarusOS").
use strict; use warnings; use File::Temp qw(tempdir);
my $lib = (@ARGV && $ARGV[0] eq '--lib') ? shift : undef;
my ($out, $base, $pef, $name, $creator, $title) = @ARGV;
die "usage: addcfrg.pl [--lib] OUT BASE.rsrc PEF NAME [CREATOR TITLE]\n" unless defined $name && ($lib || (defined $title && length($creator) == 4));
my $tmp = tempdir(CLEANUP => 1);
system('perl', 'scripts/mkfatpef.pl', ($lib ? () : '--app'), '--rseg', '--name', $name, "$tmp/data.pef", "$tmp/app.cfrg", $pef) == 0 or die "mkfatpef failed\n";
system('cmp', '-s', $pef, "$tmp/data.pef") == 0 or die "$pef: the container would change\n";
my @in = -s $base ? ('-i', $base) : ();
my @owner;
unless ($lib) {
    open my $oh, '>:raw', "$tmp/owner" or die; my $about = "$title for LazarusOS"; print $oh pack(q(C), length $about) . $about; close $oh;
    @owner = ('-r', "$creator:0:$title:$tmp/owner");
}
system('perl', 'scripts/mkrsrc.pl', $out, @in, '-r', "rseg:0:$name:$tmp/data.pef", '-r', "cfrg:0:$name:$tmp/app.cfrg", @owner) == 0 or die "mkrsrc failed\n";
