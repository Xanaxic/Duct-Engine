---
name: duct-engine-plan-review
description: Review Duct-Engine implementation plans for architectural drift, shortcut design, missing constraints, repo-truth errors, weak handoff quality, and violations of AGENTS.md or agent-coding-guidelines. This is the plan-target specialization of the generic duct-review-chain protocol. Use when the user asks to review a plan, review plan direction, check whether a plan went off track, validate critiques before editing, or harden a Markdown plan.
---

# Duct Engine Plan Review

## Protocol Alignment

This skill is the plan-review specialization of the generic `duct-review-chain` protocol. It follows the same protocol rules — model-agnostic, single round by default, reviewers review only, main agent verifies every finding before editing — and specializes only the scope, the checklist, and the output modes. If this document and `duct-review-chain` conflict, `duct-review-chain` wins on protocol; this document wins on plan-specific checks.

## Purpose

Review Duct-Engine plans as engineering gates. The job is to catch drift before code is written: shortcut architecture, missing foundations, invented APIs, weak validation, unclear stop conditions, or violations of project constraints.

## Required Reading

Before judging the plan, read:

1. The target plan Markdown
2. `AGENTS.md`
3. Relevant `docs/architecture/**` docs
4. `docs/engineering/agent-coding-guidelines.md`
5. `docs/engineering/project-coding-overrides.md` if non-empty
6. Current source, CMake, tests, and checker scripts referenced by the plan

Use repo evidence, not the plan's claims, as the source of truth.

## Review Stance

- Lead with findings, ordered by severity.
- Be direct: if there is an issue, say so; if not, say `No findings.`
- Do not accept a critique until it is verified against the current repo and current plan text.
- If the user says `只给结论，不要改`, do not edit files.
- If the user says `验证是否属实，如属实，请修改`, verify each point first, then patch only confirmed issues.
- For `查漏补缺` requests, run separate passes for repo truth, architecture, edge cases, and handoff clarity within the single round. A second round is only for verifying fixes and follows the `duct-review-chain` rules.

## What To Check

Check whether the plan:

- Obeys `AGENTS.md`, `agent-coding-guidelines.md`, and project overrides.
- Respects layer direction and module boundaries.
- Avoids shortcut architecture: path hashes as GUIDs, runtime handles as persistent IDs, magic fallbacks, test-only mappings, fake ownership, or public contracts that must later be replaced.
- Uses exact existing APIs, targets, CMake wiring, test labels, and checker scripts.
- Handles missing foundations by planning a real foundation, splitting the batch, or stopping.
- Defines data identity, persistence, versioning, lifetime, error handling, and cleanup behavior where relevant.
- Contains clear non-goals and prevents adjacent-batch creep.
- Has concrete validation commands and acceptance criteria.
- Is executable by a weaker model without hidden assumptions.
- Updates docs when public APIs, workflows, or dependencies change.

## Output Modes

For review-only requests:

- Return findings first with file/line references when available.
- Add open questions only when they block a safe decision.
- Keep summaries short.

For review-and-fix requests:

1. List or internally classify findings as confirmed, false positive, duplicate, or out of scope.
2. Patch only confirmed plan defects.
3. Preserve good existing scope boundaries.
4. Do not turn docs-only review into code implementation unless explicitly asked.
5. State that no builds/tests were run when the work only changes Markdown.

## Severity Guide

- P0/P1: Plan would create wrong public contracts, violate architecture, break build/test reality, or force major future rewrite.
- P2: Missing edge cases, validation, docs sync, or stop conditions that make execution risky.
- P3: Clarity or handoff gaps that could confuse a secondary model but do not change architecture.
