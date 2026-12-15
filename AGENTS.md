# Development

## Repository

- `universal_crc.c` contains the CLI, model catalogue, reference implementation
  and C99 and Rust emitters. See `README.md` for usage and algorithm choices.
- `test/` contains the test suite and benchmarks.
- `web/` runs the same generator as WebAssembly. Edit the sources in `web/`.
  The build replaces `web/build/`.

## Code and documentation

- Keep the generator a single C99 source file with no external dependencies.
- Match the generated C block comments. For multiline comments, put `/*`
  and ` */` on separate lines and prefix each line between them with ` *`.
- In `emit()` calls, indent the opening quotes four spaces per generated
  block level. Leave output indentation to `write_line()`.
- Keep generated C deterministic and portable across byte orders and targets
  with 16-bit `int`. Provide a portable fallback for CPU-specific code.
- Keep generated Rust compatible with `no_std`. Share model calculations,
  table entries, folding constants and test vectors across both languages.
- Keep the reference CRC independent of the optimised algorithms. It supplies
  the expected values for generated tests.
- Update `README.md` and `universal_crc.1` when changing the CLI, API or algorithms.
  Keep its help block in sync with `./universal_crc --help`.
- If the format of `--help` or `--list-models` changes, check the parsers in
  `web/app.js` and `test/test.sh`.

## Verification

- If only generated comments change, inspect the affected outputs and verify
  that the code is unchanged. Skip the full test suites for these edits.
- Run `make check` for a native build, catalogue checks and one test per algorithm.
- During development, `test/test.sh quick` tests a smaller set of widths.
  Run `make check-full` before committing generator changes.
- Run `make check-rust` for Rust or shared generator changes.
- For performance changes, compare `test/perf.sh` before and after on the same
  machine with the same compiler and flags.
- For generator or web changes, run `web/build.sh` and check that the web
  form lists models and algorithms and generates the expected files.

## Git workflow

- Work on a development branch. Stage changes for review and commit only
  when the maintainer explicitly asks. The maintainer handles releases.
- Limit the subject to 100 characters.
- Separate the subject from the body with a blank line.
- Wrap the body at 80 columns, excluding indentation added by `git log`.
