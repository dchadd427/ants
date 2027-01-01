# Local-only release artifact production and verification

All release artifacts for distribution — Electron desktop installers, standalone game
packages (ZIP, DMG, tar.gz), web distributions, and container images — are built,
verified, and packaged strictly locally on maintainer hardware, then uploaded to
GitHub Releases.

- **GitHub hosts:** source, pull requests, release uploads/downloads, Dependabot,
  and verification/security checks (`CI`, `Quick`, `CodeQL`, code scanning, and branch
  protections, including test-only compilation).
- **GitHub does not produce release artifacts:** `.github/workflows/release-installers.yml`
  and `.github/workflows/release-packages.yml` have no automatic release triggers and
  remain disabled in GitHub Actions so publishing a release never triggers hosted
  artifact compilation or overwrites locally verified uploads.
- **Standalone archive completeness:** Before uploading any standalone package
  (`tools/package_game.py`), verify clean extraction into an empty directory, full
  runtime asset completeness (including required 3D asset packs alongside game data),
  and startup/menu verification from the extracted tree (see Issue #801).

Use a clean checkout of the reviewed release commit. The local command never publishes,
tags, or updates a branch. Only a successful three-platform run is a release candidate.
Windows-only and two-platform runs are useful for testing.

## Immediately after every live deploy

Run `python3 tools/check_live_smoke.py` from the repository root. Require nine
PASS lines and exit code 0 before announcing success. A failure with HTTP 200
can mean invalid JSON or a login challenge in place of the Discord redirect.
HTTP --- means the request could not complete. Both WebSocket upgrades must
return 101. The check starts one short-lived handoff without completing OAuth.
It never prints response bodies or redirect targets.

Deploy the hub with support for Electron's `session_kind` request before shipping
the browser sign-in client. Electron requests a web session at handoff start,
checks the scope at pickup, verifies the new cookie against `/hub/me` and stores
it in the default session. Native clients continue to receive desktop Bearer
tokens. For release testing, compare the code in the desktop dialog with the
browser, cancel once, then sign in and check chat, launch identity, active match
recovery, Map Maker AI, authorized admin access and sign-out. The live smoke
check does not exercise those authenticated actions.

## Prepare the version

Write release notes under a top-level `## Next` section above the newest release.
Preview the bump with `python tools/release.py X.Y.Z "Release title" --dry-run`,
then repeat without `--dry-run`. The command stages and checks all six files before
replacement and rolls back completed replacements on a write or validation failure.
This protects against ordinary errors. An interrupted machine can still require
recovery from Git. Review and commit the changes through the normal PR process.

Run `python tools/check_version_consistency.py` to check VERSION, README.md, the
newest CHANGELOG.md release, electron-client/package.json, both index.html version
labels and the platform_bridge.js fallback. Resolve existing mismatches before bumping.

## Prepare builders

All builders need Python 3.11+ with NumPy and Pillow, Node 22 with npm, CMake,
Ninja, tar, network access for dependencies and enough temporary disk for a full
build. Use trusted builders. Each selected builder receives the tracked source tree.

- Start in an x64 Windows developer shell with MSVC, Git and 7-Zip (`7z`) on PATH.
- For Linux, prepare the default WSL distribution or a Docker image with a POSIX
  shell, a C++ compiler, SDL2 and SDL2_ttf development packages and AppImage
  build dependencies. Set `ANTS_LINUX_BUILD_IMAGE` or pass `--docker-image` for
  Docker. The image must accept `sh -c` as its command.
- For macOS, configure noninteractive SSH and verify the host key separately.
  Provide an SSH alias via `--mac-host` or `ANTS_MAC_BUILD_HOST`. The noninteractive
  shell needs the build tools, Xcode command line tools and universal SDL2 and
  SDL2_ttf libraries discoverable by CMake (set `CMAKE_PREFIX_PATH` if needed).
  Match the architectures and library setup in the manual installer workflow.
  Keep shell startup messages off stdout.

## Build and check

```powershell
python tools/local_release_verify.py --dry-run --linux-mode wsl --mac-host $env:ANTS_MAC_BUILD_HOST
python tools/local_release_verify.py --linux-mode wsl --mac-host $env:ANTS_MAC_BUILD_HOST
```

For Docker replace `--linux-mode wsl` with `--linux-mode docker`. Omit the Linux
option to skip Linux. Leave the Mac option and environment variable unset to skip macOS.
Dry-run checks versions and prints the plan without testing, connecting or building.

The real run rejects tracked changes and uses a single Git archive of HEAD.
Each builder runs the updater test, npm ci and npm test, builds the native Release
target and model packs, then packages with publishing disabled. Smoke checks test
the NSIS archive, extract the AppImage, verify the DMG and test the ZIP. They check
updater versions, packaged assets and the bundled game's `--version` output against
the release and full commit. These checks do not exercise GUI installation or signing.

Each builder generates SHA256SUMS. The coordinator checks transfers and writes a
combined, byte-sorted manifest with LF endings to `dist/<full-commit>/` alongside
the installers, blockmaps and updater manifests. Use `--output` for a fresh location.

## Publish the verified files and promote

1. Confirm the recorded commit is still the intended reviewed main commit. Rebuild
   if the merge changed its SHA. Check for NSIS, AppImage, DMG, ZIP, latest.yml,
   latest-linux.yml and latest-mac.yml. Run `sha256sum -c SHA256SUMS` in the
   output folder from a shell with GNU coreutils.
2. For a new release, from that directory in Bash, set `sha` to the verified full
   commit and `tag` to v followed by VERSION. Check that the tag is unused.
   Run `gh release create "$tag" --target "$sha" --generate-notes ./*`.
   Confirm the tag resolves to the candidate. Download the published files to a
   fresh directory and verify them against the original local manifest.
3. Dispatch **Promote live branch** at the verified tag with `verify_release_tag`
   set to that same tag. Review the dry run before repeating with `dry_run=false`.
   Keep the protocol override off. Stop on any missing asset, failed check or SHA
   discrepancy. See [promotion gates](RELEASE_PROMOTION.md) for branch promotion
   details.
