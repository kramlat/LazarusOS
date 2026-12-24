#!/usr/bin/perl
# lzpasswd.pl USER PASSWORD [SALT] - prints the shadow line for an account: the "$lz5$" hash of include/Posix/pwdb.h.
use strict; use warnings; use Digest::SHA qw(sha256 sha256_hex);
my ($user, $pw, $salt) = @ARGV;
die "usage: lzpasswd.pl USER PASSWORD [SALT]\n" unless defined $pw;
$salt //= join '', map { ('a'..'z', 0..9)[rand 36] } 1..8;
my $d = sha256("$salt:$pw");
$d = sha256($d . $salt . $pw) for 1..4999;
printf "%s:\$lz5\$%s\$%s:20446:0:99999:7:::\n", $user, $salt, unpack('H*', $d);
