#!/usr/bin/perl
# The Beerus policy's source-level lint: things the compiler cannot see.
# Usage: scripts/lint.pl [--strict]   (exit 1 on any finding with --strict)
use strict; use warnings;
use File::Find;

my $strict = grep { $_ eq '--strict' } @ARGV;
my %guard;
my @findings;
sub bad { push @findings, "$_[0]: $_[1]" }

my (@src, @hdr, @dirs);
find({ no_chdir => 1, wanted => sub {
    return if $File::Find::name =~ m{/(\.git|build|resources)(/|$)};
    # the arm64 bring-up has its own Makefile and is not part of this build: it cannot be checked here
    return if $File::Find::name =~ m{^src/Platform/arm64(/|$)};
    if (-d) { push @dirs, $_; return }
    push @src, $_ if /\.c$/; push @hdr, $_ if /\.h$/;
}}, 'src', 'include');
# Vendored code is exempt from style checks (it carries its own pragma wrapper).
my %vendored = map { $_ => 1 } ('include/FontManager/stb_truetype.h');

# 1. One project, one folder: no "<Name>App" twin of "<Name>" in the same parent.
my %seen = map { $_ => 1 } @dirs;
for my $d (@dirs) {
    next unless $d =~ m{^(.*)/(\w+?)(App|Manager|Mgr)$};
    my ($parent, $stem, $suf) = ($1, $2, $3);
    for my $alt ($stem, "${stem}Manager", "${stem}Mgr", "${stem}App") {
        next if $alt eq "$stem$suf";
        bad($d, "twin of $parent/$alt - merge into one folder") if $seen{"$parent/$alt"} && "$parent/$alt" lt $d;
    }
}

# 2. One header name, one place (excluding arch-specific mirrors).
my %byname;
push @{ $byname{ (m{([^/]+)$})[0] } }, $_ for grep { !m{/(arm64|x86_64)/} } @hdr;
for my $n (sort keys %byname) {
    my @p = @{ $byname{$n} };
    bad($n, "duplicate header: @p") if @p > 1;
}

# 3. Source-level checks.
for my $f (@src, @hdr) {
    next if $vendored{$f};
    open my $fh, '<:raw', $f or next;
    my $text = do { local $/; <$fh> }; close $fh;
    my @l = split /\n/, $text, -1;
    my $incomment = 0;
    for my $i (0 .. $#l) {
        my $ln = $i + 1; my $s = $l[$i];
        # include hidden inside a comment
        bad("$f:$ln", "#include inside a comment") if $s =~ m{/\*\s*#\s*include};
        # raw on-disk writes of structs / multi-byte variables (disk is big-endian)
        # (a line carrying "lint:ok" is reviewed and exempt)
        next if $s =~ /lint:ok/;
        if ($s =~ /\bFSWrite\s*\([^,]+,[^,]+,\s*&\s*\w/
            || $s =~ /\bVFS_WriteFile\s*\([^,]+,\s*&\s*\w/
            || $s =~ /\bfwrite\s*\(\s*&\s*\w/) {
            bad("$f:$ln", "raw write of &variable to disk: serialize big-endian (FS/hfs_endian.h)");
        }
        # printing an OSType through its address (reversed on little-endian)
        bad("$f:$ln", "(char*)&osType: use OSTypeToStr(t).s")
            if $s =~ /\(\s*(?:const\s+)?char\s*\*\s*\)\s*&\s*\w*([Tt]ype|[Cc]reator|[Ss]ignature)\b/ && $s !~ /\[\s*1\s*\]/;
        # FIXME markers are errors in lint passes (and only there: the compiler never sees them)
        bad("$f:$ln", "FIXME: resolve it or file it, do not leave it in the source") if $s =~ /\bFIXME\b/;
        # dead conditional blocks
        bad("$f:$ln", "#if 0 block: delete the code") if $s =~ /^\s*#\s*if\s+0\b/;
        # non-ASCII in a char constant
        bad("$f:$ln", "non-ASCII char constant") if $s =~ /'[^'\\\n]*[\x80-\xff][^'\n]*'/ && $s !~ /"[^"]*'[^"]*[\x80-\xff]/;
    }
    # two headers sharing one include guard: the second silently vanishes whenever the first is seen
    if ($f =~ m{^include/.*\.h$}) {
        for my $i (0 .. $#l - 1) {
            if ($l[$i] =~ /^#\s*ifndef\s+(\w+)\s*$/) {
                my $g = $1;
                if ($l[$i+1] =~ /^#\s*define\s+\Q$g\E\b/) { push @{ $guard{$g} }, $f; last; }
            }
        }
    }
    # file-scope extern in a .c file (declare it in a header)
    if ($f =~ /\.c$/) {
        for my $i (0 .. $#l) {
            bad("$f:" . ($i+1), "file-scope extern in .c: declare in a header")
                if $l[$i] =~ /^extern\s+(?!"C")[^()]*[;(]/ && $l[$i] !~ /^\s*\/[\/*]/;
        }
    }
}

for my $g (sort keys %guard) { bad($guard{$g}[0], "include guard $g is shared with: " . join(" ", @{ $guard{$g} }[1..$#{ $guard{$g} }])) if @{ $guard{$g} } > 1 }
print "$_\n" for @findings;
printf "lint: %d finding%s\n", scalar(@findings), @findings == 1 ? '' : 's';
exit($strict && @findings ? 1 : 0);
