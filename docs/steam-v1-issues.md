# Steam v1 issue tracking

Use `steam-v1` for remake work, including Studio assets, and `live` for production work.
Keep issues open while their PRs are pending. For partial work use `Refs #123`.
For completed work write `Closes #123`, `Fixes #124` or `Resolves #125` in the PR body.
Repeat the keyword for each local issue.

GitHub closes linked issues automatically on the default branch. After a merge
into `steam-v1`, review each linked issue. If the PR completes the work, apply
the `steam-v1` label, comment with the merged PR number and close the issue
as completed. Leave partial work open.

The former issue closer failed at startup on PR closure (#705). The workflow
was absent from `steam-v1`, so it was removed from `main` as well.

The initial audit matched 36 open issues across 35 merged PRs reviewed.
The remaining Turnstile and CommanderBot requirements moved to #522 and #528.
Only item 9 of #446 moved to #452.
