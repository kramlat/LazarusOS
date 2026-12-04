#!/bin/sh
# Builds the PEF fixture and the host test, and runs it.   tests/cfm/run.sh
set -e
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
perl tests/cfm/mkpef.pl "$T/t.pef"
perl tests/cfm/mkpef2.pl "$T/t2.pef"
perl tests/cfm/mkpef2.pl "$T/t3.pef" strong
gcc -std=gnu11 -Wall -Wextra -idirafter include -o "$T/cfm_test" tests/cfm/cfm_test.c
"$T/cfm_test" "$T/t.pef" "$T/t2.pef" "$T/t3.pef"
