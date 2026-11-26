---
name: lean-verification
description: "Cumadh — user rejected repeated full-matrix verification per slice; use tiered verification (slice light, milestone review blockers-only, full regression at M6)"
metadata:
  node_type: memory
  type: feedback
  originSessionId: c790e5c8-2350-44f5-b238-a1e7964a467c
  modified: 2026-10-03T12:02:06.956Z
---

On 2026-10-03 the user said the per-slice testing (debug+release+Linux Docker+clang+15–25 mutants+benchmarks on every slice and merge, then fix every review follow-up immediately) felt like "repeating ourselves over and over". They approved the tiered policy now in CLAUDE.md "Verification tiers".

**Why:** most serious bugs came from milestone reviews, not per-slice rituals; the repetition cost hours per slice and hit the weekly Opus limit.

**How to apply:** in agent briefs, ask for one Windows config + full ctest once + regression tests per fix; no mutation/Linux/clang/benchmarks unless a perf criterion is touched. Milestone review → blockers only; follow-ups to TECHNICAL_DEBT backlog for the M6 regression pass. Don't drop the milestone review or early review of hard-to-reverse designs — the user accepted the critique that late discovery compounds. Related: [[milestone-gate-exception]]
