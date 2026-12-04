#!/usr/bin/perl
# elf2pef.pl - turns a linked x86-64 ELF shared object into an 'LO64' PEF fragment (container 'Joy!' 'peff')
# and a matching 'cfrg' resource body. A stopgap until the system builds its own fragments.
#
#   elf2pef.pl [--import-lib NAME] [--import SYMBOL=LIB]... [--name FRAG] [--cfrg OUT.cfrg] IN.so OUT.pef
#
# The object must be linked  -shared -nostdlib -fPIC -fno-plt  with  -z noseparate-code -z norelro -Bsymbolic,
# so it has no relocations but RELATIVE, 64-bit absolute (R_X86_64_64) and GLOB_DAT/JUMP_SLOT ones.
# x86-64 position-independent code addresses its data relative to the instruction pointer, so the text and
# data segments cannot move apart: the whole loaded image becomes ONE PEF section (section 0, code), and
# every address inside it is relocated against that section (RelocBySectC). Undefined symbols become
# imports, all from --import-lib (default InterfaceLib) unless --import says otherwise; the dynamic
# symbols that are defined become exports. A relocation word is 8 bytes (the LO64 variant of PEF).
use strict; use warnings;

my ($defLib, $name, $cfrgOut) = ('InterfaceLib', undef, undef); my %symLib; my @args;
while (@ARGV) {
    my $a = shift;
    if    ($a eq '--import-lib') { $defLib = shift }
    elsif ($a eq '--import')     { my ($s, $l) = split /=/, shift, 2; $symLib{$s} = $l }
    elsif ($a eq '--name')       { $name = shift }
    elsif ($a eq '--cfrg')       { $cfrgOut = shift }
    else { push @args, $a }
}
my ($in, $out) = @args; die "usage: elf2pef.pl [options] IN.so OUT.pef\n" unless defined $out;
open my $fh, '<:raw', $in or die "$in: $!"; local $/; my $elf = <$fh>; close $fh;
die "not an ELF64 little-endian x86-64 object\n" unless substr($elf, 0, 4) eq "\x7fELF" && ord(substr($elf, 4, 1)) == 2 && ord(substr($elf, 5, 1)) == 1;
my ($etype, $emach) = unpack('vv', substr($elf, 16, 4)); die "not a shared object\n" unless $etype == 3 && $emach == 62;
my ($phoff, $shoff) = unpack('QQ', substr($elf, 32, 16)); my ($phentsize, $phnum, $shentsize, $shnum, $shstrndx) = unpack('vvvvv', substr($elf, 54, 10));

# ---- the loaded image: every PT_LOAD flattened at its virtual address
my ($imgSize, $fileEnd, @loads) = (0, 0);
for my $i (0 .. $phnum - 1) {
    my ($type, $flags, $off, $vaddr, $paddr, $filesz, $memsz) = unpack('VVQQQQQ', substr($elf, $phoff + $i * $phentsize, 56));
    next unless $type == 1; push @loads, [$vaddr, $off, $filesz, $memsz];
    $imgSize = $vaddr + $memsz if $vaddr + $memsz > $imgSize; $fileEnd = $vaddr + $filesz if $vaddr + $filesz > $fileEnd;
}
die "no loadable segments\n" unless @loads;
my $image = "\0" x $fileEnd; substr($image, $_->[0], $_->[2]) = substr($elf, $_->[1], $_->[2]) for @loads;
$imgSize = ($imgSize + 15) & ~15;

# ---- sections: find .dynsym, .dynstr, .rela.dyn, .rela.plt
my @sec;
for my $i (0 .. $shnum - 1) {
    my ($nm, $type, $flags, $addr, $off, $size, $link, $info, $align, $entsize) = unpack('VVQQQQVVQQ', substr($elf, $shoff + $i * $shentsize, 64));
    push @sec, { name => $nm, type => $type, addr => $addr, off => $off, size => $size, link => $link, entsize => $entsize };
}
my $shstr = $sec[$shstrndx]; my $shstrData = substr($elf, $shstr->{off}, $shstr->{size});
for my $s (@sec) { $s->{n} = unpack('Z*', substr($shstrData, $s->{name})) }
my ($dynsym) = grep { $_->{n} eq '.dynsym' } @sec; my ($dynstr) = grep { $_->{n} eq '.dynstr' } @sec;
my @syms;                                                  # [name, value, size, info, shndx]
if ($dynsym && $dynstr) {
    my $ss = substr($elf, $dynstr->{off}, $dynstr->{size});
    for my $i (0 .. $dynsym->{size} / 24 - 1) {
        my ($n, $info, $other, $shndx, $value, $size) = unpack('VCCvQQ', substr($elf, $dynsym->{off} + $i * 24, 24));
        push @syms, { name => unpack('Z*', substr($ss, $n)), value => $value, info => $info, shndx => $shndx };
    }
}

