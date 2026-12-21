# Release-Gated `live` Branch Promotion

How `main` integration, Electron desktop installer publishing, and production Web/server deployments stay synchronized so desktop clients are never stranded on an older `kProtocolVersion`.

## Branch Roles

| Branch | Purpose | Updated By |
|---|---|---|
| `main` | Integration branch for reviewed pull requests and CI verification | Pull requests (after required CI checks pass) |
| `live` | Production deployment ref tracked by Web and game-server container stacks | Fast-forwarded strictly by `.github/workflows/release-installers.yml` or `.github/workflows/promote-live.yml` |

Production container stacks track `refs/heads/live` instead of `refs/heads/main`. Merging a protocol-bumping PR into `main` does not flip the live Web/server deployment before matching desktop installers exist.

## 1. Desktop + Protocol Releases (Synchronized Flip)

Follow the [local installer verification guide](LOCAL_RELEASE.md) to build a candidate before promotion. The manual fallback below builds installers on demand.

Whenever a release includes desktop/Electron client changes or bumps `net::kProtocolVersion` (`include/ants_net/protocol.hpp`):

1. Merge the PR(s) and the version bump (`VERSION`, `electron-client/package.json`, `CHANGELOG.md`) into `main`.
2. Dispatch **Release installers** (`.github/workflows/release-installers.yml`) from `main` with `publish: true` and `promote_live: true` (the default when publishing).
3. The workflow builds and tests Windows (NSIS), macOS (DMG + ZIP), and Linux (AppImage) installers first, computes and verifies `SHA256SUMS`, and uploads all installers plus updater manifests (`latest.yml`, `latest-mac.yml`, `latest-linux.yml`) to GitHub Releases.
4. Only **after** the GitHub Release is non-draft and `tools/live_branch_gate.py check-release-assets` confirms every required installer and updater manifest is downloadable does the `publish` job strictly fast-forward `refs/heads/live` (`force=false`) to the exact released commit.
5. Paired with the client protocol-mismatch guard (Issue #205), desktop users immediately receive an in-app **Update & Restart** prompt the moment the production Web/server deployment switches to the new `live` commit.

Setting `publish: false` (default) remains a pure dry-run that never publishes a release and never touches `refs/heads/live`. Setting `publish: true` with `promote_live: false` publishes installers while holding `live` for manual promotion later.

## 2. Non-Protocol Web / Server Hotfixes

For Web-only or server-only fixes that do **not** change `net::kProtocolVersion`:

1. Merge the fix into `main` and wait for required CI checks.
2. Dispatch **Promote live branch** (`.github/workflows/promote-live.yml`) from `main`:
   - Leave `dry_run: true` first to preview the protocol check and fast-forward decision without mutating any ref.
   - Run with `dry_run: false` to fast-forward `refs/heads/live` immediately without waiting for a desktop installer build.
3. **Protocol Safety Gate:** `tools/live_branch_gate.py check-hotfix` compares `kProtocolVersion` in `include/ants_net/protocol.hpp` at current `live` vs `HEAD`. If the protocol version changed, promotion is refused automatically unless `verify_release_tag` points to a published GitHub Release whose installers and updater manifests pass `check-release-assets` (or `allow_protocol_change: true` is explicitly set).
4. **Strict Fast-Forward Only:** Both workflows verify GitHub's compare status is `ahead` (or `live` does not yet exist) and send `force=false` to the Git Refs API — `refs/heads/live` is never force-pushed.
