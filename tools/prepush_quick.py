#!/usr/bin/env python3
"""Run the Quick tier on committed HEAD in an isolated LF checkout."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CHECKS = ("check_version_consistency", "check_hygiene", "check_portable_paths")
SMOKE = ("test_ci_workflow", "test_ci_workflow_private", "test_ci_light",
         "test_version_tools", "test_hygiene", "test_mutant_specs")


def quick(tree):
    def run(*args):
        subprocess.run(args, cwd=tree, check=True)

    for check in CHECKS:
        run(sys.executable, "tools/" + check + ".py")
    run("node", "--version")
    for folder in ("electron-client", "web"):
        for script in sorted((tree / folder).rglob("*.js")):
            if folder == "electron-client" and {"node_modules", "dist"}.intersection(script.relative_to(tree).parts):
                continue
            run("node", "--check", str(script))
    run(sys.executable, "-m", "compileall", "-q", "hub", "tools")
    run(sys.executable, "-c", "import yaml")
    run(sys.executable, "-m", "unittest", *("tests.scripts." + module for module in SMOKE))


def check_commit(source, sha):
    print("Checking committed HEAD", sha, "(local edits excluded)", flush=True)
    with tempfile.TemporaryDirectory() as tmp:
        tree = Path(tmp) / "quick"
        # Share immutable objects, but keep the temporary index and config separate.
        subprocess.run(["git", "clone", "--quiet", "--shared", "--no-checkout", str(source), str(tree)], check=True)
        subprocess.run(["git", "-c", "core.autocrlf=false", "-c", "core.eol=lf",
                        "checkout", "--quiet", "--detach", sha], cwd=tree, check=True)
        quick(tree)


def main():
    if len(sys.argv) == 4 and sys.argv[1] == "--wsl":
        check_commit(sys.argv[2], sys.argv[3])
        return
    sha = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    if sys.platform != "win32":
        check_commit(ROOT, sha)
        return

    # The workflow tests execute Bash scripts and create POSIX symlinks.
    # Resolve HEAD with native Git first. Linked worktrees have Windows-only
    # gitdir pointers, so let Linux Git clone from the common object store.
    common = subprocess.check_output(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"],
                                     cwd=ROOT, text=True).strip()
    source = subprocess.check_output(["wsl.exe", "--cd", common, "--exec", "pwd"], encoding="utf-8").strip()
    subprocess.run(["wsl.exe", "--cd", str(ROOT), "--exec", "python3", "tools/prepush_quick.py",
                    "--wsl", source, sha], check=True)


if __name__ == "__main__":
    try:
        main()
    except (OSError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
