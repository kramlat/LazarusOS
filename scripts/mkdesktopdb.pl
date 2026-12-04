#!/usr/bin/perl
# Writes the two hidden files at the root of a volume that make up the Desktop Database:
#   "Desktop DB"  type BTFL, creator DMGR - a B-tree (512-byte nodes) indexing files by creator/type
#   "Desktop DF"  type DTFL, creator DMGR - the data the B-tree points into: icon families and comments
# Both are created empty; the Finder fills them in as it learns about applications and documents.
#   mkdesktopdb.pl OUTDIR
use strict; use warnings;
my $dir = shift or die "usage: mkdesktopdb.pl OUTDIR\n";
my $NODE = 512;

# --- Desktop DB: a B-tree with only its header node ---
# node descriptor (14): fLink, bLink, kind (1 = header), height, numRecords, reserved
# header record (106): depth, root, records, firstLeaf, lastLeaf, nodeSize, maxKeyLength, nodes, freeNodes, 76 reserved
# user data record (128), map record (nodes in use: bit 0 = this node), and the 4 record offsets at the end
my $hdr = pack('NNCCnn', 0, 0, 1, 0, 3, 0)
        . pack('nNNNNnnNN', 0, 0, 0, 0, 0, $NODE, 37, 1, 0) . ("\0" x 76)
        . pack('a128', "LazarusOS Desktop Database")
        . pack('B*', '1' . '0' x 2047);
my $maplen = $NODE - 14 - 106 - 128 - 8;
$hdr = substr($hdr, 0, 14 + 106 + 128 + $maplen);
$hdr .= pack('n4', 14 + 106 + 128 + $maplen, 14 + 106 + 128, 14 + 106, 14);
die "bad node size ", length($hdr) unless length($hdr) == $NODE;
open my $a, '>:raw', "$dir/Desktop DB" or die; print $a $hdr; close $a;

# --- Desktop DF: header block, then (later) icon families and comments, appended ---
#   0  'DFIL'   4  version (1)   6  flags   8  entry count   12  offset of the first entry (512)
#   16 offset where the next entry goes (512)    20..511 reserved
my $df = pack('a4nnNNN', 'DFIL', 1, 0, 0, 512, 512); $df .= "\0" x (512 - length $df);
open my $b, '>:raw', "$dir/Desktop DF" or die; print $b $df; close $b;
print "wrote Desktop DB and Desktop DF in $dir\n";
