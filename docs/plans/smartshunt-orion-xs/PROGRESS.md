# PROGRESS: SmartShunt and Orion XS support

Plan: docs/plans/smartshunt-orion-xs/PLAN.md
Integration branch: claude/hopeful-cannon-7uvmg8   Base: main (0d0093d)
Updated: 2026-12-25 by orchestrator (dispatch wave 1)
Current wave: 5 of 5   Max parallel: 3

## Next step

Plan complete. User: review open Deferred items, run docs/BENCH_CHECKLIST.md on hardware, and say if a PR is wanted.

## Slices

| ID | Title | Wave | Model | Review | Status | Slice branch | Merge SHA | Tested SHA | Tests | Notes |
|----|-------|------|-------|--------|--------|--------------|-----------|------------|-------|-------|
| S1 | Field store and multi-block Text parser | 1 | opus | R2 | verified | claude/hopeful-cannon-7uvmg8--S1 | f391b93 | f391b93 | pass | Contract: test_fields, test_text_parser; R2 pass |
| S2 | Test mock, HEX response code, device register constants | 1 | sonnet | R1 | verified | claude/hopeful-cannon-7uvmg8--S2 | 5820507 | 5820507 | pass | Contract: test_hex_protocol; R1 pass |
| S3 | CI matrix for the ESP32-S3 | 1 | sonnet | R0 | merged | claude/hopeful-cannon-7uvmg8--S3 | 3993bfa | | | R0; no test dir; acceptance 2 of 2 on slice branch; GitHub Actions run not yet read |
| S4 | Link: attach, field access, non-blocking HEX | 2 | opus | R2 | verified | claude/hopeful-cannon-7uvmg8--S4 | 15c12ec | 15c12ec | pass | Contract: test_link; R2 pass |
| S5 | SmartShunt device class | 3 | sonnet | R1 | verified | claude/hopeful-cannon-7uvmg8--S5 | c929570 | c929570 | pass | R1 pass. Diff 519 lines (263 tests): 400-line trigger noted, tier kept at R1 as planned |
| S6 | Orion XS device class | 3 | opus | R2 | verified | claude/hopeful-cannon-7uvmg8--S6 | 52a7c07 | 52a7c07 | pass | R2 pass |
| S7 | Orion XS HEX polling | 4 | opus | R2 | verified | claude/hopeful-cannon-7uvmg8--S7 | 107c60c | 107c60c | pass | test_orion_xs must pass unmodified; R2 pass |
| S8 | Examples and bench projects | 5 | sonnet | R1 | verified | claude/hopeful-cannon-7uvmg8--S8 | e970d2e | e970d2e | | R1 pass. No test dir; 9 of 9 pio ci builds pass on slice branch |
| S9 | Documentation and metadata | 5 | sonnet | R1 | verified | claude/hopeful-cannon-7uvmg8--S9 | ca40ce8 | ca40ce8 | | R1 pass. No test targets; acceptance greps pass on slice branch |

Status: todo, dispatched, merged, verified, blocked. Tests: pass, fail, or blank.

## Integration

- [x] All slices merged
- [x] Deferred items applied (item 10; items 1 to 9 and 11 deliberately left open)
- [x] Full suite run: SHA 839b817 result 148 pass, 0 fail
- [x] Compile checks (PLAN.md section 5, step 3): SHA 839b817 result 13 of 13 pass
- [x] CI result read for the pushed commit (839b817: 5 of 5 checks success)
- [ ] PR opened or updated (only when the user asks)

## Deferred

1. From S1 (by reading, untested): an unterminated HEX frame starting in the last record before `Checksum` hides that block's end, so the next block is lost too. HEX handling is unchanged by S1
2. For S9 (R2 nit): a `LOAD` value other than ON/OFF now keeps the previous `loadOn` instead of false; mention with the merged `data()` behavior change

3. For S7 (S4 review): register `onAsync` before `_link.attach()`/`begin()`
4. From S4 review: HEX error replies carry no register and replies carry no request ID, so a late reply can resolve a newer request

5. From S5: `isSmartShunt()` can stay true from an old PID after a re-attach until a new PID arrives

6. From S6 (unverified on hardware): a Set reply that does not echo the written value counts as not confirmed, so a clamped limit would stay PENDING. Add a step to the bench checklist (S9)

7. From S6 R2 (nits): a PID parsed in the same millisecond as attach is ignored until the next block; no test for the write gate closing while the limit is ACTIVE; `msSinceLimitConfirmed()` keeps the earlier confirmation after attach or a value change

8. From S7: the async callback does not pass frame flags, so an async frame with nonzero flags is stored as VALID. Fix needs `src/VeDirectArduino.*`

9. From S7 R2 (nits): async values are stored without the product check; a late HEX error from a poll Get can be charged to the next Set (charger command reports CMD_FAILED although applied)

10. From S9 R1: README "HEX requests" says blocking calls wait up to two timeouts; `setCharger()` does two writes and can take twice that. Done (INT-1)

11. From S8 (unverified): on `esp32dev`, the default `Serial1` pins may be unusable with `begin(Serial1)`; examples point to `attach()` for custom pins

## Blocked

- None

## Flaky

- None

## Integrator log

- INT-1: README setCharger() wait time (Deferred 10); resolved, 87f3d78
- INT-2: final integration; full suite and compile checks pass, no fixes

## Decisions

- 2026-12-25 No PR, tag, release, or version bump until the user asks (user)
- 2026-12-25 Orion XS HEX polling added to scope as S7; SmartShunt stays transmit-free (user; plan revision 2)
- 2026-12-25 Design approved, decisions D1 to D14 (user)
- 2026-12-25 Branch rebased on main 0d0093d at the user's request. D2 amended to keep the malformed-value rule from PR #10: `---` is unavailable, other malformed decimal values reject the block (planner; plan revision 3)
- 2026-12-25 R2 reviews run on Opus; no R2-fable requested (planner)
- 2026-12-25 Baseline: `pio test -e native -f test_text_parser` 20 of 20 pass at 0d0093d; `pio ci` for m5stack-stamps3 built BasicTelemetry at 344f499 (planner)
- 2026-12-25 Integration branch is claude/hopeful-cannon-7uvmg8 (assigned to this session), rebased on claude/eager-euler-tk8e57 at 6c74a0c. Where PLAN.md names eager-euler, read hopeful-cannon (orchestrator)
- 2026-12-25 Slice branches stay local to this container and are not pushed; only the integration branch is pushed (orchestrator)
- 2026-12-25 Environment: `pip install platformio` (6.2.0) already done (orchestrator)
- 2026-12-25 S4 deviations accepted by R2: reply type must match the request; requests refused from an async callback during a blocking call; attach/begin reset status to IDLE. S6 told to require a PID seen since attach before writing (stricter than D9 as written) (orchestrator)
- 2026-12-25 S6 choices accepted by R2, including PID-since-attach for writes and mismatched Set reply not confirming (orchestrator)
