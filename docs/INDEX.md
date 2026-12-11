# Documentation Index

## Start here

- [README](../README.md): what LazarusOS is and where it is going
- [Getting Started](GETTING_STARTED.md): tools, build, run, troubleshooting
- [Contributing](CONTRIBUTING.md): how to help
- [CLAUDE.md](../CLAUDE.md): working rules for the project, including the build quality gate (the "Beerus Policy")

## How the system is built

- [Finder to ring 3](FINDER_RING3_MIGRATION.md): moving the Finder from the kernel into a user-mode process
- [Memory Management](MEMORY_MANAGEMENT.md): the Memory Manager, and why not `malloc`
- [Components](components/README.md): per-subsystem notes; [status](components/STATUS.md)
  - [Window Manager](components/WindowManager.md), [Menu Manager](components/MenuManager.md), [Event Manager](components/EventManager.md), [Resource Manager](components/ResourceManager.md)
  - [Dialog Manager](components/DialogManager/), [Control Manager](components/ControlManager/), [Font Manager](components/FontManager/)
  - [Logging](components/System/Logging.md)
  - [Compatibility gaps](components/Compatibility/System7_Compatibility_Gaps.md)

## Planning

- [Refactoring plan](future/REFACTORING_PLAN.md) and [porting plan](future/PORTING_PLAN.md): older notes, not the current roadmap. The current roadmap is in the [README](../README.md).

## History

- [Project Evolution](PROJECT_EVOLUTION.md): how the project got here
- [Featured In](FEATURED_IN.md)
- [Archive](archive/): earlier planning, audit and issue lists (known issues, implementation status, bare-metal notes, quick reference). They describe an earlier state of the project and are kept for reference only.

## Translations

- [Translations](TRANSLATIONS.md) and [translations/](translations/): translated READMEs. They describe the project as it was before this rewrite and carry an "outdated" notice until they are redone from the new README.

## Layout

```
README.md  CLAUDE.md  LICENSE
docs/        this documentation
efi/         the UEFI loader
include/     public headers
src/         kernel, Toolbox and applications
tests/       user-mode code and test programs
scripts/     build-time tools
resources/   artwork, strings, device trees
```
