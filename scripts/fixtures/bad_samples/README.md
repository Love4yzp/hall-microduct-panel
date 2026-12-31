# Bad-Sample Fixtures (`scripts/fixtures/bad_samples/`)

Minimal, intentionally broken inputs kept as regression fixtures ("案发现场").
Every file here MUST trigger a red light in `scripts/test_bad_samples.py`, which
runs as part of `scripts/dev_check.py`.

## When to add a fixture here

- **1× redline**: hardware safety, data loss, release drift, credential/secret leak,
  or unconfirmed operator/visitor hardware prompt.
- **2–3× recurring friction**: the same mistake repeated across sessions
  (layout/font drift, hardcoded i18n text, boundary imports, ignored command results).
- **Do not add** for exploratory prototypes, unsettled aesthetics, or one-off experiments.

## 4-step workflow

1. Before fixing the bug, save the minimal failing input/snippet here.
2. Add a test in `scripts/test_bad_samples.py` (or the domain's `scripts/test_*.py`)
   proving the validator fails on this fixture with an actionable message (`where + expected + fix`).
3. Fix the real code and confirm `python3 scripts/dev_check.py --skip-build` is green.
4. Keep the bad sample permanently so the same root cause cannot regress silently.
