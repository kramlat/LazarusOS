#!/usr/bin/perl
# Records a video showcase of the current build: boots the disk image in QEMU (headless, with sound captured), plays a tour
# (scripts/showcase/tour.txt) through QEMU's monitor, and writes an MP4 named by the time it was made into ~/Videos/Ready,
# next to a text file of the week's commits for the video's description.
#   showcase.pl [--tour FILE] [--out DIR] [--image FILE] [--fps N] [--no-build] [--no-kvm] [--days N]
use strict; use warnings;
use Getopt::Long; use POSIX qw(strftime); use Time::HiRes qw(time sleep); use IO::Socket::UNIX; use IO::Select;
use File::Temp qw(tempdir); use File::Path qw(make_path); use File::Copy qw(copy); use FindBin qw($Bin); use Cwd qw(abs_path);

my $root = abs_path("$Bin/..");
my %o = (tour => "$Bin/showcase/tour.txt", out => "$ENV{HOME}/Videos/Ready", image => "$root/build/default/disk.img", fps => 10, build => 1, kvm => 1, days => 7);
GetOptions('tour=s' => \$o{tour}, 'out=s' => \$o{out}, 'image=s' => \$o{image}, 'fps=i' => \$o{fps}, 'build!' => \$o{build}, 'kvm!' => \$o{kvm}, 'days=i' => \$o{days}) or die "bad options\n";
chdir $root or die;
if ($o{build}) { unlink $o{image};                                              # a fresh image: an old one may be marked as not shut down properly
    system('cmake', '--build', 'build/default', '-j8') == 0 or die "the build failed\n"; }
