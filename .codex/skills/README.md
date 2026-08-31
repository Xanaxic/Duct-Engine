# Duct Engine Codex Skills

This directory mirrors the project-specific Codex skills used for Duct-Engine planning,
plan review, implementation, and review.

## Skills

- `duct-engine-plan`: write repo-grounded, industrial-quality implementation plans.
- `duct-engine-plan-review`: review plans for drift, shortcuts, missing constraints, and repo-truth errors.
- `duct-engine-task-executor`: implement approved Duct-Engine plans while following project docs.
- `duct-review-chain`: run the generic model-agnostic engineering review protocol (code diffs, plans, docs).

## Install on another machine

Copy these skill folders into the local Codex skills directory:

```powershell
$repoSkills = ".codex\skills"
$userSkills = Join-Path $env:USERPROFILE ".codex\skills"
New-Item -ItemType Directory -Force -Path $userSkills | Out-Null
Copy-Item -LiteralPath "$repoSkills\duct-engine-plan" -Destination "$userSkills\duct-engine-plan" -Recurse -Force
Copy-Item -LiteralPath "$repoSkills\duct-engine-plan-review" -Destination "$userSkills\duct-engine-plan-review" -Recurse -Force
Copy-Item -LiteralPath "$repoSkills\duct-engine-task-executor" -Destination "$userSkills\duct-engine-task-executor" -Recurse -Force
Copy-Item -LiteralPath "$repoSkills\duct-review-chain" -Destination "$userSkills\duct-review-chain" -Recurse -Force
```

The repo copy is the shared source. The user-level copy is what Codex discovers for normal use.
