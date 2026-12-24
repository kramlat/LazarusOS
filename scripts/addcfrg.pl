#!/usr/bin/perl
# addcfrg.pl OUT BASE.rsrc APP.pef NAME CREATOR TITLE - an application's resource fork: BASE (its icons and bundle; empty is fine) plus the
# 'cfrg' (ID 0) that says where its code is, as a classic PEF application has it: one application member, the PEF container
# as the resource 'rseg' 0 of the same fork (the data fork stays empty, as a classic application's does when its code is a resource), for the architecture in the PEF's header.
# It also carries the owner resource: type CREATOR, ID 0, a Pascal string, the program's about string ("TITLE for LazarusOS"), - what the Finder calls the program's signature.
use strict; use warnings; use File::Temp qw(tempdir);
my ($out, $base, $pef, $name, $creator, $title) = @ARGV; die "usage: addcfrg.pl OUT BASE.rsrc APP.pef NAME CREATOR TITLE\n" unless defined $title && length($creator) == 4;
my $tmp = tempdir(CLEANUP => 1);
system('perl', 'scripts/mkfatpef.pl', '--app', '--rseg', '--name', $name, "$tmp/data.pef", "$tmp/app.cfrg", $pef) == 0 or die "mkfatpef failed\n";
system('cmp', '-s', $pef, "$tmp/data.pef") == 0 or die "$pef: the container would change\n";
my @in = -s $base ? ('-i', $base) : ();
open my $oh, '>:raw', "$tmp/owner" or die; my $about = "$title for LazarusOS"; print $oh pack(q(C), length $about) . $about; close $oh;
system('perl', 'scripts/mkrsrc.pl', $out, @in, '-r', "rseg:0:$name:$tmp/data.pef", '-r', "cfrg:0:$name:$tmp/app.cfrg", '-r', "$creator:0:$title:$tmp/owner") == 0 or die "mkrsrc failed\n";
