#!/usr/bin/perl
# Builds an HFS+ ("Mac OS Extended") volume image from a host directory, written from Apple's TN1150
# format description. Used to make the LazarusOS boot volume and test images; check results with
# fsck.hfsplus and tests/hfsplus.
#
#   mkhfsplus.pl [-s SIZE_MB] [-n VOLNAME] [-b "System Folder"] [-f BLOCKS] [-t PATH=TYPE/CREA]... DIR OUT.img
#     -b  folder (path inside the volume) to bless: its CNID goes in finderInfo[0]
#     -f  fragment file data into pieces of BLOCKS allocation blocks (exercises extents overflow)
#     -i  path of a file or folder to make Finder-invisible (repeatable)
#     -p  path of a file to make a stationery pad (fdFlags 0x0800, repeatable)
#     -t  Finder type/creator for a file, e.g. -t "System Folder/System=zsys/MACS"
use strict; use warnings; use utf8;
use Getopt::Long qw(:config no_ignore_case);
use File::Find (); use Encode ();

my ($sizeMB, $volName, $bless, $frag, @types, @invisible, @pads) = (16, 'LazarusOS Root', undef, 0);
GetOptions('s=i' => \$sizeMB, 'n=s' => \$volName, 'b=s' => \$bless, 'f=i' => \$frag, 't=s' => \@types, 'i=s' => \@invisible, 'p=s' => \@pads) or die "bad options\n";
my ($dir, $outFile) = @ARGV; die "usage: mkhfsplus.pl [options] DIR OUT.img\n" unless defined $outFile;
my %invisible = map { $_ => 1 } @invisible;       # Finder-invisible items (fdFlags 0x4000)
my %pad = map { $_ => 1 } @pads;                  # stationery pads (fdFlags 0x0800)
my %typeFor; for (@types) { /^(.*)=(.{4})\/(.{4})$/ or die "bad -t $_\n"; $typeFor{$1} = [$2, $3]; }

my $BS = 4096;                                   # allocation block size
my $NODE = 4096;                                 # B-tree node size
my $totalBytes = $sizeMB * 1024 * 1024;
my $totalBlocks = int($totalBytes / $BS);
my $epoch = 2082844800;                          # 1904 -> 1970
my $now = time() + $epoch;

# ---------- scan the host tree ----------
sub nameU16 { my $s = shift; Encode::encode('UTF-16BE', Encode::decode('UTF-8', $s)) }
my @items;                                       # { path, name, parent(path), isDir, data }
sub scan {
    my ($path, $rel) = @_;
    opendir(my $dh, $path) or die "$path: $!"; my @n = sort grep { !/^\.\.?$/ } readdir $dh; closedir $dh;
    for my $n (@n) {
        my $p = "$path/$n"; my $r = length $rel ? "$rel/$n" : $n;
        if (-d $p) { push @items, { rel => $r, name => $n, parent => $rel, isDir => 1 }; scan($p, $r); }
        else { open my $f, '<:raw', $p or die; local $/; my $d = <$f>; close $f;
               push @items, { rel => $r, name => $n, parent => $rel, isDir => 0, data => $d }; }
    }
}
scan($dir, '');
# NAME.rsrc next to NAME is NAME's resource fork, not a file of its own
{
    my %byRel = map { $_->{rel} => $_ } grep { !$_->{isDir} } @items;
    my @keep;
    for my $it (@items) {
        if (!$it->{isDir} && $it->{rel} =~ /^(.*)\.rsrc$/ && $byRel{$1}) { $byRel{$1}{rsrc} = $it->{data}; next; }
        push @keep, $it;
    }
    @items = @keep;
}

# ---------- CNIDs ----------
my %cnid = ('' => 2); my $next = 16;
$_->{id} = $cnid{$_->{rel}} = $next++ for grep { $_->{isDir} } @items;
$_->{id} = $next++ for grep { !$_->{isDir} } @items;
my %valence; $valence{ $_->{parent} }++ for @items;
my $fileCount = grep { !$_->{isDir} } @items; my $folderCount = grep { $_->{isDir} } @items;

# ---------- B-tree builder ----------
sub even { $_[0] + ($_[0] & 1) }
sub pad2 { my $s = shift; $s .= "\0" if length($s) & 1; $s }
sub fold_name { join '', map { chr(ord(lc(chr($_)))) } unpack('n*', $_[0]) }    # for sorting only

