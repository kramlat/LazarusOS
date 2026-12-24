#!/usr/bin/perl
# Builds the System Folder's "Scrapbook File": a resource fork of PICT and TEXT items, in the order they are shown.
# Each item's resource name is its caption. Pictures are made from resources/scrapbook/*.png (and the logo), texts are below.
# A sound item ('snd ') is synthesized here: a short chirp of a cricket, 8-bit 22.05 kHz.
# This file grows with the OS: add an item to @items, rebuild.
#   mkscrapbook.pl OUT
use strict; use warnings; use File::Temp qw(tempdir);
my $out = shift or die "usage: mkscrapbook.pl OUT\n";
my $tmp = tempdir(CLEANUP => 1);
my $bullet = "\xA5";                              # Mac Roman bullet; the text items are Mac Roman, lines end in CR

my @items = (
    [ PICT => 'LazarusOS',                       'resources/branding/lazarusos_logo.png', 64 ],
    [ TEXT => 'Welcome',
      "Welcome to LazarusOS.\r\rThis is your Scrapbook: a place for pictures and text you want close at hand. "
    . "Flip through it with the scroll bar or the Up and Down arrow keys. Copy puts the item on the Clipboard; "
    . "Paste adds what is on the Clipboard as a new item.\r\rThe file is called Scrapbook File (type sfil, creator movr, as on the Mac) and lives in your System Folder." ],
    [ PICT => 'The desktop',                     'resources/scrapbook/desktop.png', 96 ],
    [ PICT => 'Finder windows',                  'resources/scrapbook/finder.png', 96 ],
    [ PICT => 'Open and Save dialogs',           'resources/scrapbook/open_dialog.png', 96 ],
    [ PICT => 'MacPaint',                        'resources/scrapbook/macpaint.png', 64 ],
    [ PICT => 'SimpleText',                      'resources/scrapbook/simpletext.png', 64 ],
    [ TEXT => 'What works today',
      "What LazarusOS does today\r\r"
    . "$bullet Boots on 64-bit UEFI PCs and in QEMU\r"
    . "$bullet The Finder: windows, icons, the Trash, aliases\r"
    . "$bullet The Apple menu, Control Panels and Appearance themes\r"
    . "$bullet Standard Open and Save dialogs\r"
    . "$bullet Applications that run as their own programs: SimpleText, MacPaint, Jigsaw Puzzle and this Scrapbook\r"
    . "$bullet The Clipboard, shared between programs\r"
    . "$bullet Clippings: drag a picture, text or sound out to make a file\r"
    . "$bullet Fat programs for x86-64, ARM and RISC-V\r"
    . "$bullet A compositor, USB input, and Vulkan graphics in progress" ],
    [ TEXT => 'Keys worth knowing',
      "Keys worth knowing\r\r"
    . "Command-O   Open\r"
    . "Command-C   Copy\r"
    . "Command-V   Paste\r"
    . "Command-W   Close\r"
    . "Return   OK in a dialog\r"
    . "Escape or Command-Period   Cancel" ],
    [ 'snd ' => 'Cricket chirp', undef ],
    [ TEXT => 'More to come',
      "More to come\r\rThis Scrapbook gains new pictures and notes as LazarusOS learns new things. "
    . "Anything you add yourself is kept here too." ],
);

# A cricket's chirp: bursts of a ~4.6 kHz tone, each burst three quick pulses, the bursts a little apart.
sub cricket {
    my $rate = 22050; my $pi = 3.14159265358979; my @s;
    for my $n (0 .. int(0.9 * $rate) - 1) {
        my $t = $n / $rate; my $burst = fmod($t, 0.3); my $v = 0;
        if ($burst < 0.16) {
            my $pulse = fmod($burst, 0.05);
            $v = ($pulse < 0.032 ? sin($pi * $pulse / 0.032) ** 2 : 0) * (0.75 * sin(2 * $pi * 4600 * $t) + 0.25 * sin(2 * $pi * 9200 * $t));
        }
        push @s, $v;
    }
    my $data = pack('C*', map { int($_ * 120) + 128 } @s);
    return pack('n n n N n  n n N', 1, 1, 5, 0x80, 1, 0x8051, 0, 20) . pack('N N N N N C C', 0, scalar @s, $rate << 16, 0, 0, 0, 60) . $data;
}
sub fmod { my ($a, $b) = @_; return $a - $b * int($a / $b); }

my @args; my $id = 1;
for my $it (@items) {
    my ($type, $name, $src, $colors) = @$it;
    (my $ext = $type) =~ s/\s+$//; my $file = "$tmp/$id.$ext";
    if ($type eq 'PICT') {
        system('perl', 'scripts/mkpict.pl', $src, $file, $colors) == 0 or die "mkpict failed for $src\n";
    } elsif ($type eq 'snd ') {
        open my $h, '>:raw', $file or die; print $h cricket(); close $h;
    } else {
        die "TEXT item over the Clipboard's 512 bytes: $name\n" if length($src) > 512;
        open my $h, '>:raw', $file or die; print $h $src; close $h;
    }
    push @args, '-r', sprintf('%s:%d:%s:%s', $type, $id, substr($name, 0, 31), $file);
    $id++;
}
system('perl', 'scripts/mkrsrc.pl', $out, @args) == 0 or die "mkrsrc failed\n";
