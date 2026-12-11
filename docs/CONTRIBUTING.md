# Contributing

Bug reports, hardware test results, documentation and code are all welcome. For anything large, open an issue first.

## Reports

- Say what you ran it on: QEMU (with which flags) or real hardware (the model and firmware), and the commit.
- Include the serial log. On a boot failure it is the most useful thing you can attach.
- Hardware reports matter most. Coverage is one confirmed machine so far.

## Building

See [Getting Started](GETTING_STARTED.md). The short form: `cmake --preset default`, `cmake --build --preset default`, then the `qemu` target.

## Code rules

The full list, with reasons, is in [CLAUDE.md](../CLAUDE.md) under "The Beerus Policy". In brief:

- C23, and the build gate is never bypassed: no `WERROR=` for images you keep, no blanket `-Wno-*`.
- Four-character codes are `FOURCC('T','E','X','T')`, never `'TEXT'`.
- On-disk data is big-endian. Do not write structs to disk directly.
- One project, one folder: an application's kernel and user-mode sources live together under `src/Apps/<Name>/`, with one public header.
- Do not use `malloc` and friends in application code; see [Memory Management](MEMORY_MANAGEMENT.md).
- Do not define things nothing uses.
- Build the `lint` target, and boot the result in QEMU before sending a change.

## Commits

A short imperative subject line, then a body that says why. One logical change per commit.

## Documentation

Fix what is wrong, and mark what you are unsure of. Older papers live in [archive](archive/); do not link to them as current.

## License

LazarusOS is licensed under `GPL-3.0-or-later` ([LICENSE](../LICENSE), [NOTICE](../NOTICE.md)). By contributing you agree that your work is under that license.
