## What and why

<!-- What the change does and why. Link the issue it closes: "Closes #123". -->

## Kind

<!-- Tick one or more; the labels follow from these and from the files changed. -->

- [ ] Bug fix
- [ ] Improvement
- [ ] Research (a finding about the original, docs/ or decomp/)
- [ ] Documentation
- [ ] Build, packaging or CI

## Tested on

<!-- Systems and renderers you ran it on, and the disc edition if it matters. -->

## Checks

- [ ] `.github/scripts/check_redaction.sh` passes (no game data, no personal paths), and no dancer, stage or song name is added anywhere (names come from the disc or a mod)
- [ ] `make test-nodata` passes (and the full suite, if you have a disc: `.claude/docs/engine/TESTING.md`)
- [ ] Findings and behaviour changes are documented in `docs/` (established facts, inferred ones marked as such, no history) and `tools/dev/check_doc_links.py` passes
- [ ] The original's behaviour is still the default; enhancements are settings
