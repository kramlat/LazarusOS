#!/usr/bin/perl
# Builds HFS+ images with scripts/mkhfsplus.pl, checks them with fsck.hfsplus, then reads every
# file back through the C reader (tests/hfsplus/hfsplus_test.c) and compares the bytes.
use strict; use warnings; use utf8;
use File::Temp qw(tempdir); use File::Path qw(make_path); use File::Compare;
binmode(STDOUT, ':utf8');
my $root = `git rev-parse --show-toplevel`; chomp $root; chdir $root;
my $tmp = tempdir(CLEANUP => 1);
system("cc -Wall -Wextra -O1 -idirafter include -I src/FS/hfsplus -o $tmp/hptest tests/hfsplus/hfsplus_test.c src/FS/hfsplus/hfsplus.c") == 0 or die "cc failed\n";
my ($pass, $fail) = (0, 0);
sub check { my ($ok, $what) = @_; if ($ok) { $pass++; print "ok   $what\n" } else { $fail++; print "FAIL $what\n" } }
sub wfile { my ($p, $d) = @_; utf8::encode($p); open my $f, '>:raw', $p or die "$p: $!"; print $f $d; close $f }
sub rnd { my $n = shift; my $s = ''; $s .= chr(int(rand(256))) for 1 .. $n; $s }

sub scenario {
    my ($name, $opts, $populate) = @_;
    my $t = "$tmp/$name"; make_path("$t/tree"); $populate->("$t/tree");
    system("perl scripts/mkhfsplus.pl -s 16 $opts $t/tree $t.img > /dev/null") == 0 or do { check(0, "$name: build"); return };
    my $fsck = `fsck.hfsplus -fn $t.img 2>&1`;
    check(($fsck =~ /appears to be OK/) ? 1 : 0, "$name: fsck.hfsplus accepts the image") or print $fsck;
    # every regular file, read back by its path
    my @files = split /\n/, `cd $t/tree && find . -type f`;
    my $bad = 0;
    for my $f (@files) {
        (my $p = $f) =~ s{^\.}{};
        my $out = "$t/out.bin";
        my $text = `$tmp/hptest $t.img "$p" 2>/dev/null`;
        # hptest prints the file bytes after the "read N bytes" line
        my ($n) = $text =~ /^read (\d+) bytes$/m;
        open my $fh, '<:raw', "$t/tree/$f"; local $/; my $want = <$fh>; close $fh;
        my $idx = index($text, "read $n bytes\n"); my $got = $idx >= 0 ? substr($text, $idx + length("read $n bytes\n"), $n) : '';
        $bad++ unless defined $n && $n == length($want) && $got eq $want;
    }
    check(($bad == 0 && scalar(@files) > 0) ? 1 : 0, "$name: " . scalar(@files) . " files read back identical");
}

