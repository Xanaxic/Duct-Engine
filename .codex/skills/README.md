# Duct Engine Codex Skills

This directory is the shared source for Duct Engine planning, plan review, and execution skills.
Project rules apply to all models. Choose the workflow by task and contract, not model name.

## Skills

- `duct-engine-plan`: write repo-grounded, industrial-quality implementation plans.
- `duct-engine-plan-review`: review plans for drift, shortcuts, missing constraints, and repo-truth errors.
- `duct-engine-task-executor`: implement a direct scoped task or an approved plan with verification.

An adequate approved plan goes directly to execution. A direct request with unresolved architecture
needs its contract settled first. Handoffs carry fixed decisions, implementation discretion, and
acceptance evidence; a second model is not required for ordinary independent work.

## Install on another machine

Use the repository skills when the agent discovers them. For a client requiring user-level
installation, copy these folders into its local skills directory and refresh those copies after
shared-source updates:

```powershell
$repoSkills = ".codex\skills"
$userSkills = Join-Path $env:USERPROFILE ".codex\skills"
New-Item -ItemType Directory -Force -Path $userSkills | Out-Null
Copy-Item -LiteralPath "$repoSkills\duct-engine-plan" -Destination "$userSkills\duct-engine-plan" -Recurse -Force
Copy-Item -LiteralPath "$repoSkills\duct-engine-plan-review" -Destination "$userSkills\duct-engine-plan-review" -Recurse -Force
Copy-Item -LiteralPath "$repoSkills\duct-engine-task-executor" -Destination "$userSkills\duct-engine-task-executor" -Recurse -Force
```

Avoid maintaining divergent project and user copies of the same skill.
