## What and why

<!-- What the change does and the reason for it. Link the issue it closes. -->

## Checklist

- [ ] One concern; a reformat, if any, is in a commit of its own.
- [ ] The checks for what the change touches pass (see CONTRIBUTING.md, Checks).
- [ ] A fixed bug has a test that fails without the fix.
- [ ] A user-visible change has an entry under Unreleased in CHANGELOG.md (added at the top if there is none), marked **Breaking** if it changes a public signature, an `mk_status` value or a result.
- [ ] If results move: `MKI_BEHAVIOR_VERSION` is bumped and the golden fixtures, baselines and `bench/system_fingerprints.tsv` are re-recorded.
- [ ] Generated files are regenerated, not edited by hand.