# $recs: array of [key, data] (key includes the 2-byte length). Returns packed nodes (array of strings)
# and a hash describing the tree. Node 0 is reserved for the header node.
sub build_tree {
    my ($recs, $maxKey, $btAttr, $physNodes) = @_;
    my @nodes = ('');                            # placeholder for the header node
    my (@leafNums, $first, $last);
    my $emit = sub {                             # pack records into one node; returns its number
        my ($kind, $height, $list) = @_;
        my $buf = '' ; my @offs;
        my $off = 14;
        for my $r (@$list) { push @offs, $off; $buf .= $r; $off += length $r; }
        push @offs, $off;
        my $n = pack('NNCCnn', 0, 0, $kind, $height, scalar(@$list), 0) . $buf;
        $n .= "\0" x ($NODE - length($n) - 2 * @offs);
        $n .= pack('n*', reverse @offs);
        push @nodes, $n; return $#nodes;
    };
    my $fits = sub { my ($cur, $r) = @_; my $used = 14 + 2; $used += length($_) + 2 for @$cur; $used + length($r) + 2 <= $NODE };
    my $pack_level = sub {
        my ($items, $kind, $height) = @_;       # items: [ [packedRecord, firstKey, ...] ]
        my (@cur, @out);
        for my $it (@$items) {
            if (@cur && !$fits->([ map { $_->[0] } @cur ], $it->[0])) {
                my $num = $emit->($kind, $height, [ map { $_->[0] } @cur ]); push @out, [ $num, $cur[0][1] ]; @cur = ();
            }
            push @cur, $it;
        }
        if (@cur) { my $num = $emit->($kind, $height, [ map { $_->[0] } @cur ]); push @out, [ $num, $cur[0][1] ]; }
        return \@out;
    };
    my @leafItems = map { [ pad2($_->[0]) . $_->[1] . (length($_->[1]) & 1 ? "\0" : ''), $_->[0] ] } @$recs;
    my $level = @leafItems ? $pack_level->(\@leafItems, 0xFF, 1) : [];
    my $leaves = $level; my $height = 1;
    my $link = sub {                             # sibling links within one level (leaves and index levels alike)
        my $lv = shift;
        for my $i (0 .. $#$lv) {
            my $n = $lv->[$i][0];
            substr($nodes[$n], 0, 4) = pack('N', $i < $#$lv ? $lv->[$i + 1][0] : 0);
            substr($nodes[$n], 4, 4) = pack('N', $i > 0 ? $lv->[$i - 1][0] : 0);
        }
    };
    $link->($leaves);
    while (@$level > 1) {
        $height++;
        my @idx = map { [ pad2($_->[1]) . pack('N', $_->[0]), $_->[1] ] } @$level;
        $level = $pack_level->(\@idx, 0, $height);
        $link->($level);
    }
    my $root = @$level ? $level->[0][0] : 0;
    my $total = scalar @nodes;
    # header node
    my @used = (1) x $total;
    my $map = pack('B*', join('', @used) . '0' x ($NODE * 8));
    my $hrec = pack('nNNNNnnNNnNCCN', @$level ? $height : 0, $root, scalar(@$recs),
                    @$leaves ? $leaves->[0][0] : 0, @$leaves ? $leaves->[-1][0] : 0, $NODE, $maxKey, $physNodes // $total, ($physNodes // $total) - $total, 0, $NODE, 0, 0, $btAttr) . ("\0" x 64);
    my $user = "\0" x 128;
    my $maplen = $NODE - 14 - 106 - 128 - 8;
    my $h = pack('NNCCnn', 0, 0, 1, 0, 3, 0) . $hrec . $user . substr($map, 0, $maplen);
    $h .= pack('n*', 14 + 106 + 128 + $maplen, 14 + 106 + 128, 14 + 106, 14);
    $nodes[0] = $h;
    return (\@nodes, $total);
}

# ---------- data allocation ----------
# layout: block 0 boot+VH, block 1.. allocation file, then extents, catalog, then data
my $bitmapBlocks = int(($totalBlocks + 8 * $BS - 1) / (8 * $BS));
my $cursor = 1; my $allocStart = $cursor; $cursor += $bitmapBlocks;
my $extStart = $cursor;                           # sized after we know the tree
my (%fork, %rfork);                                # file id -> data fork / resource fork allocation
my @overflow;                                     # [fileID, startBlock, [extents]]

# catalog needs file extents, and extents need the catalog size; allocate the metadata files at the
# front using generous fixed room, then the data after them.
my $catBlocksMax = 0;
sub catalog_records {
    my @recs;
    my $thread = sub { my ($id, $parent, $name, $type) = @_;
        my $u = nameU16($name);
        [ pack('nNn', 6, $id, 0), pack('nnN n', $type, 0, $parent, length($u) / 2) . $u ] };
    my $key = sub { my ($parent, $name) = @_; my $u = nameU16($name); pack('nNn', 6 + length($u), $parent, length($u) / 2) . $u };
    my $perm = sub { my $mode = shift; pack('NNCCnN', 0, 0, 0, 0, $mode, 0) };
    my $forkRec = sub { my ($logical, $blocks, $ext) = @_;
        my $e = ''; for my $i (0 .. 7) { $e .= $ext->[$i] ? pack('NN', @{ $ext->[$i] }) : pack('NN', 0, 0); }
        pack('Q>NN', $logical, 0, $blocks) . $e };
    my $folder = sub { my ($id, $val, $info) = @_;
        pack('nnNN NNNNN', 1, 0, $val, $id, $now, $now, $now, $now, 0) . $perm->(0x41ED) . ("\0" x 16) . $info . pack('NN', 0, 0) };
    # root
    my $rootInfo = pack('N8', $bless ? ($cnid{$bless} // die "bless: no such folder $bless\n") : 0, 0, 0, 0, 0, 0, 0, 0);
    push @recs, [ $key->(1, $volName), $folder->(2, $valence{''} // 0, "\0" x 16) ];
    push @recs, [ pack('nNn', 6, 2, 0), pack('nnNn', 3, 0, 1, length(nameU16($volName)) / 2) . nameU16($volName) ];
    for my $it (@items) {
        my $pid = $cnid{ $it->{parent} };
        if ($it->{isDir}) {
            push @recs, [ $key->($pid, $it->{name}), $folder->($it->{id}, $valence{ $it->{rel} } // 0, "\0" x 16) ];
            push @recs, $thread->($it->{id}, $pid, $it->{name}, 3);
        } else {
            my ($ty, $cr) = @{ $typeFor{ $it->{rel} } // ['????', '????'] };
            my $f = $fork{ $it->{id} } // { size => 0, blocks => 0, ext => [] };
            my $rf = $rfork{ $it->{id} } // { size => 0, blocks => 0, ext => [] };
            my $d = pack('nnNN NNNNN', 2, 2, 0, $it->{id}, $now, $now, $now, $now, 0) . $perm->(0x81A4)
                  . $ty . $cr . pack('nNn', ($invisible{ $it->{rel} } ? 0x4000 : 0) | ($pad{ $it->{rel} } ? 0x0800 : 0), 0, 0) . ("\0" x 16) . pack('NN', 0, 0)
                  . $forkRec->($f->{size}, $f->{blocks}, [ @{ $f->{ext} }[0 .. 7] ]) . $forkRec->($rf->{size}, $rf->{blocks}, [ @{ $rf->{ext} }[0 .. 7] ]);
            push @recs, [ $key->($pid, $it->{name}), $d ];
            push @recs, $thread->($it->{id}, $pid, $it->{name}, 4);
        }
    }
    @recs = sort {
        my ($ap) = unpack('x2N', $a->[0]); my ($bp) = unpack('x2N', $b->[0]);
        $ap <=> $bp or fold_name(substr($a->[0], 8)) cmp fold_name(substr($b->[0], 8))   # parent, then folded name
    } @recs;
    return \@recs;
}

# first pass with no extents to size the catalog, then real allocation
my ($tmpNodes) = build_tree(catalog_records(), 516, 6);
my $catNodes = @$tmpNodes + 8 + 2 * scalar(grep { !$_->{isDir} } @items) / 8;
$catNodes = int($catNodes) + 4;
my $extNodes = 1;
if ($frag) {                                     # estimate overflow records: extents beyond the 8th, 8 per record
    my $recs = 0;
    for my $it (grep { !$_->{isDir} } @items) {
        for my $d ($it->{data}, $it->{rsrc}) {
            next unless defined $d;
            my $n = int((length($d) + $BS - 1) / $BS); my $e = $n ? int(($n + $frag - 1) / $frag) : 0;
            $recs += int(($e - 8 + 7) / 8) if $e > 8;
        }
    }
    $extNodes = 1 + ($recs ? 1 + int($recs / 40) + ($recs > 40 ? 1 : 0) : 0);
}
my $catStart; { my $c = $cursor; $extStart = $c; $c += int($extNodes * $NODE / $BS); $catStart = $c; $c += int($catNodes * $NODE / $BS); $cursor = $c; }
my $dataStart = $cursor;
my $blk = $dataStart;

my $alloc = sub {                                 # allocate one fork; extents beyond the 8th go to the overflow tree
    my ($id, $data, $forkType) = @_;
    my $len = length $data; my $n = $len ? int(($len + $BS - 1) / $BS) : 0;
    my @ext; my $left = $n;
    while ($left > 0) {
        my $chunk = ($frag && $left > $frag) ? $frag : $left;
        push @ext, [ $blk, $chunk ]; $blk += $chunk + ($frag ? 1 : 0); $left -= $chunk;
    }
    if (@ext > 8) {
        my $start = 0; $start += $_->[1] for @ext[0 .. 7];
        my @rest = @ext[8 .. $#ext];
        while (@rest) { my @grp = splice(@rest, 0, 8); push @overflow, [ $id, $start, \@grp, $forkType ]; $start += $_->[1] for @grp; }
    }
    return { size => $len, blocks => $n, ext => \@ext };
};
for my $it (grep { !$_->{isDir} } @items) {
    $fork{ $it->{id} } = $alloc->($it->{id}, $it->{data}, 0x00);
    $rfork{ $it->{id} } = $alloc->($it->{id}, $it->{rsrc}, 0xFF) if defined $it->{rsrc} && length $it->{rsrc};
}
die "volume too small (need ", $blk + 1, " blocks of $totalBlocks)\n" if $blk + 1 > $totalBlocks;

# ---------- trees ----------
my ($catTree, $catTotal) = build_tree(catalog_records(), 516, 6, $catNodes);
die "catalog grew beyond its reserved $catNodes nodes (needs $catTotal)\n" if $catTotal > $catNodes;
my @ovRecs = map { my ($id, $sb, $ex, $ft) = @$_; my $d = ''; for my $i (0 .. 7) { $d .= $ex->[$i] ? pack('NN', @{ $ex->[$i] }) : pack('NN', 0, 0) };
                   [ pack('nCCNN', 10, $ft, 0, $id, $sb), $d ] } sort { $a->[0] <=> $b->[0] or $a->[3] <=> $b->[3] or $a->[1] <=> $b->[1] } @overflow;
my ($extTree, $extTotal) = build_tree(\@ovRecs, 10, 2, $extNodes);
die "extents tree outgrew its node\n" if $extTotal > $extNodes;

# ---------- assemble the image ----------
my $img = "\0" x $totalBytes;
sub put { my ($off, $s) = @_; substr($img, $off, length $s) = $s }
for my $i (0 .. $#$catTree) { put(($catStart * $BS) + $i * $NODE, $catTree->[$i]) }
for my $i (0 .. $#$extTree) { put(($extStart * $BS) + $i * $NODE, $extTree->[$i]) }
for my $it (grep { !$_->{isDir} } @items) {
    my $f = $fork{ $it->{id} }; my $pos = 0;
    for my $e (@{ $f->{ext} }) { my $len = $e->[1] * $BS; my $piece = substr($it->{data}, $pos, $len); put($e->[0] * $BS, $piece); $pos += $len; }
    if (my $rf = $rfork{ $it->{id} }) {
        $pos = 0;
        for my $e (@{ $rf->{ext} }) { my $len = $e->[1] * $BS; put($e->[0] * $BS, substr($it->{rsrc}, $pos, $len)); $pos += $len; }
    }
}
# allocation bitmap
my @bits = (0) x ($bitmapBlocks * $BS * 8);
$bits[$_] = 1 for 0 .. ($dataStart - 1), ($totalBlocks - 1);
for my $f (values %fork, values %rfork) { for my $e (@{ $f->{ext} }) { $bits[$_] = 1 for $e->[0] .. ($e->[0] + $e->[1] - 1); } }
my $used = scalar grep { $_ } @bits[0 .. $totalBlocks - 1];
put($allocStart * $BS, pack('B*', join('', @bits)));
# volume header
sub forkBlob { my ($size, $blocks, @ext) = @_; my $e = ''; for my $i (0 .. 7) { $e .= $ext[$i] ? pack('NN', @{ $ext[$i] }) : pack('NN', 0, 0) }; pack('Q>NN', $size, 0, $blocks) . $e }
my $vh;
$vh = pack('nn N N N N N N N N N N N N N N N N N', 0x482B, 4, 0x100, 0x31302E30, 0, $now, $now, 0, $now,
           $fileCount, $folderCount, $BS, $totalBlocks, $totalBlocks - $used, $blk, $BS * 4, $BS * 4, $next, 1)
    . pack('N N', 0, 1)                           # encodingsBitmap: MacRoman
    . pack('N8', $bless ? $cnid{$bless} : 0, 0, 0, 0, 0, 0, 0, 0)
    . forkBlob($bitmapBlocks * $BS, $bitmapBlocks, [ $allocStart, $bitmapBlocks ])
    . forkBlob($extNodes * $NODE, int($extNodes * $NODE / $BS), [ $extStart, int($extNodes * $NODE / $BS) ])
    . forkBlob($catNodes * $NODE, int($catNodes * $NODE / $BS), [ $catStart, int($catNodes * $NODE / $BS) ])
    . forkBlob(0, 0) . forkBlob(0, 0);
$vh .= "\0" x (512 - length $vh);
put(1024, $vh);
put($totalBytes - 1024, $vh);
open my $o, '>:raw', $outFile or die; print $o $img; close $o;
printf "wrote %s: %d files, %d folders, %d blocks used of %d\n", $outFile, $fileCount, $folderCount, $used, $totalBlocks;