# ---- relocations: word offset => { kind => 'sect' | 'import', index/symbol }
my (%rel, %impIndex, @imports);
sub import_of { my $s = shift; unless (exists $impIndex{$s}) { $impIndex{$s} = scalar @imports; push @imports, $s } return $impIndex{$s} }
for my $rs (grep { $_->{type} == 4 } @sec) {               # SHT_RELA
    for my $i (0 .. $rs->{size} / 24 - 1) {
        my ($off, $info, $addend) = unpack('QQq', substr($elf, $rs->{off} + $i * 24, 24));
        my ($type, $sym) = ($info & 0xFFFFFFFF, $info >> 32);
        my $S = $syms[$sym];
        die sprintf("unsupported relocation type %d at 0x%x\n", $type, $off) unless $type == 8 || $type == 1 || $type == 6 || $type == 7;
        my $defined = ($type != 8 && $S && $S->{shndx} != 0);
        if ($type == 8 || $defined) {                       # an address inside the image
            my $t = $type == 8 ? $addend : $S->{value} + ($type == 1 ? $addend : 0);
            substr($image, $off, 8) = pack('Q<', $t); $rel{$off} = { kind => 'sect' };
        } else {                                            # an imported symbol (+ addend for R_X86_64_64)
            die "relocation against the null symbol\n" unless $S && $S->{name} ne '';
            substr($image, $off, 8) = pack('q<', $type == 1 ? $addend : 0);
            $rel{$off} = { kind => 'import', sym => $S->{name} };
            import_of($S->{name});
        }
    }
}
die "image too large for a 32-bit offset\n" if $imgSize > 0x7FFFFFFF;

