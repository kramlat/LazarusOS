#!/bin/sh
# Builds and runs the host tests of ResEdit: the template engine and the pickers.   tests/resedit/run.sh
set -e
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
gcc -std=gnu2x -Wall -Wextra -Werror -Isrc/Apps/ResEdit -o "$T/tmpl_edit" tests/resedit/tmpl_edit.c src/Apps/ResEdit/tmpl_engine.c
"$T/tmpl_edit"
gcc -std=gnu2x -Wall -Wextra -Werror -Isrc/Apps/ResEdit -o "$T/pick_test" tests/resedit/pick_test.c src/Apps/ResEdit/picker.c
"$T/pick_test"
