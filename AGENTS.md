# Development

## Repository

- Edit the C99 sources and private headers in `src/`. List new files in
  `src/manifest`, with headers in dependency order before sources.
  See `README.md` for usage and algorithm choices.
- `main.c` handles the CLI and files. `gen.c` resolves settings. Keep numeric
  decisions in `model.c`, `polynomial.c`, `table.c` and `fold.c`. The emitters
  share `emit.h`, `format.h` and the CPU constants in `cpu.h`.
- `test/` contains the test suite and benchmarks.
- `web/` runs the same generator as WebAssembly. Edit the sources in `web/`.
  The build replaces `web/build/`.

## Code and documentation

- Keep modules independently compilable and free of external dependencies.
  `make amalgamation` produces the standalone `build/universal_crc.c` for
  distribution. Keep file-local identifiers distinct across modules.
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
- Update `README.md`, `doc/guide.md` and `doc/universal_crc.1` when changing
  the CLI, API or algorithms. Keep the help block in `doc/guide.md` in sync
  with `build/universal_crc --help`.
- If the format of `--help` or `--list-models` changes, check the parsers in
  `web/app.js` and `test/test.sh`.

## Performance

- Favor readable portable code. A substantial measured speedup can justify
  slightly more complex code. Check the trade-off across compilers and targets.
- Architecture-specific paths allow more compiler-specific tuning. Document
  the code generation issue and check performance on other supported compilers.
- Record compiler versions, flags, hardware and representative results.
  Recheck trade-offs as compilers evolve, including short updates and code size.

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
- For each non-trivial commit, ask one independent sub-agent to review the
  staged diff. Resolve findings and have the reviewer confirm the final
  diff before reporting it ready to commit. Trivial commits need no review.
- Limit the subject to 100 characters.
- Separate the subject from the body with a blank line.
- Wrap the body at 80 columns, excluding indentation added by `git log`.
