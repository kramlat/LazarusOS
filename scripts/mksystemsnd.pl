#!/usr/bin/perl
# Builds the alert sounds that live in the System file's resource fork: LazarusOS's own, synthesized here with FM synthesis as 8-bit 22.05 kHz
# 'snd ' resources (format 1, one buffer command, a standard sampled-sound header). Named, so the suitcase window and the
# Monitors & Sound panel can list them.   mksystemsnd.pl OUT.rsrc
# Sound files (WAV or AIFF/AIFF-C, 8/16/24/32-bit PCM) put in resources/sounds/ become alert sounds too: each is mixed down to mono,
# brought to 22.05 kHz and stored as a 16-bit 'snd ' (extended sound header), named for the file, from ID 3072 up in file-name order.
use strict; use warnings;
my ($out) = @ARGV; die "usage: mksystemsnd.pl OUT.rsrc\n" unless defined $out;
my $dir = $0; $dir =~ s{[^/]*$}{}; $dir = '.' if $dir eq '';
my $RATE = 22050; my $PI = 3.14159265358979;
sub render { my ($sec, $f) = @_; return map { my $v = $f->($_ / $RATE); $v = 1 if $v > 1; $v = -1 if $v < -1; $v } 0 .. int($sec * $RATE) - 1; }
sub env { my ($t, $a, $d) = @_; return 0 if $t < 0; my $x = $t < $a ? $t / $a : 1; return $x * exp(-$t / $d); }
# Two-operator FM: a carrier phase-modulated by a sine at fc*ratio; the modulation index decays with its own envelope, so the attack is bright
# and the tail mellows (as in a DX-style electric piano or bell).
sub fm { my ($t, $fc, $ratio, $index, $idecay, $a, $d) = @_;
    return env($t, $a, $d) * sin(2*$PI*$fc*$t + $index * exp(-$t / $idecay) * sin(2*$PI*$fc*$ratio*$t)); }
