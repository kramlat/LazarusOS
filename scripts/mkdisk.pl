#!/usr/bin/perl
# Builds the LazarusOS disk image: a GPT disk with
#   1. an EFI System Partition (FAT) holding only the loaders, \EFI\BOOT\BOOTX64.EFI, BOOTAA64.EFI, ...: whichever matches the
#      machine's firmware runs
#   2. the Volume partition, HFS+ (Mac OS Extended), holding the OS: a blessed "System Folder" with the fat kernel
#      (the "System" file: its data fork is "Lazarus Kernel", every CPU's kernel in one file, see scripts/mkfat.pl) and the "Toolbox ROM", plus anything
#      under resources/volume/.
# Usage: mkdisk.pl KERNEL.fat TOOLBOX.rom OUT.img [e:BOOTX64.EFI:LOADER ...] [FORK.rsrc ...]
# Needs: sfdisk, mkfs.fat, mtools (mmd, mcopy), dd, and scripts/mkhfsplus.pl. No root required.
use strict; use warnings;
use File::Temp qw(tempdir); use File::Path qw(make_path); use File::Copy qw(copy);
my ($kernel, $rom, $out, @forks) = @ARGV; die "usage: mkdisk.pl KERNEL.fat ROM OUT [e:NAME:LOADER ...] [FORK.rsrc ...]\n" unless defined $out;
# "e:NAME:FILE" puts FILE on the EFI System Partition as \EFI\BOOT\NAME
my @loaders = map { [ (split /:/, $_, 3)[1, 2] ] } grep { /^e:/ } @forks;
@forks = grep { !/^e:/ } @forks;
die "no loader given (e:BOOTX64.EFI:FILE)\n" unless @loaders;
my $ESP_SECTORS = 32768;      # 16 MiB
my $VOL_MB      = $ENV{VOLUME_MB} || 96;
my $VOL_SECTORS = $VOL_MB * 2048;
my $ESP_START = 2048; my $VOL_START = $ESP_START + $ESP_SECTORS;
my $TOTAL = $VOL_START + $VOL_SECTORS + 2048;
sub run { my $c = shift; system($c) == 0 or die "failed: $c\n" }
my $t = tempdir(CLEANUP => 1);

