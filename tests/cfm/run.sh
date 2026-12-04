#!/bin/sh
# Builds the PEF fixture and the host test, and runs it.   tests/cfm/run.sh
set -e
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
perl tests/cfm/mkpef.pl "$T/t.pef"
gcc -std=gnu11 -Wall -Wextra -idirafter include -o "$T/cfm_test" tests/cfm/cfm_test.c
"$T/cfm_test" "$T/t.pef"
