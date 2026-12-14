#!/usr/bin/perl
# Builds the project web page (GitHub Pages) from the repository itself, so it is never out of date: the README's intro, status note,
# "What it is", "Building and running" and "Roadmap" sections go into site/template.html, with the commit and the date.
#   mksite.pl OUTDIR       writes OUTDIR/index.html and copies the page's pictures
use strict; use warnings; use POSIX qw(strftime);
my ($out) = @ARGV; die "usage: mksite.pl OUTDIR\n" unless defined $out;
my $dir = $0; $dir =~ s{[^/]*$}{}; $dir = '.' if $dir eq ''; my $root = "$dir..";
sub slurp { my $f = shift; open my $h, '<:encoding(UTF-8)', $f or die "$f: $!\n"; local $/; my $t = <$h>; close $h; return $t; }
sub esc { my $s = shift; $s =~ s/&/&amp;/g; $s =~ s/</&lt;/g; $s =~ s/>/&gt;/g; return $s; }
sub inline {                                  # **bold**, `code`, [text](url); relative links point into the repository
    my $s = esc(shift); my @code;
    $s =~ s/`([^`]+)`/push @code, $1; "\x01$#code\x01"/ge;
    $s =~ s/\*\*([^*]+)\*\*/<strong>$1<\/strong>/g;
    $s =~ s{\[([^\]]+)\]\(([^)]+)\)}{ my ($t, $u) = ($1, $2); $u = "https://github.com/kramlat/LazarusOS/blob/main/$u" unless $u =~ m{^(?:https?:|#)}; "<a href=\"$u\">$t</a>" }ge;
    $s =~ s/\x01(\d+)\x01/<code>$code[$1]<\/code>/g;
    return $s;
}
sub section {                                 # the Markdown between "## NAME" and the next "## " as HTML
    my ($md, $name) = @_;
    $md =~ /^## \Q$name\E\s*\n(.*?)(?=^## |\z)/ms or die "README has no section \"$name\"\n";
    my @l = split /\n/, $1; my ($html, @para, $list, $fence);
    my $flush = sub { $html .= "<p>" . inline(join ' ', @para) . "</p>\n" if @para; @para = (); };
    my $endlist = sub { $html .= "</ul>\n" if $list; $list = 0; };
    for my $l (@l) {
        if ($fence) { if ($l =~ /^```/) { $html .= "</code></pre>\n"; $fence = 0 } else { $html .= esc($l) . "\n" } next; }
        if ($l =~ /^```/) { $flush->(); $endlist->(); $html .= "<pre><code>"; $fence = 1; next; }
        if ($l =~ /^\s*[-*]\s+(.*)/) { $flush->(); $html .= "<ul>\n" unless $list; $list = 1; $html .= "<li>" . inline($1) . "</li>\n"; next; }
        if ($l =~ /^\s*$/) { $flush->(); $endlist->(); next; }
        $endlist->() if $list && $l !~ /^\s+\S/;
        push @para, $l;
    }
    $flush->(); $endlist->();
    return $html;
}
my $md = slurp("$root/README.md");
my ($tagline, $status);
$md =~ /^# LazarusOS\s*\n\s*(.+?)\n\n/s or die "README has no intro paragraph\n";
($tagline = $1) =~ s/\n/ /g; $tagline =~ s/\.\s.*$/./s;                     # the first sentence
$md =~ /^> \*\*Status:[^\n]*(?:\n>[^\n]*)*/m or die "README has no status note\n";
($status = $&) =~ s/^>\s?//mg;
my $hash = `git -C "$root" rev-parse --short=8 HEAD 2>/dev/null`; chomp $hash; $hash ||= 'unknown';
my $page = slurp("$root/site/template.html");
my %v = (TAGLINE => inline($tagline), STATUS => inline($status), WHAT => section($md, 'What it is'), BUILD => section($md, 'Building and running'),
         ROADMAP => section($md, 'Roadmap'), HASH => $hash, DATE => strftime('%Y-%m-%d', gmtime));
$page =~ s/\{\{(\w+)\}\}/exists $v{$1} ? $v{$1} : die "template: unknown {{$1}}\n"/ge;
system('mkdir', '-p', $out) == 0 or die "mkdir $out\n";
open my $h, '>:encoding(UTF-8)', "$out/index.html" or die "$out/index.html: $!\n"; print $h $page; close $h;
system('cp', "$root/site/logo.png", "$root/site/desktop.png", "$root/site/boot.png", "$root/site/appearance.png", "$root/site/cpl2.png", "$root/site/picker.png", $out) == 0 or die "cp failed\n";
print "wrote $out/index.html ($hash)\n";
