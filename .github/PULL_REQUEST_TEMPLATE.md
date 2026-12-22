## Summary

<!-- Describe what this pull request changes and why. -->

## Related Issue

<!-- Link related issue(s), e.g. Closes #123, or write "None". -->

## How Was This Tested?

<!-- List the exact build and test commands you ran locally. -->

- [ ] Built cleanly with `-DANTS_WERROR=ON` (zero compiler warnings)
- [ ] Ran `./run_tests.sh --fast`
- [ ] Ran `python3 tools/prepush_quick.py` on the commit being pushed (includes hygiene)
- [ ] Ran `cd electron-client && npm test` (if `electron-client/` changed)

## Contributor Checklist

- [ ] Target branch is `main`, and changes are on a dedicated feature/bugfix branch
- [ ] Added or updated regression tests covering this change (no existing tests weakened or removed)
- [ ] Code, comments, and documentation use American English
- [ ] No edits to shipped library maps (`Original-Ants/Maps/` or `Community-Maps/`)
- [ ] No `Ants.exe`, disassembly/dumps, secrets, `.env`, keys, or local `.db` files included
- [ ] Updated relevant documentation (and `CHANGELOG.md` / protocol version if applicable)
- [ ] Read [CONTRIBUTING.md](../CONTRIBUTING.md); security issues are reported privately via [SECURITY.md](../SECURITY.md)
