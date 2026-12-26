#!/bin/sh
# Builds and runs the host test of ResEdit's template engine.   tests/resedit/run.sh
set -e
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
gcc -std=gnu2x -Wall -Wextra -Werror -Isrc/Apps/ResEdit -o "$T/tmpl_edit" tests/resedit/tmpl_edit.c src/Apps/ResEdit/tmpl_engine.c
"$T/tmpl_edit"
