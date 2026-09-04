---
name: duct-engine-plan
description: Draft or update repo-grounded Duct Engine implementation plans, batch specs, and execution handoffs. Use for requested planning or unresolved architecture that needs a written contract; a bounded fix or execution of an adequate approved plan does not require replanning.
---

# Duct Engine Plan

Produce a plan an implementer can execute and a reviewer can verify. Detail depends on the
task's contracts and handoff needs, not the model's name. User instructions and the repository's
`AGENTS.md` govern scope, authority, required context, and engineering constraints.

## Ground the Plan

- Read the task, `AGENTS.md`, and the context it requires. For a continuation, read the active
  plan and nearby decisions that affect this batch. Reuse current context rather than rereading it.
- Inspect the intended checkout and dirty state. Prefer CodeGraph for indexed code; use scoped
  reads for documents, configuration, or gaps. Verify referenced APIs, targets, and tests.
- Distinguish existing code, proposed additions, and historical guidance. A planned API may be
  specified, but must not be presented as existing. Source establishes implementation reality;
  approved contracts establish the target behavior.
- Trace the product entry, owner, and relevant failure path for architecture or workflow changes.
  Identify missing foundations before committing the plan to a sequence.

## Plan Content

Use the structure that makes the task executable. Cover relevant items, without filling empty
sections for unrelated concerns:

- Goal, scope, non-goals, current evidence, and approved decisions.
- Real entry path and owner; dependencies and public contracts affected.
- Identity, persistence/versioning, state/lifetime, errors and cleanup where applicable.
- Coherent implementation slices, target files, dependency order, and observable exit criteria.
- Verification commands and expected behavior; distinguish automated, GPU, and manual gates.
- Necessary documentation changes, remaining decisions, and stop conditions.

For a small plan, these can be a short list. For cross-session or multi-model execution, add a
self-contained handoff in the same plan rather than a second competing specification:

| Handoff field | Required information |
|---|---|
| Starting point | Checkout/branch and relevant source state; existing unrelated edits |
| Deliverable and boundary | What must work, allowed scope, and explicitly excluded work |
| Fixed contract | Decided behavior, owners, invariants, and authoritative references |
| Implementation discretion | Details the executor may choose without reopening decisions |
| Order and prerequisites | Dependency-sensitive steps and verified file/API/target pointers |
| Stop conditions | Missing contract, stale assumptions affecting behavior, scope expansion, required user decisions |
| Proof and acceptance | Commands/scenarios, pass criteria, required human gates, and reviewer if assigned |

Keep the handoff sufficient without access to this conversation. The implementer must revalidate
current facts on arrival. Do not require approval for harmless reference corrections; changes to
contract or scope require the appropriate decision. If no reviewer is assigned, do not invent one.

## Delivery

- If asked to save a plan, follow `docs/README.md`, edit the Markdown, and link it. Advice-only
  requests can be answered inline. Preserve a requested format when it serves the task.
- Before delivery, walk the sequence for missing prerequisites, contract ambiguity, and proof
  gaps. Test whether another implementer can act without inventing product decisions.
- A plan-only request ends at the plan. If implementation is already authorized and the contract
  is settled, proceed within scope; writing a plan does not create an extra approval gate.
- For docs-only planning, check content, references, and the diff. Do not run an engine build
  unless implementation verification is part of the request or an applicable gate requires it.