# the HFS+ volume
make_path("$t/vol/System Folder");
# The System file is the merger of the System resource file and the kernel: the fat kernel is its data fork, the resources its resource fork.
copy($kernel, "$t/vol/System Folder/System") or die "kernel: $!";
copy($rom, "$t/vol/System Folder/Toolbox ROM") or die "rom: $!";
# Shared libraries: "x:NAME:FRAGMENT.pef:NAME.cfrg" puts an LO64 fragment in System Folder:Extensions as NAME ('shlb' / 'appr'):
# the PEF is its data fork, a 'cfrg' resource (ID 0) built from the .cfrg body is its resource fork.
my @typeArgs; my @padArgs;
for my $x (grep { /^x:/ } @forks) {
    my (undef, $nm, $pef, $cfrg) = split /:/, $x, 4;
    make_path("$t/vol/System Folder/Extensions");
    copy($pef, "$t/vol/System Folder/Extensions/$nm") or die "$pef: $!";
    run("perl scripts/mkrsrc.pl '$t/vol/System Folder/Extensions/$nm.rsrc' -r 'cfrg:0:$nm:$cfrg' >/dev/null");
    push @typeArgs, "-t 'System Folder/Extensions/$nm=shlb/appr'";
}
# Extensions that are not fragments: "i:NAME:TYPE/CREATOR:RSRC" puts a file with an empty data fork and the given resource
# fork (its BNDL/FREF and icons, see mkbundle.pl) in System Folder:Extensions - an INIT, say.
for my $x (grep { /^i:/ } @forks) {
    my (undef, $nm, $tc, $rsrc) = split /:/, $x, 4;
    make_path("$t/vol/System Folder/Extensions");
    open my $e, '>', "$t/vol/System Folder/Extensions/$nm" or die; close $e;
    copy($rsrc, "$t/vol/System Folder/Extensions/$nm.rsrc") or die "$rsrc: $!";
    push @typeArgs, "-t 'System Folder/Extensions/$nm=$tc'";
}
# Appearance files: "a:SUBFOLDER/NAME:TYPE/CREATOR:RSRC" puts a file with an empty data fork and the given resource fork in
# System Folder:Appearance:SUBFOLDER - a theme file ('pltn'/'tthm') in "Theme Files", say.
for my $x (grep { /^a:/ } @forks) {
    my (undef, $path, $tc, $rsrc) = split /:/, $x, 4;
    my ($sub) = $path =~ m{^(.*)/}; 
    make_path("$t/vol/System Folder/Appearance/$sub");
    open my $e, '>', "$t/vol/System Folder/Appearance/$path" or die; close $e;
    copy($rsrc, "$t/vol/System Folder/Appearance/$path.rsrc") or die "$rsrc: $!";
    push @typeArgs, "-t 'System Folder/Appearance/$path=$tc'";
}
# Programs and documents: "p:PATH:TYPE/CREATOR:DATA:RSRC" (TYPE/CREATOR+stationery makes it a stationery pad) puts a file at PATH on the volume with the given data fork (empty when DATA is "-")
# and resource fork (empty when RSRC is "-") - an application in Applications, say. The system does not carry them inside the kernel.
for my $x (grep { /^p:/ } @forks) {
    my (undef, $path, $tc, $data, $rsrc) = split /:/, $x, 5;
    my $pad = $tc =~ s/\+stationery$//;
    push @padArgs, "-p '$path'" if $pad;
    my ($dir) = $path =~ m{^(.*)/}; make_path("$t/vol/$dir") if defined $dir;
    if ($data eq '-') { open my $e, '>', "$t/vol/$path" or die; close $e } else { copy($data, "$t/vol/$path") or die "$data: $!" }
    if ($rsrc eq '-') { open my $e, '>', "$t/vol/$path.rsrc" or die; close $e } else { copy($rsrc, "$t/vol/$path.rsrc") or die "$rsrc: $!" }   # "-": no resource fork
    push @typeArgs, "-t '$path=$tc'";
}
my @userHidden;
# Folders: "d:PATH" makes an empty folder at PATH on the volume.
make_path("$t/vol/$_") for map { (split /:/, $_, 2)[1] } grep { /^d:/ } @forks;
@forks = grep { !/^[xiapd]:/ } @forks;
# The Desktop Database: two hidden files at the volume root.
run("perl scripts/mkdesktopdb.pl $t/vol >/dev/null");
# Each user folder (Users:NAME, made by a "d:" entry) has the standard folders and a Preferences folder (the user's own settings), a Desktop Folder and a Trash (both invisible) and its own Desktop DB and Desktop DF.
my @hidden = ('Desktop DB', 'Desktop DF');
for my $u (grep { -d } glob("$t/vol/Users/*")) {
    my ($n) = $u =~ m{([^/]+)$};
    # root is the administrator: its Desktop Folder, Trash and Preferences are aliases (made at start-up) to the disk root's and the System Folder's
    my @own = ('Documents', 'Downloads', 'Pictures', 'Videos', 'Music');
    push @own, ('Preferences', 'Desktop Folder', 'Trash') unless $n eq 'root';
    make_path("$u/$_") for @own;
    copy("$t/vol/$_", "$u/$_") or die "$_: $!" for @hidden;
    push @typeArgs, "-t 'Users/$n/Desktop DB=BTFL/DMGR'", "-t 'Users/$n/Desktop DF=DTFL/DMGR'";
    push @userHidden, map { "-i 'Users/$n/$_'" } @hidden, ($n eq 'root' ? () : ('Desktop Folder', 'Trash'));
}
# The System file's resource fork is the System resource file (merged from the given forks); its data fork is the kernel (above).
if (@forks) {
    # sysv 0: u16 version (0x0760), Pascal build string, 'LZFT' (a fat LazarusOS System: its kernel file has a slice per CPU);
    # boot 2: u16 version, u16 flags, u32 boot screen colour, Pascal ROM name (the kernel is the System file's own data fork).
    open my $sv, '>:raw', "$t/sysv.bin" or die; print $sv pack('n C/a* a4', 0x0760, 'LazarusOS 0.1', 'LZFT'); close $sv;
    open my $bt, '>:raw', "$t/boot.bin" or die; print $bt pack('nnN C/a*', 2, 0, 0xFFFFFF, 'Toolbox ROM'); close $bt;
    push @forks, "r:sysv:0:System Version:$t/sysv.bin", "r:boot:1:Boot:$t/boot.bin";
    # arguments "r:TYPE:ID:NAME:FILE" add one resource; anything else is a fork to import
    run("perl scripts/mkrsrc.pl $t/vol/'System Folder'/System.rsrc " . join(' ', map { /^r:(.*)$/ ? "-r '$1'" : "-i $_" } @forks) . " >/dev/null");
}
push @typeArgs, "-t '$_=TEXT/ttxt'" for ('Read Me', 'About This Mac', 'Documents/Sample Document', 'Documents/Notes');
if (-d 'resources/volume') { run("cp -a resources/volume/. $t/vol/"); }
run("perl scripts/mkhfsplus.pl -s $VOL_MB -n 'LazarusOS Root' -b 'System Folder' "
  . "-t 'System Folder/Toolbox ROM=tbxi/chrp' -t 'System Folder/System=zsys/MACS' " . join(' ', @typeArgs) . ' ' . join(' ', @padArgs) . " -t 'Desktop DB=BTFL/DMGR' -t 'Desktop DF=DTFL/DMGR' -i 'Desktop DB' -i 'Desktop DF' " . join(' ', @userHidden) . " $t/vol $t/vol.img >/dev/null");

# the EFI System Partition
run("truncate -s 16M $t/esp.img");
run("mkfs.fat -F 16 -n LAZARUSEFI $t/esp.img >/dev/null");
run("mmd -i $t/esp.img ::/EFI ::/EFI/BOOT");
run("mcopy -i $t/esp.img '$_->[1]' ::/EFI/BOOT/$_->[0]") for @loaders;

# the GPT disk
run("truncate -s " . ($TOTAL * 512) . " $out");
open my $sf, '|-', "sfdisk --quiet $out" or die;
print $sf "label: gpt\nfirst-lba: 2048\n";
print $sf "start=$ESP_START, size=$ESP_SECTORS, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name=\"EFI\"\n";
print $sf "start=$VOL_START, size=$VOL_SECTORS, type=48465300-0000-11AA-AA11-00306543ECAC, name=\"LazarusOS Root\"\n";
close $sf or die "sfdisk failed\n";
run("dd if=$t/esp.img of=$out bs=512 seek=$ESP_START conv=notrunc status=none");
run("dd if=$t/vol.img of=$out bs=512 seek=$VOL_START conv=notrunc status=none");
printf "disk image %s: EFI %d MiB FAT + LazarusOS Root %d MiB HFS+\n", $out, $ESP_SECTORS / 2048, $VOL_MB;