my @snd = (                                   # [ID, name, samples]
  [256,  'Simple Beep', [ render(0.25, sub { my $t = shift; 0.8 * fm($t, 880, 2, 2.0, 0.05, 0.003, 0.08) }) ]],
  [512,  'Chime',       [ render(1.0,  sub { my $t = shift; 0.6 * (fm($t, 659.25, 3.5, 3.0, 0.3, 0.004, 0.3) + 0.7 * fm($t - 0.13, 987.77, 3.5, 3.0, 0.3, 0.004, 0.35)) }) ]],
  [768,  'Ping',        [ render(0.55, sub { my $t = shift; 0.8 * fm($t, 1318.5, 1.4142, 4.0, 0.06, 0.002, 0.14) }) ]],
  [1024, 'Bubble',      [ render(0.32, sub { my $t = shift; my $f = 300 + 2200 * $t; 0.8 * env($t, 0.005, 0.1) * sin(2*$PI*$f*$t + 1.5 * sin(2*$PI*$f*0.5*$t)) }) ]],
  [1280, 'Tap',         [ render(0.1,  sub { my $t = shift; 0.9 * fm($t, 180, 1.5, 6.0, 0.012, 0.001, 0.025) }) ]],
  # the camera click of Command-Shift-6: two short bursts of high-passed noise, the shutter opening and closing, with a little body
  [2048, 'Camera Click', [ do { my ($seed, $lp) = (12345, 0); render(0.16, sub { my $t = shift;
        $seed = ($seed * 1103515245 + 12345) & 0x7FFFFFFF; my $n = ($seed / 0x3FFFFFFF) - 1; my $hp = $n - $lp; $lp += 0.35 * $hp;
        0.95 * ($hp * env($t, 0.0004, 0.006) + 0.6 * $hp * env($t - 0.055, 0.0004, 0.011)) + 0.45 * sin(2*$PI*1800*$t) * env($t, 0.0004, 0.004)
            + 0.35 * sin(2*$PI*900*($t - 0.055)) * env($t - 0.055, 0.0004, 0.006) }) } ]],
  [1536, 'Warble',      [ render(0.5,  sub { my $t = shift; 0.7 * env($t, 0.01, 0.3) * sin(2*$PI*700*$t + (1.5 + 1.2 * sin(2*$PI*9*$t)) * sin(2*$PI*1400*$t)) }) ]],
);
# ---- sound files -> samples (-1..1, mono, 22.05 kHz) ----
sub read_file { my $f = shift; open my $h, '<:raw', $f or die "$f: $!\n"; local $/; my $d = <$h>; close $h; return $d; }
sub pcm_decode {                                                  # (data, channels, bits, big-endian?) -> arrays of per-channel samples
    my ($d, $ch, $bits, $be) = @_; my $bytes = $bits / 8; my $n = int(length($d) / ($bytes * $ch)); my @c = map { [] } 1 .. $ch;
    for my $i (0 .. $n - 1) { for my $k (0 .. $ch - 1) {
        my $o = ($i * $ch + $k) * $bytes; my $v;
        if ($bits == 8)      { $v = (unpack('C', substr($d, $o, 1)) - 128) / 128 }
        elsif ($bits == 16)  { $v = unpack($be ? 'n' : 'v', substr($d, $o, 2)); $v -= 65536 if $v >= 32768; $v /= 32768 }
        elsif ($bits == 24)  { my @b = unpack('C3', substr($d, $o, 3)); @b = reverse @b unless $be; $v = ($b[0] << 16) | ($b[1] << 8) | $b[2]; $v -= 16777216 if $v >= 8388608; $v /= 8388608 }
        elsif ($bits == 32)  { $v = unpack($be ? 'N' : 'V', substr($d, $o, 4)); $v -= 4294967296 if $v >= 2147483648; $v /= 2147483648 }
        else { die "unsupported sample size $bits\n" }
        push @{$c[$k]}, $v; } }
    return @c;
}
sub load_sound {                                                  # (file) -> ([samples at 22.05 kHz], or dies)
    my $f = shift; my $d = read_file($f); my ($rate, @c);
    if (substr($d, 0, 4) eq 'RIFF' && substr($d, 8, 4) eq 'WAVE') {
        my ($ch, $bits, $data); my $p = 12;
        while ($p + 8 <= length $d) { my ($id, $len) = unpack('a4 V', substr($d, $p, 8)); my $b = substr($d, $p + 8, $len);
            if ($id eq 'fmt ') { my ($fmt, $c2, $r, undef, undef, $bt) = unpack('v v V V v v', $b); die "$f: not PCM (format $fmt)\n" unless $fmt == 1 || $fmt == 0xFFFE; ($ch, $rate, $bits) = ($c2, $r, $bt) }
            elsif ($id eq 'data') { $data = $b }
            $p += 8 + $len + ($len & 1); }
        die "$f: no fmt/data\n" unless defined $ch && defined $data;
        @c = pcm_decode($data, $ch, $bits, 0);
    } elsif (substr($d, 0, 4) eq 'FORM' && substr($d, 8, 4) =~ /^AIF[FC]$/) {
        my ($ch, $bits, $data, $le); my $p = 12;
        while ($p + 8 <= length $d) { my ($id, $len) = unpack('a4 N', substr($d, $p, 8)); my $b = substr($d, $p + 8, $len);
            if ($id eq 'COMM') { ($ch, undef, $bits) = unpack('n N n', $b); my ($ex, $hi, $lo) = unpack('n N N', substr($b, 8, 10));
                $rate = int(($hi * 4294967296 + $lo) / 2 ** (16383 + 63 - ($ex & 0x7FFF)) + 0.5);
                if (length($b) >= 22) { my $comp = substr($b, 18, 4); $le = 1 if $comp eq 'sowt'; die "$f: compressed AIFF-C ($comp)\n" unless $comp eq 'NONE' || $comp eq 'sowt' } }
            elsif ($id eq 'SSND') { my $off = unpack('N', $b); $data = substr($b, 8 + $off) }
            $p += 8 + $len + ($len & 1); }
        die "$f: no COMM/SSND\n" unless defined $ch && defined $data;
        @c = pcm_decode($data, $ch, $bits, $le ? 0 : 1);
    } else { die "$f: not a WAV or AIFF file\n" }
    my $n = scalar @{$c[0]}; die "$f: empty\n" unless $n;
    my @m = map { my $i = $_; my $t = 0; $t += $_->[$i] for @c; $t / @c } 0 .. $n - 1;       # mixed down to mono
    my $out = int($n * $RATE / $rate); $out = int(8 * $RATE) if $out > 8 * $RATE;           # at most eight seconds
    my @r = map { my $x = $_ * $rate / $RATE; my $i = int($x); my $fr = $x - $i; my $a = $m[$i] // 0; my $b = $m[$i + 1] // $a; $a + ($b - $a) * $fr } 0 .. $out - 1;
    my $fade = int($RATE * 0.01); for my $k (0 .. $fade - 1) { $r[$out - 1 - $k] *= $k / $fade if $out - 1 - $k >= 0 }   # a short fade-out, so a cut-off sound does not click
    my $peak = 0; for (@r) { my $v = abs $_; $peak = $v if $v > $peak } my $g = $peak > 0 ? 0.9 / $peak : 1;
    return [ map { $_ * $g } @r ];
}
sub snd_res16 {                                                   # a format 1 'snd ' with an extended sound header: 16-bit mono, big-endian samples
    my @s = @{$_[0]}; my $data = pack('n*', map { my $v = int($_ * 32767 + ($_ < 0 ? -0.5 : 0.5)); $v & 0xFFFF } @s);
    return pack('n n n N n  n n N', 1, 1, 5, 0x80, 1, 0x8051, 0, 20)
         . pack('N N N N N C C N', 0, 1, $RATE << 16, 0, 0, 0xFF, 60, scalar @s) . pack('n Q>', 0x400D, 22050 << 49)
         . pack('N N N n n N N N', 0, 0, 0, 16, 0, 0, 0, 0) . $data;
}
sub snd_res {
    my @s = @{$_[0]}; my $data = pack('C*', map { int($_ * 120) + 128 } @s);
    return pack('n n n N n  n n N', 1, 1, 5, 0x80, 1, 0x8051, 0, 20) . pack('N N N N N C C', 0, scalar @s, $RATE << 16, 0, 0, 0, 60) . $data;
}
my $sdir = "${dir}../resources/sounds"; my $id = 3072;
if (-d $sdir) { opendir my $dh, $sdir or die; for my $f (sort grep { /\.(wav|aiff?|aifc)$/i } readdir $dh) {
    (my $name = $f) =~ s/\.[^.]*$//; $name =~ tr/_/ /; push @snd, [ $id, $name, load_sound("$sdir/$f"), 1 ]; $id += 256; } closedir $dh; }
my @res; my $tmp = "$out.d"; mkdir $tmp;
for my $s (@snd) { my $f = "$tmp/snd_$s->[0].bin"; open my $h, '>:raw', $f or die; print $h ($s->[3] ? snd_res16($s->[2]) : snd_res($s->[2])); close $h; push @res, '-r', "snd :$s->[0]:$s->[1]:$f"; }
system('perl', "${dir}mkrsrc.pl", $out, @res) == 0 or die "mkrsrc failed\n";
system('rm', '-rf', $tmp);