# ---- the imports, grouped by library
my %libOf = map { $_ => ($symLib{$_} // $defLib) } @imports;
my @libs; my %seen; for my $s (@imports) { my $l = $libOf{$s}; unless ($seen{$l}++) { push @libs, $l } }
my @order; my %newIndex;                                    # symbols ordered by library; old index -> new index
for my $l (@libs) { for my $s (@imports) { next unless $libOf{$s} eq $l; $newIndex{$s} = scalar @order; push @order, $s } }

# ---- the relocation instructions (16-bit chunks), in offset order
my @ins; my $pos = 0; my @offs = sort { $a <=> $b } keys %rel;
sub emit_pos { my $to = shift; return if $to == $pos;
    if ($to > $pos && $to - $pos <= 4096) { push @ins, 0x8000 | ($to - $pos - 1) }      # IncrPosition
    else { push @ins, 0xA000 | (($to >> 16) & 0x3FF), $to & 0xFFFF }                    # SetPosition
    $pos = $to }
for (my $i = 0; $i < @offs; ) {
    my $o = $offs[$i]; emit_pos($o);
    if ($rel{$o}{kind} eq 'sect') {
        my $run = 1; $run++ while $i + $run < @offs && $offs[$i + $run] == $o + 8 * $run && $rel{$offs[$i + $run]}{kind} eq 'sect' && $run < 512;
        push @ins, 0x4000 | (0x0 << 9) | ($run - 1);                                      # RelocBySectC run
        $pos += 8 * $run; $i += $run;
    } else {
        my $idx = $newIndex{$rel{$o}{sym}};
        if ($idx < 512) { push @ins, 0x6000 | (0x0 << 9) | $idx }                          # SmByImport
        else { push @ins, 0xA400 | (($idx >> 16) & 0x3FF), $idx & 0xFFFF }                  # LgByImport
        $pos += 8; $i++;
    }
}
my $relBytes = join '', map { pack('n', $_) } @ins;

# ---- the loader section
my $strings = ''; my %nameAt;
sub add_str { my $s = shift; $nameAt{$s} //= do { my $o = length $strings; $strings .= "$s\0"; $o }; $nameAt{$s} }
my @libEntries; my $first = 0;
for my $l (@libs) { my $n = grep { $libOf{$_} eq $l } @order; push @libEntries, pack('NNNNNCCn', add_str($l), 0, 0, $n, $first, 0, 0, 0); $first += $n }
my $impSyms = join '', map { my $cls = 0; pack('N', ($cls << 24) | add_str($_)) } @order;
my @exports = sort { $a->{name} cmp $b->{name} } grep { $_->{shndx} != 0 && ($_->{info} >> 4) == 1 && $_->{name} ne '' } @syms;   # global defined
my %exName; for my $e (@exports) { $exName{$e->{name}} = length $strings; $strings .= $e->{name} }                              # export names: length-delimited
my $power = 0;
my $libOff = 56; my $impOff = $libOff + 24 * @libs; my $relHdrOff = $impOff + length $impSyms; my $relInsOff = $relHdrOff + 12;
my $stringsOff = $relInsOff + length $relBytes;
my $hashOff = $stringsOff + length $strings; $hashOff += (4 - $hashOff % 4) % 4;
my $loader = pack('N6', 0, 0, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0) . pack('N4', scalar @libs, scalar @order, 1, $relInsOff) . pack('N4', $stringsOff, $hashOff, $power, scalar @exports);
$loader .= join('', @libEntries) . $impSyms . pack('nnNN', 0, 0, scalar @ins, 0) . $relBytes . $strings;
$loader .= "\0" x ($hashOff - length $loader);
$loader .= pack('N', (scalar(@exports) << 18) | 0) . join('', map { pack('N', length($_->{name}) << 16) } @exports)
         . join('', map { my $cls = (($_->{info} & 0xF) == 2) ? 0 : 1; pack('NNn', ($cls << 24) | $exName{$_->{name}}, $_->{value}, 0) } @exports);

# ---- the container
my $secOff = 40 + 2 * 28;
my $hdr = 'Joy!peff' . 'LO64' . pack('N', 1) . pack('N4', 0, 0, 0, 0) . pack('nnN', 2, 1, 0);
my $s0 = pack('NNNNNN', 0xFFFFFFFF, 0, $imgSize, length $image, length $image, $secOff) . pack('CCCC', 0, 4, 4, 0);
my $s1 = pack('NNNNNN', 0xFFFFFFFF, 0, length $loader, length $loader, length $loader, $secOff + length $image) . pack('CCCC', 4, 4, 2, 0);
open my $o, '>:raw', $out or die "$out: $!"; print $o $hdr, $s0, $s1, $image, $loader; close $o;
printf STDERR "%s: image %d bytes, %d relocated words, %d imports from %s, %d exports\n", $out, $imgSize, scalar @offs, scalar @order, join(',', @libs), scalar @exports;

# ---- the 'cfrg' resource body: one 'LO64' library member covering the whole data fork
if ($cfrgOut) {
    my $fname = $name // do { (my $b = $out) =~ s{.*/}{}; $b =~ s/\.[^.]*$//; $b };
    my $nl = length $fname; my $msize = (42 + 1 + $nl + 3) & ~3;
    my $member = pack('N', 0x4C4F3634) . pack('nCC', 0, 0, 1) . pack('NN', 0, 0)      # architecture, reserved, update level, versions
               . pack('Nn', 0, 0) . pack('CC', 0, 1)                                          # usage union, usage (library), where (data fork)
               . pack('NN', 0, 0) . pack('Nn', 0, 0) . pack('nn', 0, $msize)                    # offset, length (0: to the end), where union, extension count, member size
               . pack('C', $nl) . $fname;
    $member .= "\0" x ($msize - length $member);
    my $cfrg = pack('N7', 0, 0, 1, 0, 0, 0, 0) . pack('n', 1) . $member;
    open my $c, '>:raw', $cfrgOut or die; print $c $cfrg; close $c;
}
