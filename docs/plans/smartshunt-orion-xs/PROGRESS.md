# PROGRESS: SmartShunt and Orion XS support

Plan: docs/plans/smartshunt-orion-xs/PLAN.md
Integration branch: claude/eager-euler-tk8e57   Base: main (344f499)
Updated: 2026-12-25 by planner (skeleton; the orchestrator owns this file from the first dispatch)
Current wave: 0 of 4   Max parallel: 3

## Next step

Wait for the user's approval of PLAN.md section 2. Then dispatch S1, S2, S3 (wave 1).

## Slices

| ID | Title | Wave | Model | Review | Status | Slice branch | Merge SHA | Tested SHA | Tests | Notes |
|----|-------|------|-------|--------|--------|--------------|-----------|------------|-------|-------|
| S1 | Field store and multi-block Text parser | 1 | opus | R2 | todo | | | | | Contract: test_fields, test_text_parser |
| S2 | Test mock, HEX response code, device register constants | 1 | sonnet | R1 | todo | | | | | Contract: test_hex_protocol |
| S3 | CI matrix for the ESP32-S3 | 1 | sonnet | R0 | todo | | | | | |
| S4 | Link: attach, field access, non-blocking HEX | 2 | opus | R2 | todo | | | | | Contract: test_link |
| S5 | SmartShunt device class | 3 | sonnet | R1 | todo | | | | | |
| S6 | Orion XS device class | 3 | opus | R2 | todo | | | | | |
| S7 | Examples and bench projects | 4 | sonnet | R1 | todo | | | | | |
| S8 | Documentation and metadata | 4 | sonnet | R1 | todo | | | | | |

Status: todo, dispatched, merged, verified, blocked. Tests: pass, fail, or blank.

## Integration

- [ ] All slices merged
- [ ] Deferred items applied
- [ ] Full suite run: SHA ______ result ______
- [ ] Compile checks (PLAN.md section 5, step 3): SHA ______ result ______
- [ ] CI result read for the pushed commit
- [ ] PR opened or updated (only when the user asks)

## Deferred

- None

## Blocked

- None

## Flaky

- None

## Integrator log

- None

## Decisions

- 2026-12-25 No PR, tag, release, or version bump until the user asks (user)
- 2026-12-25 R2 reviews run on Opus; no R2-fable requested (planner)
- 2026-12-25 Baseline before the plan: `pio test -e native -f test_text_parser` 12 of 12 pass at 344f499; `pio ci` for m5stack-stamps3 builds BasicTelemetry (planner)
