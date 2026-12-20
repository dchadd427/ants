# Steam v1 issue tracking

Use `steam-v1` for remake work, including Studio assets, and `live` for production work.
Keep issues open while their PRs are pending. For partial work use `Refs #123`.
For completed work write `Closes #123`, `Fixes #124` or `Resolves #125` in the PR body.
Repeat the keyword for each local issue. Matching ignores case.

GitHub's default-branch closure rule misses merges into `steam-v1`.
The **Close Steam v1 issues** workflow handles those merges without checking out code.
It labels each open issue, records the PR number and closes it as completed.
It skips PR numbers and already closed issues. If a run fails, check the reported
issue and its comments before retrying, since a failed close can leave a comment.

The initial audit matched 36 open issues across 35 merged PRs reviewed.
The remaining Turnstile and CommanderBot requirements moved to #522 and #528.
Only item 9 of #446 moved to #452.
