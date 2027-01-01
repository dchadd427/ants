# Release-Gated `live` Branch Promotion

How `main` integration, Electron desktop installer publishing, and production Web/server deployments stay synchronized so desktop clients are never stranded on an older `kProtocolVersion`.

## Branch Roles

| Branch | Purpose | Updated By |
|---|---|---|
| `main` | Integration branch for reviewed pull requests and CI verification | Pull requests (after required CI checks pass) |
| `live` | Production deployment ref tracked by Web and game-server container stacks | Fast-forwarded strictly by `.github/workflows/release-installers.yml` or `.github/workflows/promote-live.yml` |

Production container stacks track `refs/heads/live` instead of `refs/heads/main`. Merging a protocol-bumping PR into `main` does not flip the live Web/server deployment before matching desktop installers exist.

## 1. Desktop + Protocol Releases (Synchronized Flip)

All release artifacts for distribution (Electron installers, standalone packages, web distributions, and container images) are built and verified locally on maintainer hardware per the [local release guide](LOCAL_RELEASE.md). Hosted release-build workflows (`release-installers.yml`, `release-packages.yml`) remain disabled in GitHub Actions so GitHub hosts only uploads, downloads, Dependabot, and verification/security checks (`CI`, `Quick`, `CodeQL`).

Whenever a release includes desktop/Electron client changes or bumps `net::kProtocolVersion` (`include/ants_net/protocol.hpp`):

1. Merge the PR(s) and the six-file version bump (`VERSION`, `README.md`, `CHANGELOG.md`, `electron-client/package.json`, `electron-client/renderer/index.html`, `electron-client/renderer/platform_bridge.js`) into `main`.
2. Build and verify Windows (NSIS), macOS (DMG + ZIP), and Linux (AppImage) installers (plus any standalone packages with clean-extraction asset checks per Issue #801) locally from the exact reviewed commit, verify `SHA256SUMS`, and upload them to a Draft GitHub Release on `dchadd427/ants`.
3. Flip the GitHub Release live and verify with `tools/live_branch_gate.py check-release-assets` that every required installer and updater manifest (`latest.yml`, `latest-mac.yml`, `latest-linux.yml`) is publicly downloadable.
4. Dispatch **Promote live branch** (`.github/workflows/promote-live.yml`) with `verify_release_tag` set to the published tag (first `dry_run: true`, then `dry_run: false`) to fast-forward `refs/heads/live` (`force=false`) to the exact released commit.
5. Paired with the client protocol-mismatch guard (Issue #205), desktop users immediately receive an in-app **Update & Restart** prompt the moment the production Web/server deployment switches to the new `live` commit.

## 2. Non-Protocol Web / Server Hotfixes

For Web-only or server-only fixes that do **not** change `net::kProtocolVersion`:

1. Merge the fix into `main` and wait for required CI checks.
2. Dispatch **Promote live branch** (`.github/workflows/promote-live.yml`) from `main`:
   - Leave `dry_run: true` first to preview the protocol check and fast-forward decision without mutating any ref.
   - Run with `dry_run: false` to fast-forward `refs/heads/live` immediately without waiting for a desktop installer build.
3. **Protocol Safety Gate:** `tools/live_branch_gate.py check-hotfix` compares `kProtocolVersion` in `include/ants_net/protocol.hpp` at current `live` vs `HEAD`. If the protocol version changed, promotion is refused automatically unless `verify_release_tag` points to a published GitHub Release whose installers and updater manifests pass `check-release-assets` (or `allow_protocol_change: true` is explicitly set).
4. **Strict Fast-Forward Only:** Both workflows verify GitHub's compare status is `ahead` (or `live` does not yet exist) and send `force=false` to the Git Refs API — `refs/heads/live` is never force-pushed.
