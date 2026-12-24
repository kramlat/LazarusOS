#!/usr/bin/perl
# mkfatpef.pl - the fat PEF64 container: one file whose data fork holds the PEF64 fragment of every CPU, each at its own
# offset, and the 'cfrg' resource body that says which is which. This is the classic code-fragment way of a fat file (a 'cfrg'
# member per architecture, each with the offset and length of its container); the Code Fragment Manager picks the member of the
# CPU it runs on. Architectures: 'LO64' x86-64, 'LA64' aarch64, 'LR64' riscv64 (scripts/elf2pef.pl makes the fragments).
#
#   mkfatpef.pl [--name FRAG] [--app] [--rseg] OUT.pef OUT.cfrg IN.pef ...
#
# OUT.pef is the data fork: the inputs back to back, each on a 16-byte boundary. OUT.cfrg is the resource body: one library member
# per input, named FRAG (default: OUT's base name), its architecture read from the input's PEF header.
use strict; use warnings;

my ($name, @args);
my ($usage, $rseg) = (0, 0);                                                               # 0 a library, 1 an application
while (@ARGV) { my $a = shift; if ($a eq q(--name)) { $name = shift } elsif ($a eq q(--app)) { $usage = 1 } elsif ($a eq q(--rseg)) { $rseg = 1 } else { push @args, $a } }
my ($out, $cfrgOut, @in) = @args;
die "usage: mkfatpef.pl [--name FRAG] OUT.pef OUT.cfrg IN.pef ...\n" unless defined $cfrgOut && @in;
unless (defined $name) { ($name = $out) =~ s{.*/}{}; $name =~ s/\.[^.]*$// }
my $nl = length $name; die "name too long\n" if $nl > 63;
my $msize = (42 + 1 + $nl + 3) & ~3;

my ($fork, $members, %archSeen) = ('', '');
for my $f (@in) {
    open my $fh, '<:raw', $f or die "$f: $!\n"; local $/; my $pef = <$fh>; close $fh;
    die "$f: not a PEF container\n" unless length $pef >= 12 && substr($pef, 0, 8) eq 'Joy!peff';
    my $arch = substr($pef, 8, 4);
    die "$f: a second fragment for architecture '$arch'\n" if $archSeen{$arch}++;
    $fork .= "\0" x ((16 - length($fork) % 16) % 16);
    my $member = pack('N', unpack('N', $arch)) . pack('nCC', 0, 0, 1) . pack('NN', 0, 0)    # architecture, reserved, update level, versions
               . pack('Nn', 0, 0) . pack(q(CC), $usage, $rseg ? 2 : 1)        # usage union, usage (library or application), where (data fork; --rseg: a resource)
               . pack('NN', $rseg ? 0 : length $fork, length $pef) . ($rseg ? pack('Nn', unpack('N', 'rseg'), 0) : pack('Nn', 0, 0)) . pack('nn', 0, $msize)   # offset, length, where union, extension count, member size (--rseg: the container is the resource 'rseg' 0, the offset and length inside it)
               . pack('C', $nl) . $name;
    $members .= $member . "\0" x ($msize - length $member);
    $fork .= $pef;
}
open my $o, '>:raw', $out or die "$out: $!\n"; print $o $fork; close $o or die;
open my $c, '>:raw', $cfrgOut or die "$cfrgOut: $!\n";
print $c pack('N7', 0, 0, 1, 0, 0, 0, 0) . pack('n', scalar @in) . $members; close $c or die;
printf STDERR "%s: %d fragments (%s), %d bytes\n", $out, scalar @in, join(' ', sort keys %archSeen), length $fork;