scenario('basic', '', sub { my $d = shift; make_path("$d/System Folder"); wfile("$d/Read Me", "hello\n"); wfile("$d/System Folder/System", "KERNEL"); });
scenario('fragmented', '-f 1', sub { my $d = shift; wfile("$d/big", rnd(150000)); wfile("$d/small", rnd(5000)); });   # >8 extents: overflow tree
scenario('many', '', sub { my $d = shift; make_path("$d/Docs"); for my $i (1 .. 400) { wfile(sprintf("$d/Docs/File number %04d with a fairly long name to fill nodes", $i), "content $i\n") } });
scenario('unicode', '', sub { my $d = shift; wfile("$d/caf\x{e9}", "latin1\n"); { my $p = "$d/\x{65e5}\x{672c}\x{8a9e}"; utf8::encode($p); make_path($p); } wfile("$d/\x{65e5}\x{672c}\x{8a9e}/\x{3053}\x{3093}.txt", "japanese\n"); wfile("$d/\x{3b1}\x{3b2}\x{3b3}", "greek\n"); });
# resource forks: NAME.rsrc beside NAME; one small, one big and fragmented (overflow records for fork type 0xFF)
for my $frag (0, 1) {
    my $t = "$tmp/rsrc$frag"; make_path("$t/tree");
    wfile("$t/tree/Doc", "data fork $frag\n"); my $rf = rnd($frag ? 90000 : 3000); wfile("$t/tree/Doc.rsrc", $rf);
    wfile("$t/tree/Plain", "no resource fork\n");
    system("perl scripts/mkhfsplus.pl -s 16 " . ($frag ? "-f 1 " : "") . "$t/tree $t.img > /dev/null") == 0 or die "build";
    my $fsck = `fsck.hfsplus -fn $t.img 2>&1`;
    check(($fsck =~ /appears to be OK/) ? 1 : 0, "rsrc frag=$frag: fsck.hfsplus accepts the image") or print $fsck;
    my $text = `$tmp/hptest $t.img "/Doc" rsrc 2>/dev/null`;
    my ($n) = $text =~ /^read (\d+) bytes$/m; my $idx = defined $n ? index($text, "read $n bytes\n") : -1;
    my $got = $idx >= 0 ? substr($text, $idx + length("read $n bytes\n"), $n) : '';
    check((defined $n && $n == length($rf) && $got eq $rf) ? 1 : 0, "rsrc frag=$frag: resource fork read back identical (" . length($rf) . " bytes)");
    my $d = `$tmp/hptest $t.img "/Doc" 2>/dev/null`; check(($d =~ /data fork $frag/) ? 1 : 0, "rsrc frag=$frag: data fork intact beside it");
}
# the Desktop Database: two hidden files at the root, BTFL/DMGR and DTFL/DMGR
{
    my $t = "$tmp/ddb"; make_path("$t/tree");
    system("perl scripts/mkdesktopdb.pl $t/tree >/dev/null") == 0 or die "mkdesktopdb";
    system("perl scripts/mkhfsplus.pl -s 8 -t 'Desktop DB=BTFL/DMGR' -t 'Desktop DF=DTFL/DMGR' -i 'Desktop DB' -i 'Desktop DF' $t/tree $t.img >/dev/null") == 0 or die "build";
    my $fsck = `fsck.hfsplus -fn $t.img 2>&1`;
    check(($fsck =~ /appears to be OK/) ? 1 : 0, "desktop database: fsck.hfsplus accepts the image") or print $fsck;
    my $ls = `$tmp/hptest $t.img 2>/dev/null`;
    check(($ls =~ /Desktop DB .*flags=0x4000 type=BTFL creator=DMGR data=512/) ? 1 : 0, "desktop database: Desktop DB is hidden, BTFL/DMGR");
    check(($ls =~ /Desktop DF .*flags=0x4000 type=DTFL creator=DMGR data=512/) ? 1 : 0, "desktop database: Desktop DF is hidden, DTFL/DMGR");
}
# the write half: random create/write/truncate/delete/rename against a model, live and after a remount, then fsck
system("cc -Wall -Wextra -O1 -idirafter include -I src/FS/hfsplus -o $tmp/hpwrite tests/hfsplus/hpwrite_test.c src/FS/hfsplus/hfsplus.c") == 0 or die "cc failed\n";
for my $cfg (['roomy', 32, 1, 1500, 200, ''], ['full disk', 4, 7, 4000, 60, ''], ['full + fragmented', 6, 21, 4000, 20, '-f 1']) {
    my ($name, $mb, $seed, $ops, $kb, $frag) = @$cfg;
    my $t = "$tmp/w"; make_path("$t/tree"); wfile("$t/tree/Read Me", "seed\n");
    system("perl scripts/mkhfsplus.pl -s $mb $frag $t/tree $t.img > /dev/null") == 0 or die "build";
    my $out = `$tmp/hpwrite $t.img $seed $ops $kb 2>&1`;
    check(($out =~ /0 failures, live ok, remount ok/) ? 1 : 0, "write stress ($name): model matches live and after remount") or print $out;
    my $fsck = `fsck.hfsplus -fn $t.img 2>&1`;
    check(($fsck =~ /appears to be OK/) ? 1 : 0, "write stress ($name): fsck.hfsplus accepts the result") or print $fsck;
}
print "\n$pass passed, $fail failed\n";
exit($fail ? 1 : 0);
