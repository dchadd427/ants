#!/usr/bin/env bash
# Decides whether a pull request needs all of CI or only the light checks (the first job of .github/workflows/ci.yml, `changes`). Tested by tests/scripts/test_ci_light.py.
#
#   EVENT=pull_request BASE_REF=<base branch name> BASE_SHA=<commit> HEAD_SHA=<commit> tools/ci_light.sh
#
# The decision is `light=true` when EVERY file that the pull request changes (git diff against the merge base of its head and its base, renames taken apart so that both names count) is:
#   web/**                      the pages of the site
#   docs/**                     the documents
#   electron-client/**          the Electron desktop/web client and its JS tests
#   hub/**                      the Python chat and login hub
#   CHANGELOG.md, README.md
#   tests/data/*_mutants.json   the lists of mutants (a file in a folder below tests/data is not one)
#   tests/scripts/test_web_*, tests/scripts/web_*      the tests of the pages and their checks (a file in a folder below tests/scripts is not one)
#   tests/scripts/test_hub_*, tests/scripts/hub_*      the tests and helpers of the hub (a file in a folder below tests/scripts is not one)
# Anything else makes it `full` (`light=false`, `skip_web=false`): VERSION, CMakeLists.txt, cmake/, src/, include/, tools/, docker/, the build and deploy files, .github/, third_party/,
# Community-Maps/, Original-Ants/, run_tests.*, the C++ tests, the other tests of tests/scripts (the macOS job runs most of them and the shell suites), and every path not listed. Unknown is full.
# A run that is not a pull request (a push to main, a merge_group batch, a manual run), a commit that is not a full commit id, a history without a merge base with the base, a failing git, a base
# branch that is not named in a plain form (BASE_REF empty or with a character that a branch name of this repository does not use), and a pull request with no changed file are full too.
#
# When `light=true`, `skip_web=true` additionally holds if NO changed file touches `web/**`, `tests/scripts/test_web_*`, or `tests/scripts/web_*` (so a PR touching only docs/, hub/, or
# electron-client/ skips the Emscripten WASM build too, while a PR touching web/ still runs Web (Emscripten)). Whenever `light=false`, `skip_web=false`.
#
# The base is the pull request's own: the commit that its base branch is at in the run (the workflow passes github.event.pull_request.base.sha), whatever that branch is.
# A pull request that gets another base branch is judged again: the workflow's `pull_request` trigger has the type `edited`, which a change of base is one of, and the run that starts has the new base commit.
#
# Light means: the C++ legs (Linux ctest/scripts, macOS, and Windows) have nothing to build, while the Linux python tests always run and all four required check names still report. Those skipped
# legs build the game and run the C++ tests (ctest, on all three systems), the tool self-tests, the E2E runner and the start script's suite: none of them reads a file of the light kinds.
# Pushes to main, merge_group batches, and manual runs always run every check in full.
# The decision and every changed file are printed (the paths in a quoted form, so that no line of the log can begin with a workflow command), and `light=true|false` and `skip_web=true|false` are
# appended to the file that GITHUB_OUTPUT names. The commit ids come from the environment (never from an argument or a command line built from text of the pull request); the exit status is 0
# whatever the decision.
set -u

finish() {      # finish LIGHT SKIP_WEB REASON
    echo
    if [ "$1" = true ]; then
        echo "decision: LIGHT (skip_web=$2; $3)"
    else
        echo "decision: full checks ($3)"
    fi
    if [ -n "${GITHUB_OUTPUT:-}" ]; then
        echo "light=$1" >> "$GITHUB_OUTPUT"
        echo "skip_web=$2" >> "$GITHUB_OUTPUT"
    fi
    exit 0
}

is_light() {    # is_light PATH: 0 when the path is one of the light kinds
    case "$1" in
        web/* | docs/* | electron-client/* | hub/*) return 0 ;;
        CHANGELOG.md | README.md) return 0 ;;
        tests/data/*/*) return 1 ;;
        tests/data/*_mutants.json) return 0 ;;
        tests/scripts/*/*) return 1 ;;
        tests/scripts/test_web_* | tests/scripts/web_* | tests/scripts/test_hub_* | tests/scripts/hub_*) return 0 ;;
    esac
    return 1
}

needs_web() {   # needs_web PATH: 0 when a light path touches web pages or their tests
    case "$1" in
        web/* | tests/scripts/test_web_* | tests/scripts/web_*) return 0 ;;
    esac
    return 1
}

# The characters of the two patterns below are listed, not given as ranges: in the old bash of macOS (3.2) a range follows the collation of the locale, and in a CI run a commit id of
# capitals (A to E) and digits was taken for one.
is_commit_id() {    # a full lower case commit id: 40 hexadecimal digits (so that it can never be taken for an option)
    case "$1" in
        "" | *[!0123456789abcdef]*) return 1 ;;
    esac
    [ "${#1}" -eq 40 ]
}

check_changes() {   # check_changes LABEL MERGE_BASE: prints the files that the head changes against the merge base, and adds them to the totals
    local label="$1" at="$2" path light=0 full=0 web=0
    # --ignore-submodules=none: git diff obeys diff.ignoreSubmodules and `ignore = all` in .gitmodules, which would leave a bumped submodule out of the list (a document and a submodule bump came out light)
    git diff --name-only --no-renames --ignore-submodules=none -z "$at" "$head" -- > "$list" 2> /dev/null || finish false false "git could not list the changed files"
    echo "$label: ${at:0:12} (merge base) .. ${head:0:12} (head)"
    while IFS= read -r -d '' path; do
        if is_light "$path"; then
            light=$((light + 1))
            needs_web "$path" && web=$((web + 1))
            [ "$light" -le 150 ] && printf '  %-5s %q\n' light "$path"
        else
            full=$((full + 1))
            [ "$full" -le 150 ] && printf '  %-5s %q\n' FULL "$path"
        fi
    done < "$list"
    [ "$light" -gt 150 ] && echo "  ... and $((light - 150)) more light files (not shown)"
    [ "$full" -gt 150 ] && echo "  ... and $((full - 150)) more files that need the full checks (not shown)"
    echo "changed files: $((light + full)) ($light light, $full that need the full checks)"
    total_light=$((total_light + light))
    total_full=$((total_full + full))
    total_web=$((total_web + web))
}

if [ "${EVENT:-}" != pull_request ]; then
    finish false false "not a pull request: the light checks are for pull requests only"
fi
case "${BASE_REF:-}" in
    "" | *[!ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._/-]*) finish false false "the base branch of the pull request is not named in a plain form" ;;
esac
base="${BASE_SHA:-}"
head="${HEAD_SHA:-}"
if ! is_commit_id "$base" || ! is_commit_id "$head"; then
    finish false false "the base or the head of the pull request is not a full commit id"
fi
merge_base=$(git merge-base "$base" "$head" 2> /dev/null) || finish false false "no merge base of the pull request and its base (is the history complete?)"
list=$(mktemp) || finish false false "no temporary file"
trap 'rm -f "$list"' EXIT

total_light=0
total_full=0
total_web=0
check_changes "pull request" "$merge_base"

if [ $((total_light + total_full)) -eq 0 ]; then
    finish false false "no changed file was found"
elif [ "$total_full" -gt 0 ]; then
    finish false false "$total_full changed file(s) need the full checks"
fi
if [ "$total_web" -gt 0 ]; then
    finish true false "every changed file is a web page, document, electron-client, hub, mutant list, or web/hub test (web changed)"
fi
finish true true "every changed file is a document, electron-client, hub, mutant list, or hub test (no web or C++ files changed)"
