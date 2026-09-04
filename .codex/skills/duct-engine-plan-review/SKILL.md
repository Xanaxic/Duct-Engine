---
name: duct-engine-plan-review
description: Review Duct Engine plans against current code and project contracts for architectural drift, missing prerequisites, validation gaps, and executable handoff quality. Use for plan review or requested verification and repair of plan findings.
---

# Duct Engine Plan Review

Review plans as engineering deliverables. Read the target plan, repository `AGENTS.md`, its
applicable context, and the source/build/test evidence needed to evaluate the plan's claims.
Prefer CodeGraph for indexed code; use scoped reads for documents, configuration, or gaps.
This skill contains its review protocol and requires no companion review skill.

## Protocol

- Use one review round by default. Follow up on fixes or new evidence when needed; do not keep
  generating rounds to fill a process. Scale coverage to the requested scope and contract risk.
- Review-only means no edits. For an authorized review-and-fix, verify each finding first and
  fix confirmed defects within scope. Clarify decisions that would change the approved contract.
- Delegation is optional and subject to the user's instructions and available tools. If reviewers
  are used, they review only; the coordinating agent verifies their findings before edits. Do not
  require another model to make this skill usable, or label self-review as independent review.
- Judge implementation claims against current source and intended behavior against approved
  contracts. Mark proposed APIs as proposed; do not reject them merely for not existing yet.

## Review Coverage

Check the relevant risks, giving highest priority to defects that change the resulting system:

- Scope, user decisions, project overrides, layer direction, and durable domain vocabulary.
- Real product entry, owner, prerequisites, state/lifetime, identity/persistence, failure and
  cleanup paths. A module or test target alone does not prove a working product consumer.
- Accuracy of existing file/API/target references and feasibility of proposed additions.
- Missing foundations or shortcuts that violate the target contract.
- Dependency order, coherent slices, non-goals, and stop conditions.
- Reproducible verification commands, pass criteria, and explicit automated/GPU/manual boundaries.
- Handoff completeness: fixed decisions, implementation discretion, current starting point, and
  evidence for acceptance, without relying on private conversation history or a future reviewer.
- Documentation updates needed for changed contracts or workflows.

Use repo evidence to reject false positives. Do not flag missing template headings as defects
when their information is unnecessary or already clear elsewhere.

## Output

Lead with confirmed findings, ordered by severity, with plan locations, supporting repo evidence,
impact, and a scoped correction. If none are found, say so and state the inspected scope and any
unverified areas. Do not invent findings to satisfy a format.

- **P0/P1:** Wrong public contract, architecture violation, infeasible prerequisites, or a plan
  likely to break the real product path or require a major rewrite.
- **P2:** Missing failure case, validation, doc synchronization, or stop condition affecting execution.
- **P3:** A concrete clarity or handoff gap that does not change the architecture.

For review-and-fix, change only confirmed plan defects, check references and `git diff --check`,
and summarize corrections and remaining blockers. Report checks actually run. A Markdown review
does not require an engine build or authorize code implementation.
