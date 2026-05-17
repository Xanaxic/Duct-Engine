---
name: duct-engine-plan
description: Write strict, repo-grounded Duct-Engine implementation plans and saved Markdown specs. Use when the user asks to write a plan, save a plan as md, prepare work for later execution, hand work to a weaker/secondary model, define batch scope, harden architecture direction, or make an industrial/engineering-quality plan before coding.
---

# Duct Engine Plan

## Purpose

Produce executable Duct-Engine plans. Treat planning as a hard engineering deliverable: if the plan is wrong, later implementation will be wrong.

## Required Reading

Before writing or editing a plan, read:

1. `.github/copilot-instructions.md`
2. Relevant `docs/architecture/**` docs for the subsystem
3. `docs/engineering/agent-coding-guidelines.md`
4. `docs/engineering/project-coding-overrides.md` if non-empty
5. `README.md` and current task context
6. Existing nearby plans under `docs/implementation/` when the work is part of a batch sequence

Use `git status --short`, `rg`, and scoped file reads to ground the plan in current repo reality.

## Planning Rules

- Write the plan as an executable spec, not commentary.
- If the user says `保存为md`, create or update a Markdown plan in the repo.
- If the user says `我回头执行` or `次级模型执行`, optimize for handoff clarity: exact files, order, acceptance criteria, edge cases, and stop conditions.
- Do not invent APIs, targets, tests, or module boundaries. Verify names against source, CMake, tests, and docs.
- Do not use shortcut architecture to satisfy a local milestone. Missing GUID/UID, asset database, stable scene identity, project system, lifetime ownership, or subsystem boundary means plan the proper foundation first, split the batch, or stop and report the gap.
- Keep scope narrow enough to finish cleanly, but broad enough to avoid knowingly building throwaway contracts.
- Prefer established repo direction and user decisions. Do not plan a backend swap or model replacement unless the user explicitly asks.
- Make visible milestones concrete when roadmap discussion risks becoming foundation-only.

## Required Plan Shape

Include these sections when applicable:

- Goal and non-goals
- Current repo facts with concrete file/API/test references
- Architecture decision and why it is not a shortcut
- Dependencies and layer-boundary constraints
- Step-by-step implementation batches
- File targets and expected public contract changes
- Data model, persistence, identity, ownership, and versioning rules
- Error handling and logging behavior
- Edge cases, rollback/cleanup behavior, and stop conditions
- Tests and verification commands
- Documentation updates
- Commit or PR slicing
- Risks and open questions

## Quality Bar

The plan is not ready until a weaker model could execute it without guessing:

- It states what to change and what not to change.
- It names exact validation commands or explains why they are not needed for docs-only work.
- It prevents path-hash/runtime-handle/test-only IDs from becoming persistent public contracts.
- It checks CMake/test wiring instead of assuming it exists.
- It calls out stale historical guidance when older plans conflict with current decisions.

## Output Behavior

If the user asks for advice only, give sequencing guidance and label it advisory. If the user asks for a saved plan, edit the Markdown file directly and summarize the result. Do not run builds/tests for docs-only planning unless the user asks for implementation validation.
