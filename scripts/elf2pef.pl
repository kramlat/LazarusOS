#!/usr/bin/perl
# elf2pef.pl - turns a linked x86-64 ELF shared object into an 'LO64' PEF fragment (container 'Joy!' 'peff')
# and a matching 'cfrg' resource body. A stopgap until the system builds its own fragments.
#
#   elf2pef.pl [--import-lib NAME] [--import SYMBOL=LIB]... [--name FRAG] [--cfrg OUT.cfrg] IN.so OUT.pef
#
# The object must be linked  -shared -nostdlib -fPIC -fno-plt  with  -z separate-code -z max-page-size=4096 -z norelro
# -Bsymbolic, so it has no relocations but RELATIVE, 64-bit absolute (R_X86_64_64) and GLOB_DAT/JUMP_SLOT ones, and
# every loadable segment (code, constants, data) starts on its own page. x86-64 position-independent code addresses
# its data relative to the instruction pointer, so the segments cannot move apart: each becomes a PEF section whose
# defaultAddress is its link-time address, and the loader places them in one contiguous block (see CFM.c), giving each
# its own page protection. Words that hold addresses inside the image are relocated by the block's base (RelocBySectC).
# Undefined symbols become imports, all from --import-lib (default InterfaceLib) unless --import says otherwise;
# the dynamic symbols that are defined become exports. A relocation word is 8 bytes (the LO64 variant of PEF).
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

