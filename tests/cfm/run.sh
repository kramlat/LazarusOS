#!/bin/sh
# Builds the PEF fixture and the host test, and runs it.   tests/cfm/run.sh
set -e
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
perl tests/cfm/mkpef.pl "$T/t.pef"
perl tests/cfm/mkpef2.pl "$T/t2.pef"
perl tests/cfm/mkpef2.pl "$T/t3.pef" strong
gcc -shared -nostdlib -fPIC -fno-plt -O1 -Wl,-z,separate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,-Bsymbolic -Wl,-z,now -o "$T/sample.so" tests/cfm/samplelib.c
perl scripts/elf2pef.pl --import-lib HostLib "$T/sample.so" "$T/sample.pef" 2>/dev/null
gcc -std=gnu11 -rdynamic -Wall -Wextra -idirafter include -o "$T/cfm_test" tests/cfm/cfm_test.c tests/cfm/host_alloc.c
# the fat container: the sample library as 'LO64', and copies of it relabelled 'LA64' and 'LR64' standing in for the other CPUs
perl -0777 -e 'local $/; open F, "<:raw", shift; $d = <F>; for my $a ("LA64", "LR64") { my $c = $d; substr($c, 8, 4) = $a; open O, ">:raw", "$ARGV[0]/sample_$a.pef"; print O $c; close O }' "$T/sample.pef" "$T"
perl scripts/mkfatpef.pl --name Sample "$T/fat.pef" "$T/fat.cfrg" "$T/sample.pef" "$T/sample_LA64.pef" "$T/sample_LR64.pef" 2>/dev/null
"$T/cfm_test" "$T/t.pef" "$T/t2.pef" "$T/t3.pef" "$T/sample.pef" "$T/fat.pef" "$T/fat.cfrg"
