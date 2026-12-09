# CLAUDE.md

Guidance for Claude Code when working in this repository.

## Planning documents

**Never use `.claude/plans/`, and never call EnterPlanMode or ExitPlanMode.**
All planning documents live in `C:\Users\mason\Documents\Obsidian\Knotty Yoga\Claude\`.
The plan for this repository is `Video Streaming Platform.md`: leave its
Overview alone, tick its checkboxes as work lands, and put questions in its Open
Questions section instead of interactive prompts.

## Who does what

- Claude writes the code and its tests, then builds and tests on **both**
  Windows and Linux and reports "Windows: N passed. Linux: M passed." (Mason's
  standing rule since 10/14/2026; plan OQ-6 asks to confirm it for this repo.)
- Mason does every git commit and push. Claude only reads history, and only
  when it is genuinely needed.
- Use the built-in file tools (Read, Grep, Glob) rather than shell grep, sed,
  awk, cat or find. Never `cd X && command`.

## Git in a stream (agentic streams, plan D6)

This repo's own folder keeps the rule above. In a **slot's worktree** (`C:\Users\mason\wt\<short>\<slot>`, the folder with a `stream.json`), Claude may:
- work on branches named `claude/<project>/<item>` (made by `checkout_item.ps1`), committing as each step lands;
- rebase a `claude/...` branch onto `master` (or the branch it's stacked on) and rerun its gates;
- merge it into `master` only after you tick `signed_off` in the work item's note, rerun the gates on the merged tree, then fast-forward your checkout (`--ff-only`, never over uncommitted work);
- delete a `claude/...` branch once it has merged.

Never, from a stream: push to any remote, force-push, merge without sign-off, or touch a branch that isn't `claude/...` (other than merging into `master`).
## What is here

Only Phase 0 probes so far; the repository scaffold (`creator_app/`, `server/`,
`ui/`, `shared/fixtures/`) is plan item 1.1.

| Path | What |
| --- | --- |
| `tools/obs_probe/` | Phase 0.1: drives OBS 33 over obs-websocket 5. See its README. |

## Conventions (from video_library, which the creator app copies)

- **Qt 6.12** for anything on Windows, installed at `C:\Qt\6.12.0\msvc2022_64`.
  Do not change the `Qt6_ROOT` environment variable: video_library uses it for
  Qt 6.8. Projects here set `Qt6_ROOT` as a CMake cache variable in their
  presets instead, which takes precedence.
- **GoogleTest without fixtures.** No `class XxxTest : public ::testing::Test`;
  file-local helper functions and helper structs are fine.
- **Tests live beside the code** (`foo.cpp` and `foo_test.cpp`) and are
  registered by the same `CMakeLists.txt`.
- **Compare QStrings as `std::string`** (`EXPECT_EQ(actual.toStdString(), "x")`):
  GoogleTest cannot print a QString.
- **Don't assume collection order** unless the code under test defines it.
- **Async tests** use `waitForCondition` from `test_wait.h`, never sleeps.
- **List headers in `target_sources()`**, each just before its `.cpp`; AUTOMOC
  needs them.
- **Full words, not abbreviations**, in file, type and variable names.
- **Error convention:** a trailing `QString* errorMessage = nullptr` and an
  `std::optional` or `bool` result.
- **Never print a password.** obs_probe reads OBS's own settings file so the
  WebSocket password never appears on a command line or in output.
