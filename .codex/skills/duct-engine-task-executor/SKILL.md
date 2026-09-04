---
name: duct-engine-task-executor
description: Implement Duct Engine tasks from an approved plan or a direct request with a settled contract. Use for scoped fixes, feature implementation, and execution handoffs with repository-grounded verification.
---

# Duct Engine Task Executor

Deliver the requested behavior on the real product path with verifiable evidence. All models
follow the same project contracts. `AGENTS.md` owns authority, required context, coding rules,
verification scope, and canonical commands; this skill explains how to apply them to execution.

## Establish the Task

Read the request or active plan, `AGENTS.md`, and the applicable context it specifies. Inspect
the checkout and `git status --short`; preserve unrelated work. Use CodeGraph for indexed code
and scoped reads for docs, configuration, or uncovered details.

- **Direct request:** Establish the outcome, boundary, existing contract, and appropriate proof.
  Execute a bounded task directly. When architecture or product decisions remain unresolved,
  investigate the facts and prepare the smallest useful plan or focused question before changing
  the dependent contract. A separate plan is not required merely because none exists.
- **Plan handoff:** Revalidate source paths, APIs, prerequisites, and current state. Follow the
  agreed scope, owners, invariants, order constraints, acceptance gates, and stop conditions.
  Choose routine implementation details. Correct stale references when semantics are unchanged
  and report them; raise contract or scope mismatches before implementing a different direction.

If a missing dependency requires new foundations beyond the authorized scope, report that gap.
Do not expand the assignment or substitute a shortcut to make a local test pass.

## Implement and Verify

1. Trace the affected entry path and owner. For architecture or workflow changes, establish the
   relevant states, invariants, and observable failures before implementation.
2. Apply a coherent, scoped change using project-native APIs and patterns. Update callers and
   documentation required by the active contract; preserve unrelated edits.
3. Verify changed behavior and failure cases at the relevant boundary. Use the existing checks
   where adequate; add meaningful regression coverage for bugs or changed contracts. TDD is a
   method to use when requested or appropriate, not a prerequisite for every edit.
4. Build affected targets and run relevant tests using `AGENTS.md`. Expand verification when the
   change or a required gate warrants it. Do not treat listed commands as an unconditional full
   suite. Keep mandatory GPU, platform, archmap, and manual gates intact.
5. Review the diff for contract violations, incomplete product wiring, forbidden vocabulary,
   and unrelated changes. Run `git diff --check`. Report actual evidence and missing required
   checks; never infer success from a helper's existence or a prior run.

## Handoff and Completion

Summarize the delivered behavior, important files, commands/results, deviations, and unresolved
requirements. If a reviewer is assigned, provide enough evidence to reproduce acceptance. The
reviewer must inspect the real diff, contracts, failure paths, and relevant verification rather
than accept the implementer's summary alone. Without a reviewer, the executor owns these checks.

Distinguish implemented, automatically verified, independently reviewed, and manually accepted.
If the user reserved visual acceptance, expose the small reviewable change and stop at that gate.
Do not continue another batch or commit unless authorized; commit only when the user asks.