# ---- the loadable segments: one PEF section each (code, constant data, data), at their link-time addresses
my @seg;                                                    # { vaddr, memsz, filesz, kind, data }
for my $i (0 .. $phnum - 1) {
    my ($type, $flags, $off, $vaddr, $paddr, $filesz, $memsz) = unpack('VVQQQQQ', substr($elf, $phoff + $i * $phentsize, 56));
    next unless $type == 1;
    my $kind = ($flags & 1) ? 0 : (($flags & 2) ? 1 : 3);   # executable -> code, writable -> data, else constant
    push @seg, { vaddr => $vaddr, memsz => $memsz, filesz => $filesz, kind => $kind, data => substr($elf, $off, $filesz) };
}
die "no loadable segments\n" unless @seg;
for my $i (1 .. $#seg) {                                    # protection works in pages: no two segments may share one
    my ($p, $q) = @seg[$i - 1, $i];
    die sprintf("segments %d and %d share a page; link with -z separate-code -z max-page-size=4096\n", $i - 1, $i)
        if (($p->{vaddr} + $p->{memsz} - 1) >> 12) >= ($q->{vaddr} >> 12);
}
sub seg_of { my $v = shift; for my $i (0 .. $#seg) { return $i if $v >= $seg[$i]{vaddr} && $v < $seg[$i]{vaddr} + $seg[$i]{memsz} } return -1 }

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

# ---- relocations: word address => { kind => 'sect' | 'import', sym }
my (%rel, %impIndex, @imports);
sub import_of { my $s = shift; unless (exists $impIndex{$s}) { $impIndex{$s} = scalar @imports; push @imports, $s } return $impIndex{$s} }
sub patch { my ($addr, $bytes) = @_; my $i = seg_of($addr); die sprintf("relocation at 0x%x is outside every segment\n", $addr) if $i < 0;
            my $o = $addr - $seg[$i]{vaddr}; die "relocation in .bss\n" if $o + 8 > length $seg[$i]{data}; substr($seg[$i]{data}, $o, 8) = $bytes }
for my $rs (grep { $_->{type} == 4 } @sec) {               # SHT_RELA
    for my $i (0 .. $rs->{size} / 24 - 1) {
        my ($off, $info, $addend) = unpack('QQq', substr($elf, $rs->{off} + $i * 24, 24));
        my ($type, $sym) = ($info & 0xFFFFFFFF, $info >> 32);
        my $S = $syms[$sym];
        die sprintf("unsupported relocation type %d at 0x%x\n", $type, $off) unless $type == 8 || $type == 1 || $type == 6 || $type == 7;
        my $defined = ($type != 8 && $S && $S->{shndx} != 0);
        if ($type == 8 || $defined) {                       # an address inside the image: link-time address + the load bias
            my $t = $type == 8 ? $addend : $S->{value} + ($type == 1 ? $addend : 0);
            patch($off, pack('Q<', $t)); $rel{$off} = { kind => 'sect' };
        } else {                                            # an imported symbol (+ addend for R_X86_64_64)
            die "relocation against the null symbol\n" unless $S && $S->{name} ne '';
            patch($off, pack('q<', $type == 1 ? $addend : 0));
            $rel{$off} = { kind => 'import', sym => $S->{name} };
            import_of($S->{name});
        }
    }
}

# ---- the imports, grouped by library
my %libOf = map { $_ => ($symLib{$_} // $defLib) } @imports;
my @libs; my %seen; for my $s (@imports) { my $l = $libOf{$s}; unless ($seen{$l}++) { push @libs, $l } }
my @order; my %newIndex;                                    # symbols ordered by library; old index -> new index
for my $l (@libs) { for my $s (@imports) { next unless $libOf{$s} eq $l; $newIndex{$s} = scalar @order; push @order, $s } }

# ---- the relocation instructions (16-bit chunks), one stream per section, offsets within the section
my (@relHdr, @allIns);                                       # a header per section that has relocations
for my $si (0 .. $#seg) {
    my @offs = sort { $a <=> $b } grep { seg_of($_) == $si } keys %rel; next unless @offs;
    my @ins; my $pos = 0;
    my $emit_pos = sub { my $to = shift; return if $to == $pos;
        if ($to > $pos && $to - $pos <= 4096) { push @ins, 0x8000 | ($to - $pos - 1) }       # IncrPosition
        else { push @ins, 0xA000 | (($to >> 16) & 0x3FF), $to & 0xFFFF }                     # SetPosition
        $pos = $to };
    for (my $i = 0; $i < @offs; ) {
        my $o = $offs[$i] - $seg[$si]{vaddr}; $emit_pos->($o);
        if ($rel{$offs[$i]}{kind} eq 'sect') {
            my $run = 1; $run++ while $i + $run < @offs && $offs[$i + $run] == $offs[$i] + 8 * $run && $rel{$offs[$i + $run]}{kind} eq 'sect' && $run < 512;
            push @ins, 0x4000 | (0x0 << 9) | ($run - 1);                                      # RelocBySectC run
            $pos += 8 * $run; $i += $run;
        } else {
            my $idx = $newIndex{$rel{$offs[$i]}{sym}};
            if ($idx < 512) { push @ins, 0x6000 | (0x0 << 9) | $idx }                          # SmByImport
            else { push @ins, 0xA400 | (($idx >> 16) & 0x3FF), $idx & 0xFFFF }                  # LgByImport
            $pos += 8; $i++;
        }
    }
    push @relHdr, [$si, scalar @ins, scalar @allIns * 2];   # section, chunk count, byte offset of its first instruction
    push @allIns, @ins;
}
my $relBytes = join '', map { pack('n', $_) } @allIns;

# ---- the loader section
my $strings = ''; my %nameAt;
sub add_str { my $s = shift; $nameAt{$s} //= do { my $o = length $strings; $strings .= "$s\0"; $o }; $nameAt{$s} }
my @libEntries; my $first = 0;
for my $l (@libs) { my $n = grep { $libOf{$_} eq $l } @order; push @libEntries, pack('NNNNNCCn', add_str($l), 0, 0, $n, $first, 0, 0, 0); $first += $n }
my $impSyms = join '', map { my $cls = 0; pack('N', ($cls << 24) | add_str($_)) } @order;
my @exports = sort { $a->{name} cmp $b->{name} } grep { $_->{shndx} != 0 && ($_->{info} >> 4) == 1 && $_->{name} ne '' && seg_of($_->{value}) >= 0 } @syms;   # global defined
my %exName; for my $e (@exports) { $exName{$e->{name}} = length $strings; $strings .= $e->{name} }                              # export names: length-delimited
my $power = 0;
my $relHdrBytes = join '', map { pack('nnNN', $_->[0], 0, $_->[1], $_->[2]) } @relHdr;
my $libOff = 56; my $impOff = $libOff + 24 * @libs; my $relHdrOff = $impOff + length $impSyms; my $relInsOff = $relHdrOff + length $relHdrBytes;
my $stringsOff = $relInsOff + length $relBytes;
my $hashOff = $stringsOff + length $strings; $hashOff += (4 - $hashOff % 4) % 4;
my $loader = pack('N6', 0, 0, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0) . pack('N4', scalar @libs, scalar @order, scalar @relHdr, $relInsOff) . pack('N4', $stringsOff, $hashOff, $power, scalar @exports);
$loader .= join('', @libEntries) . $impSyms . $relHdrBytes . $relBytes . $strings;
$loader .= "\0" x ($hashOff - length $loader);
$loader .= pack('N', (scalar(@exports) << 18) | 0) . join('', map { pack('N', length($_->{name}) << 16) } @exports)
         . join('', map { my $si = seg_of($_->{value}); my $cls = (($_->{info} & 0xF) == 2) ? 0 : 1;
                          pack('NNn', ($cls << 24) | $exName{$_->{name}}, $_->{value} - $seg[$si]{vaddr}, $si) } @exports);

# ---- the container: the segments' sections (at their link-time addresses as defaultAddress), then the loader
my $nseg = scalar @seg; my $secOff = 40 + ($nseg + 1) * 28;
my $hdr = 'Joy!peff' . 'LO64' . pack('N', 1) . pack('N4', 0, 0, 0, 0) . pack('nnN', $nseg + 1, $nseg, 0);
my ($sh, $body) = ('', ''); my $o = $secOff; my $span = 0;
for my $sg (@seg) {
    $sh .= pack('NNNNNN', 0xFFFFFFFF, $sg->{vaddr}, $sg->{memsz}, length $sg->{data}, length $sg->{data}, $o) . pack('CCCC', $sg->{kind}, 4, 12, 0);
    $body .= $sg->{data}; $o += length $sg->{data};
    $span = $sg->{vaddr} + $sg->{memsz} if $sg->{vaddr} + $sg->{memsz} > $span;
}
$sh .= pack('NNNNNN', 0xFFFFFFFF, 0, length $loader, length $loader, length $loader, $o) . pack('CCCC', 4, 4, 2, 0);
open my $o_fh, '>:raw', $out or die "$out: $!"; print $o_fh $hdr, $sh, $body, $loader; close $o_fh;
printf STDERR "%s: %d sections spanning %d bytes, %d relocated words, %d imports from %s, %d exports\n", $out, $nseg, $span, scalar(keys %rel), scalar @order, join(',', @libs) || 'none', scalar @exports;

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
