# The warning set every LazarusOS C build uses, whatever the CPU.
# The build quality gate (the "Beerus Policy" in CLAUDE.md): C23, and bad practice fails the build. Never bypassed.
set(LZ_WARNINGS
    -Wall -Wextra -Wformat=2 -Wmissing-prototypes -Wmissing-declarations -Wshadow -Wcast-qual
    -Wpointer-arith -Wstrict-prototypes -Wold-style-definition -Wwrite-strings -Wcast-function-type
    -Wunused-parameter -Wpointer-sign -Wsign-compare -Wswitch-default
    -Wundef -Wvla -Wcast-align -Wlogical-op -Wduplicated-cond -Wduplicated-branches
    -Wnull-dereference -Wjump-misses-init -Warray-bounds=2 -Wshift-overflow=2 -Wuninitialized -Wnested-externs -Wredundant-decls
    -Werror)