-f $o{image} or die "no disk image at $o{image}\n";
open my $tf, '<', $o{tour} or die "cannot read the tour $o{tour}\n";
my @tour = grep { /\S/ && !/^\s*#/ } map { chomp; $_ } <$tf>; close $tf;

my $tmp = tempdir('showcase-XXXXXX', DIR => '/dev/shm', CLEANUP => $ENV{SHOWCASE_KEEP} ? 0 : 1);
copy($o{image}, "$tmp/disk.img") or die "cannot copy the image: $!\n";             # the tour never touches the built image
my ($code) = grep { -f } qw(/usr/share/edk2/x64/OVMF_CODE.4m.fd /usr/share/OVMF/OVMF_CODE_4M.fd /usr/share/OVMF/OVMF_CODE.fd); die "no OVMF\n" unless $code;
my ($vars) = grep { -f } qw(/usr/share/edk2/x64/OVMF_VARS.4m.fd /usr/share/OVMF/OVMF_VARS_4M.fd /usr/share/OVMF/OVMF_VARS.fd); copy($vars, "$tmp/vars.fd");
my @accel = ($o{kvm} && -w '/dev/kvm') ? ('-enable-kvm', '-cpu', 'host') : ();
my $sink; my $audioPid;                                                           # sound: a private null sink the guest plays into, recorded from its monitor
if (-x '/usr/bin/pactl') { my $m = `pactl load-module module-null-sink sink_name=showcase_$$ sink_properties=device.description=showcase 2>/dev/null`; chomp $m; $sink = $m if $m =~ /^\d+$/; }
my $qemu = fork // die;
if (!$qemu) {
    open STDOUT, '>', '/dev/null'; open STDERR, '>', '/dev/null';
    exec 'qemu-system-x86_64', @accel, '-machine', 'q35', '-m', '1024', '-device', 'virtio-gpu-pci,max_outputs=1', '-vga', 'none', '-display', 'none',
        '-serial', "file:$tmp/serial.txt", '-monitor', "unix:$tmp/mon.sock,server,nowait",
        '-audiodev', ($sink ? "pa,id=snd0,out.name=showcase_$$" : "none,id=snd0"), '-device', 'virtio-sound-pci,audiodev=snd0',
        '-drive', "if=pflash,format=raw,readonly=on,file=$code", '-drive', "if=pflash,format=raw,file=$tmp/vars.fd", '-drive', "format=raw,file=$tmp/disk.img";
    exit 1;
}
my ($sock, $ff, $last, $next);
for (1 .. 100) { last if -S "$tmp/mon.sock"; sleep 0.1; }
$sock = IO::Socket::UNIX->new(Peer => "$tmp/mon.sock") or die "no monitor\n";
sub hmp {                                                                         # one monitor command; waits for the prompt
    my ($c) = @_; my $sel = IO::Select->new($sock); my $buf = '';
    print $sock "$c\n";
    my $end = time + 5;
    while (time < $end) {
        next unless $sel->can_read(0.2);
        my $n = sysread($sock, my $b, 4096); last unless $n;
        $buf .= $b; last if $buf =~ /\(qemu\) $/;
    }
    return $buf;
}
hmp('');
sub frame {                                                                       # grab the screen once and give ffmpeg the frames this took
    return unless $ff;
    unlink "$tmp/f.ppm"; hmp("screendump $tmp/f.ppm");
    if (open my $fh, '<:raw', "$tmp/f.ppm") {                                      # a frame counts only when QEMU has written all of it
        local $/; my $d = <$fh>; close $fh;
        $last = $d if defined $d && $d =~ /\AP6\s+(\d+)\s+(\d+)\s+255\s/ && length($d) == $+[0] + $1 * $2 * 3;
    }
    return unless defined $last;
    my $n = 0; while ($next <= time) { $n++; $next += 1 / $o{fps}; }
    $n ||= 0; syswrite($ff, $last) for 1 .. $n;
}
sub pause { my ($s) = @_; my $end = time + $s; while (time < $end) { $ff ? frame() : sleep(0.2); } }
my %shift = ('!' => '1', '@' => '2', '#' => '3', '$' => '4', '%' => '5', '.' => 'dot', ',' => 'comma', ' ' => 'spc', '-' => 'minus', '/' => 'slash');
sub mouse_to { my ($x, $y) = @_; hmp('mouse_move -3000 -3000'); hmp("mouse_move $x $y"); }
sub click { hmp('mouse_button 1'); sleep 0.08; hmp('mouse_button 0'); }
for my $line (@tour) {
    my ($cmd, @a) = split ' ', $line, 2; my $arg = $a[0] // '';
    if ($cmd eq 'waitserial') {
        my $end = time + 120;
        while (time < $end) { my $d = ''; if (open my $sf, '<', "$tmp/serial.txt") { local $/; $d = <$sf> // ''; } last if index($d, $arg) >= 0; $ff ? pause(0.5) : sleep(0.5); }
    }
    elsif ($cmd eq 'start') {
        open $ff, '|-', 'ffmpeg', '-y', '-loglevel', 'error', '-f', 'image2pipe', '-framerate', $o{fps}, '-c:v', 'ppm', '-i', '-', '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '18', '-preset', 'veryfast', "$tmp/video.mp4" or die "no ffmpeg\n";
        $next = time;
        if ($sink) { $audioPid = fork // die; if (!$audioPid) { open STDERR, '>', '/dev/null'; exec 'ffmpeg', '-y', '-loglevel', 'error', '-f', 'pulse', '-i', "showcase_$$.monitor", '-ac', '2', "$tmp/audio.wav"; exit 1; } }
    }
    elsif ($cmd eq 'wait') { pause($arg + 0) }
    elsif ($cmd eq 'key') { hmp("sendkey $arg"); pause(0.3) }
    elsif ($cmd eq 'keys') { for my $ch (split //, $arg) { my $k = $ch =~ /[A-Z]/ ? 'shift-' . lc $ch : $shift{$ch} // $ch; hmp("sendkey $k"); pause(0.12); } }
    elsif ($cmd eq 'move') { my ($x, $y) = split ' ', $arg; mouse_to($x, $y); pause(0.3) }
    elsif ($cmd eq 'click') { my ($x, $y) = split ' ', $arg; mouse_to($x, $y); pause(0.2); click(); pause(0.4) }
    elsif ($cmd eq 'dclick') { my ($x, $y) = split ' ', $arg; mouse_to($x, $y); pause(0.2); click(); sleep 0.12; click(); pause(0.5) }
    elsif ($cmd eq 'drag') { my ($x1, $y1, $x2, $y2) = split ' ', $arg; mouse_to($x1, $y1); pause(0.2); hmp('mouse_button 1'); my $steps = 12;
        for my $i (1 .. $steps) { hmp(sprintf('mouse_move %d %d', ($x2 - $x1) / $steps, ($y2 - $y1) / $steps)); pause(0.05); } hmp('mouse_button 0'); pause(0.5) }
    else { warn "unknown tour line: $line\n" }
}
hmp('quit'); close $sock; waitpid($qemu, 0);
if ($audioPid) { kill 'INT', $audioPid; waitpid($audioPid, 0); }
system('pactl', 'unload-module', $sink) if $sink;
close $ff if $ff;
$ff or die "the tour never said start: nothing was recorded\n";
make_path($o{out}); my $stamp = strftime('%Y-%m-%d_%H-%M-%S', localtime); my $mp4 = "$o{out}/$stamp.mp4";
if (-s "$tmp/audio.wav") { system('ffmpeg', '-y', '-loglevel', 'error', '-i', "$tmp/video.mp4", '-i', "$tmp/audio.wav", '-c:v', 'copy', '-c:a', 'aac', '-shortest', $mp4) == 0 or die "mux failed\n"; }
else { copy("$tmp/video.mp4", $mp4) }
my $log = `git log --since="$o{days} days ago" --pretty='- %s'`;
open my $d, '>', "$o{out}/$stamp.txt" or die; print $d "LazarusOS - what changed in the last $o{days} days\n\n$log"; close $d;
print "$mp4\n";
