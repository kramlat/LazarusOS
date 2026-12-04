/* A small library for the CFM test: built as a shared object, turned into an LO64 PEF by scripts/elf2pef.pl,
 * loaded by the Code Fragment Manager, and its code actually run. */
extern int host_twice(int);                         /* imported from "HostLib" */
extern int host_value;                              /* an imported data symbol */

static int counter;                                 /* .bss */
static int local_inc(int x) { return x + 1; }
static int (*const table[])(int) = { local_inc, host_twice };   /* RELATIVE and imported relocations in data */

int sample_add(int a, int b)        { return a + b; }
int sample_call(int i, int x)       { return table[i](x); }
int sample_count(void)              { return ++counter; }
int sample_host_value(void)         { return host_value; }
