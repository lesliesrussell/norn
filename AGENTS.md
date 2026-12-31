# Working on Norn

## Development freeze

Once the modules and raw line input maintenance work has merged and the
Homebrew preview points to that snapshot, development in this repository
is frozen. Wait for the user to explicitly lift the freeze before making
further repository changes, including source, tests, docs, or release refs.
Read-only inspection and development in separate package repositories
remain available.

## Machine rules

- Run one Norn build or test suite at a time across all checkouts. Use the public Just recipes or run focused builds and tests through `python3 tools/run-guarded.py COMMAND`. The debug recipe already holds the lock while its clean checkout runs the inner suite.
- The guard samples process-group RSS every 100 ms. It stops the group above 8 GB total RSS or 4 GB in one process, when swap grows by 256 MiB within 10 seconds, or when a test or build executable runs for 180 seconds. The enclosing job has its own deadline, including for coordinating shells. Use 5 minutes for `just check`, 14 minutes for `just check-debug`, and 30 minutes by default for other guarded jobs. After a limit is crossed, report the largest process and stop before starting another job.
- Run `just check` and then `just check-debug` serially. Report peak job RSS for each. Run benchmarks separately when requested.

## Code rules

- Check a value tag and any representation-specific pointer bits before interpreting a runtime value or cell. Preserve ownership across typed, mixed, and shared list tails.
- Keep raw C text separate from Norn string words. Use the runtime's aligned static-string constructor for static text and copy external strings into managed storage. Keep the debug checks for live heap strings and registered static strings.
- Keep the C seed and native compiler consistent. Exercise bootstrap changes through generated C and exercise runtime ownership changes with the sanitized suite.

## Release rules

- `v0.1.0` is the first release. Keep the compiler version and `CHANGELOG.md` in sync when preparing a release.
- Run both suites serially from a clean checkout of the exact release commit. Report the results and wait for explicit approval before creating the release tag.
