#!/usr/bin/perl
# Builds GitHub wiki pages from docs/: one page per markdown file, a Home page from docs/INDEX.md and a _Sidebar.
#   mkwiki.pl [OUTDIR]        (default build/wiki)
# A page is named for its path under docs/ with "/" turned into "-" (components/WindowManager.md -> components-WindowManager). Links
# between pages become wiki links; links to anything else in the repository (the README, CLAUDE.md, sources) point at GitHub.
# Nothing is published: the wiki is its own repository, so copying the pages into it and pushing is a separate step.
use strict; use warnings;
use File::Find; use File::Path qw(make_path); use File::Basename qw(dirname);
use File::Spec;
my $out  = shift // 'build/wiki';
my $repo = 'https://github.com/kramlat/LazarusOS';
my @docs; find(sub { push @docs, $File::Find::name if /\.md$/ && $File::Find::name !~ m{^docs/(archive|translations)/} }, 'docs');
@docs = sort @docs;
my %page; for my $f (@docs) { (my $p = $f) =~ s{^docs/}{}; $p =~ s{\.md$}{}; $p =~ s{/}{-}g; $page{$f} = $p; }
$page{'docs/INDEX.md'} = 'Home';
make_path($out);
sub tidy { my $p = File::Spec->canonpath($_[0]); 1 while $p =~ s{[^/]+/\.\./}{}; $p =~ s{^\./}{}; $p }
for my $f (@docs) {
    open my $in, '<', $f or die "$f: $!"; local $/; my $t = <$in>; close $in;
    my $dir = dirname($f);
    $t =~ s{\]\(([^)\s#]+?)(#[^)\s]*)?\)}{
        my ($u, $a) = ($1, $2 // '');
        if ($u =~ m{^[a-z]+:}i) { "]($u$a)" }
        else {
            my $t2 = tidy("$dir/$u"); my $d = $t2; $d =~ s{/$}{};
            if (my $p = $page{$t2} // $page{"$d.md"} // $page{"$d/README.md"}) { "]($p$a)" }
            else { "]($repo/blob/main/$t2$a)" }                       # a file outside the pages: the repository's copy
        }
    }ge;
    open my $o, '>', "$out/$page{$f}.md" or die; print $o $t; close $o;
}
open my $sb, '>', "$out/_Sidebar.md" or die;
print $sb "**LazarusOS**\n\n[Home](Home)\n\n";
for my $f (grep { $_ ne 'docs/INDEX.md' } @docs) { my $title = $page{$f}; $title =~ s/-/ \/ /g; print $sb "- [$title]($page{$f})\n"; }
close $sb;
print scalar(@docs), " pages in $out\n";
