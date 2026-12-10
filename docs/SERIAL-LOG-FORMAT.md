# Project141 serial log format

The serial console is an execution transcript, not a stream of unrelated debug messages.
The first-level headings identify the subsystem; `[AGENT]` lines describe the remote plan.

## Boot header

```text
============================================================
PROJECT141 BOOT | kernel entered | architecture=x86_64
============================================================
[BOOT] Limine handoff: OK
PROJECT141_BOOT_OK
```

`PROJECT141_BOOT_OK` is a stable machine-readable smoke-test marker. Keep it even when the human-readable header changes.

## Agent plan

When the gateway plan is accepted, the kernel prints the plan in its original execution order:

```text
========== AGENT EXECUTION PLAN ==========
[AGENT] PLAN_LOADED | done=0/5 | failed=0 | blocked=0 | running=0 | pending=5 | remaining=5
[AGENT] STEP 1/5 PENDING id=step_01 kind=inspect
        Inspect storage drivers
...
[AGENT] STEP 1/5 RUNNING id=step_01 kind=inspect
[AGENT] TASK_STARTED | done=0/5 | failed=0 | blocked=0 | running=1 | pending=4 | remaining=5
...
[AGENT] STEP 1/5 DONE id=step_01 kind=inspect
[AGENT] TASK_COMPLETED | done=1/5 | failed=0 | blocked=0 | running=0 | pending=4 | remaining=4
```

The example is illustrative; it is not a claim about a particular runtime run.

## State meanings

- `PENDING`: in the accepted plan, not started.
- `RUNNING`: currently claimed by the native agent.
- `DONE`: completed successfully.
- `FAILED`: attempted and failed.
- `BLOCKED`: cannot proceed because a required capability is not implemented (for example, native build/test executor).

The progress summary fields are:
- `done`: successfully completed steps, followed by total plan size.
- `failed`: steps that ran and failed.
- `blocked`: steps explicitly stopped by a missing capability.
- `running`: currently claimed steps.
- `pending`: steps not yet started.
- `remaining`: all steps not terminally completed/failed/blocked.

A blocked task is not reported as a successful completion or as an attempted failure. Remaining pending tasks remain visible in the summary.

## Diagnostics

Low-level driver messages retain their stable diagnostic identifiers for smoke tests and troubleshooting. Human-readable section headers and progress summaries are additive; they must not remove machine-readable markers used by automated tests.
