---
name: duct-review-chain
description: Run a staged Duct-Engine multi-agent engineering review chain for current code changes. Use when the user asks for multi-round subagent review, industrial/production-quality review, engineering-quality hardening, Duct-Engine review with model sequence control, or review that must validate findings before editing. Especially relevant for current working-tree diffs in D:\Projects\Duct-Engine and requests mentioning copilot-instructions, agent-coding-guidelines, industrialization, engineering quality, GCC/Clang/Linux portability, or avoiding over-defensive/redundant code.
---

# Duct Review Chain

## Purpose

Run a disciplined multi-agent review chain for Duct-Engine changes. Subagents review only; the main agent verifies every finding against the repo before making minimal fixes.

## Required Context

Before spawning reviewers, read:

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md` if non-empty
4. Relevant touched architecture/engineering docs, especially files under `docs/architecture/` and `docs/engineering/`
5. `git status --short` and a scoped `git diff`

Each subagent prompt must explicitly require reading `.github/copilot-instructions.md` and `docs/engineering/agent-coding-guidelines.md` before reviewing.

## Review Sequence

Run reviewers serially in this order:

| Round | Model | Effort | Role |
|---|---|---|---|
| 1 | `gpt-5.5` | `high` | Broad first-pass review |
| 2 | `gpt-5.5` | `xhigh` | Deep review after round 1 fixes |
| 3 | `gpt-5.4` | `xhigh` | Deep review with a different frontier model |
| 4 | `gpt-5.3-codex-spark` | `xhigh` | Final independent coding-focused deep review |

Do not use `gpt-5.2 xhigh` in the default chain. It has been too timeout-prone for this workflow
and should only be used again if the user explicitly requests it for a specific task.

Do not run later rounds until findings from the current round have been evaluated and any confirmed fixes have been applied and verified.

## Subagent Contract

Tell every reviewer:

- Do not edit files.
- Read the required context docs first.
- Review the current working-tree diff only.
- Prioritize real bugs, regressions, portability failures, build/CI fragility, architecture/layer violations, public-contract drift, missing tests, and over-defensive or redundant code.
- Avoid broad refactors, style-only churn, or speculative hardening.
- Return findings first, ordered by severity, with file/line references and concrete reasoning.
- Say `No findings.` when there are no actionable issues, plus at most one residual-risk sentence.

Use a prompt shaped like:

```text
You are review round <N> for Duct-Engine current uncommitted changes in D:\Projects\Duct-Engine. Do not edit files. First read and follow .github/copilot-instructions.md and docs/engineering/agent-coding-guidelines.md; also inspect relevant docs touched by the diff.

Review for industrial/production-quality engine standards, cross-platform C++20 portability, build/CI correctness, minimality, and absence of over-defensive/redundant code.

Context from prior validation/fixes: <brief factual summary only>.

Return actionable findings only, ordered by severity, with file/line references and concrete reasoning. If no findings, say "No findings." and one residual-risk sentence. Do not suggest broad refactors or style-only churn.
```

## Main-Agent Handling

For each finding:

1. Verify it against the actual repo, build files, tests, docs, and current diff.
2. Classify it as confirmed, false positive, duplicate, or commit/staging risk.
3. Fix only confirmed issues with the smallest coherent patch.
4. Prefer removing redundant defensive glue over adding new abstractions.
5. Avoid hiding warnings with broad suppressions; if a local suppression is truly required, scope it tightly and document why in nearby code only when necessary.
6. Re-run targeted verification after fixes, then continue to the next round.

Treat untracked files referenced by docs as a commit/staging blocker. Do not stage or commit unless the user explicitly asks, but report the blocker clearly.

## Verification

Choose verification proportional to the touched surface:

- Always run `git diff --check`.
- For cross-platform, CMake, vcpkg, warning, compiler, or test changes, prefer:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both -Distro Ubuntu-Duct
```

- For Windows-local runtime/build-sensitive changes, prefer watchdog-wrapped NMake commands from `.github/copilot-instructions.md`.
- If verification cannot run, state exactly why and keep the residual risk explicit.

## Timeout Policy

If a subagent round times out, wait once more. If it still does not return, close it and retry the same round once with the same model/effort. If the retry also times out, stop and report that the requested review chain is incomplete; do not pretend the round passed. Ask before substituting a different model.
