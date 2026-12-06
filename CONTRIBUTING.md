# Contributing to fs

Thanks for taking the time to contribute. This project is a small C11 tool, and
the bar for changes is correctness and portability over feature count.

## Before you start

- For a bug, open an issue with the command, the output, and the platform.
- For a new feature, open an issue first so the scope can be agreed. `fs` is
  deliberately not a `df` clone, and new output should fit the existing
  sections (filesystem, ownership, process, access, warnings).

## Building and testing

```sh
make                   # build build/fs
make test              # build and run the unit and integration tests
make CC=clang test     # same, with Clang
make SANITIZE=1 test   # with AddressSanitizer and UBSan
```

A change is not ready until `make test` passes with both GCC and Clang, and
the sanitizer build is clean.

## Code rules

- **C11 only**, using the standard library and native POSIX or Linux
  interfaces. Do not add dependencies.
- **Do not suppress warnings.** The build uses `-Wall -Wextra -Wpedantic
  -Wconversion -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wformat=2`.
  Fix the code instead of silencing the diagnostic.
- **Keep collection and presentation apart.** Code in `src/inspect.c`,
  `src/filesystem.c`, `src/permissions.c`, `src/users.c`, `src/groups.c`, and
  `src/mount.c` must not print. Formatting belongs in `src/output.c`.
- **All colour goes through `src/colors.c`.** Do not write escape sequences
  anywhere else.
- **Check every system call.** Handle `errno` deliberately, and treat optional
  features as warnings, not fatal errors.
- **No fixed-size buffers for paths.** Paths come from `realpath()` and
  `malloc`.
- **Do not fabricate data.** If a value cannot be determined on a platform,
  report it as unknown and say why.
- **Prefer small functions** with one job, and comment non-obvious decisions.

## Tests

Tests must not require root. Where a result depends on the effective UID,
write the assertion for both cases, as the existing tests do. Use temporary
directories for fixtures and remove them afterwards.

## Commits and pull requests

- Keep each pull request focused on one change.
- Describe what changed and why, and mention any platform you could not test.
- Do not commit generated files; `build/` is ignored.
