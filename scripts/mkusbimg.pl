#!/usr/bin/perl
# Writes a blank HFS volume image for testing removable media (USB eject): the same layout HFS_FormatVolume writes.
# Usage: mkusbimg.pl OUT.img [SIZE_MB] [VOLUME NAME]     Attach it to QEMU as a USB stick:
#   -device qemu-xhci -drive if=none,id=usb0,format=raw,file=OUT.img -device usb-storage,drive=usb0
use strict; use warnings;
my ($out, $mb, $name) = @ARGV; die "usage: mkusbimg.pl OUT.img [MB] [NAME]\n" unless defined $out;
$mb ||= 8; $name ||= 'USB Stick'; $name = substr($name, 0, 27);
my $size = $mb * 1024 * 1024;
my $al = 512; my $blocks = int($size / $al);
while ($blocks > 65535 && $al < 4096) { $al *= 2; $blocks = int($size / $al); }
my $alBlSt = 16; my $numAl = $blocks - $alBlSt; my $vbmSt = 3; my $vbmBlocks = int(($numAl + 4095) / 4096);
my $img = "\0" x $size;
sub put { my ($off, $data) = @_; substr($img, $off, length $data) = $data; }
my $mdb = "\0" x 512;
substr($mdb, 0, 2) = pack('n', 0x4244);
substr($mdb, 16, 2) = pack('n', $vbmSt);
substr($mdb, 20, 2) = pack('n', $numAl);
substr($mdb, 22, 4) = pack('N', $al);
substr($mdb, 26, 4) = pack('N', 4096);
substr($mdb, 30, 2) = pack('n', $alBlSt);
substr($mdb, 32, 4) = pack('N', 16);
substr($mdb, 36, 2) = pack('n', $numAl - 13);
substr($mdb, 38, 1 + length $name) = chr(length $name) . $name;
substr($mdb, 126, 4) = pack('N', 3 * $al);  substr($mdb, 130, 4) = pack('nn', 10, 3);
substr($mdb, 142, 4) = pack('N', 10 * $al); substr($mdb, 146, 4) = pack('nn', 0, 10);
put(2 * 512, $mdb);
my $vbm = "\xFF\xF8"; put($vbmSt * 512, $vbm);
sub header { my ($nodeSize, $total) = @_;
    my $n = pack('NNCCnn', 0, 0, 1, 1, 3, 0);
    $n .= pack('nNNNNnnNN', 0, 0, 0, 0, 0, $nodeSize, 0, $total, $total);
    return $n; }
put($alBlSt * $al * 1 * (512 / 512) , header(1024, 20));                 # catalog header node (allocation block 0)
put(($alBlSt + 10) * $al, header(512, 6));                                # extents header node (allocation block 10)
open my $f, '>', $out or die "$out: $!"; binmode $f; print $f $img; close $f;
print "$out: $mb MiB blank HFS volume '$name'\n";
