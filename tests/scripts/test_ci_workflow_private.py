#!/usr/bin/env python3
"""Tests of the GitHub-hosted quick workflow (.github/workflows/quick.yml), the Docker images job (`web_images` in .github/workflows/ci.yml), the suite table of ./run_tests.sh,
the desktop release installers workflow (.github/workflows/release-installers.yml), and repository-wide GitHub Actions security invariants (zero self-hosted runners, pinned actions,
read-only permissions, persist-credentials: false). Run by ./run_tests.sh --fast and by CI.

The five platform checks, matrix legs, aggregates, and light checks of .github/workflows/ci.yml are held by tests/scripts/test_ci_workflow.py; .github/workflows/release-packages.yml is
held by tests/scripts/test_release_packages_workflow.py.
"""
import glob
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ci_workflow as ci  # noqa: E402
from ci_workflow import Workflow, checkouts_that_keep_credentials, read  # noqa: E402

FULL = Workflow(os.path.join(REPO, ".github", "workflows", "ci.yml"))
CODEQL = Workflow(os.path.join(REPO, ".github", "workflows", "codeql.yml"))
QUICK = Workflow(os.path.join(REPO, ".github", "workflows", "quick.yml"))
PROMOTE_LIVE = Workflow(os.path.join(REPO, ".github", "workflows", "promote-live.yml"))
INSTALLERS = Workflow(os.path.join(REPO, ".github", "workflows", "release-installers.yml"))
PACKAGES = Workflow(os.path.join(REPO, ".github", "workflows", "release-packages.yml"))
STEAM_ISSUES = Workflow(os.path.join(REPO, ".github", "workflows", "close-steam-v1-issues.yml"))
ALL_WORKFLOWS = (FULL, CODEQL, QUICK, PROMOTE_LIVE, INSTALLERS, PACKAGES, STEAM_ISSUES)
yaml = ci.yaml

DEFAULT_SUITE_LIMIT = 900
QUICK_SMOKE_STEP = "python3 -m unittest tests.scripts.test_ci_workflow tests.scripts.test_ci_workflow_private tests.scripts.test_ci_light tests.scripts.test_version_tools tests.scripts.test_hygiene tests.scripts.test_mutant_specs"
DOCKER_JOBS = ("web_images", "image_files")


def triggers_of(doc):
    return doc.get("on", doc.get(True))                                              # (PyYAML reads the key `on` as the boolean)


def code_lines(workflow, job):
    return [l for l in workflow.job_block(job) if not l.lstrip().startswith("#")]


def step_named(workflow, job, name):
    return next(s for s in workflow.steps_of(job) if s[0] == "      - name: " + name)


def suite_table():
    """[(ID, QUICK, command, resources)] of the table of ./run_tests.sh (tests/suites_server.sh with it); a command that is a function of the script is the function's text"""
    script = read(os.path.join(REPO, "scripts", "run_tests.sh"))
    rows = []
    for line in (script + "\n" + read(os.path.join(REPO, "tests", "suites_server.sh"))).splitlines():
        if re.match(r'^\s*suite\s+"', line):
            words = shlex.split(line.strip())
            command = words[7]
            if re.fullmatch(r"run_[a-z_]+_suite", command):
                command = ci.function_of(script, command)
            rows.append((words[1], words[3] == "1", command, words[8] if len(words) > 8 else ""))
    return rows


def registered_tests():
    """{name: (program, [arguments])} of every add_test of the CMake files of the tree (not the E2E runner's own project, which ./run_tests.sh runs as a program)"""
    found = {}
    for path in [os.path.join(REPO, "CMakeLists.txt")] + sorted(glob.glob(os.path.join(REPO, "tests", "test_*", "CMakeLists.txt"))) + sorted(glob.glob(os.path.join(REPO, "cmake", "*.cmake"))):
        for name, command in re.findall(r"(?m)^\s*add_test\(NAME (\S+) COMMAND ([^)]+)\)", read(path)):
            words = command.split()
            found[name] = (words[0], words[1:])
    return found


def problems_of_the_table(rows, tests, server_parts):
    """What a full run of ./run_tests.sh does not run, or runs twice, as sentences."""
    problems = []
    commands = [command for _, _, command, _ in rows]

    def running(program):
        return [c for c in commands if re.search(r"/%s\b(?![./-])" % re.escape(program), c)]

    for name, (program, args) in sorted(tests.items()):
        suites = running(program)
        if not suites:
            problems.append("%s: no suite of the table runs %s" % (name, program))
        elif args == ["--all"]:                                                      # (both halves: the quick one with no option and the long one)
            if not (any(re.search(r'/%s"?\s*$' % program, c) for c in suites) and any(re.search(r"--(big|whole-matches)\b", c) for c in suites) and len(suites) == 2):
                problems.append("%s: --all is the program's quick part and its long part, each once: %s" % (name, suites))
        elif args and not any(" ".join(args) in c for c in suites):
            problems.append("%s: no suite runs %s %s" % (name, program, " ".join(args)))
    for part in server_parts:
        if sum(bool(re.search(r'test_ants_server\.sh"? --part %s\b' % part, c)) for c in commands) != 1:
            problems.append("the part %s of the server's script is not in the table once" % part)
    once = {"the start script's suite": r"test_start_game\.sh", "the E2E runner": r"e2e_runner \$E2E_ARGS", "the sweep's self-test": r'map_sweep"? --selftest', "the sweep of the players' maps": r'map_sweep"? Community-Maps',
            "the players' maps' rule": r"community_maps\.py verify", "bot_arena's self-test": r'bot_arena"? --selftest', "replay_tool's self-test": r'replay_tool"? --selftest', "lvl_tool's self-test": r'lvl_tool"? --selftest',
            "the python tests": r"run_python_tests\.py", "the version check": r"check_version_consistency\.py"}
    once.update({"the server's check " + os.path.basename(p): re.escape(os.path.basename(p)) for p in glob.glob(os.path.join(REPO, "tests", "scripts", "*_server_check.py"))})
    for what, pattern in sorted(once.items()):
        count = sum(bool(re.search(pattern, c)) for c in commands)
        if count != 1:
            problems.append("%s: in %d suites of the table" % (what, count))
    python = [c for c in commands if "run_python_tests.py" in c]
    if python and re.search(r"--(only|shard|skip-linux-only)\b", python[0]):
        problems.append("the python tests of the table are not all of them: " + python[0])
    for command in sorted(set(c for c in commands if commands.count(c) > 1)):
        problems.append("a suite is in the table twice: " + command)
    return problems


class NoSelfHostedRunners(unittest.TestCase):
    """Public repository security invariant: every workflow runs exclusively on GitHub-hosted runners, with pinned actions and non-persisted checkouts."""

    def test_the_workflows_are_these_and_none_uses_a_self_hosted_runner(self):
        self.assertEqual(sorted(os.listdir(os.path.join(REPO, ".github", "workflows"))),
                         ["ci.yml", "close-steam-v1-issues.yml", "codeql.yml", "promote-live.yml", "quick.yml", "release-installers.yml", "release-packages.yml"])
        for workflow in ALL_WORKFLOWS:
            self.assertTrue(workflow.exists, workflow.path)
            self.assertNotIn("self-hosted", workflow.code().lower(), workflow.path)
            self.assertNotIn("ants-ci", workflow.code().lower(), workflow.path)
            self.assertNotIn("dry_run.sh", workflow.code(), workflow.path)
            if yaml:
                for job_id, job in workflow.doc["jobs"].items():
                    runs_on = job.get("runs-on")
                    self.assertIsInstance(runs_on, str, "%s.%s must use a single GitHub-hosted runner label, not a list" % (workflow.path, job_id))
                    self.assertNotIn("self-hosted", runs_on.lower(), "%s.%s" % (workflow.path, job_id))

    def test_every_action_across_all_workflows_is_pinned_to_a_commit_with_release_comment(self):
        by_release = {}
        for workflow in ALL_WORKFLOWS:
            lines = [l for l in workflow.text.splitlines() if re.match(r"^\s+(- )?uses: ", l)]
            self.assertGreaterEqual(len(lines), 1, workflow.path)
            self.assertEqual(len(re.findall(r"uses: ", workflow.text)), len(lines), workflow.path)
            for line in lines:
                self.assertRegex(line.strip(), r"^(- )?uses: [A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+(?:/[A-Za-z0-9_.-]+)?@[0-9a-f]{40} # v\d+(\.\d+){0,2}$",
                                 "%s: unpinned action or missing release comment: %s" % (workflow.path, line.strip()))
                action, commit, release = re.search(r"uses: ([^@\s]+)@([0-9a-f]{40}) # (\S+)", line).groups()
                by_release.setdefault((action, release), set()).add(commit)
            self.assertEqual(checkouts_that_keep_credentials(workflow.text), [], workflow.path)
        for key, commits in by_release.items():
            self.assertEqual(len(commits), 1, "one release of %s, two commits: %s" % (key, sorted(commits)))


class TheQuickWorkflow(unittest.TestCase):
    """The quick tier (.github/workflows/quick.yml): fast smoke, hygiene, version, syntax, and workflow checks on GitHub-hosted ubuntu-24.04 for pull requests and merge queue batches."""

    def test_job_runner_triggers_and_security(self):
        self.assertEqual(QUICK.job_ids(), ["quick"])
        block = "\n".join(code_lines(QUICK, "quick"))
        self.assertIn("    name: Quick tier\n", "\n".join(QUICK.job_block("quick")) + "\n")
        self.assertEqual([l for l in QUICK.job_block("quick") if l.startswith("    runs-on:")], ["    runs-on: ubuntu-24.04"])
        timeout = next(int(m.group(1)) for l in QUICK.job_block("quick") for m in [re.match(r"^    timeout-minutes: (\d+)$", l)] if m)
        self.assertLessEqual(timeout, 15, "Quick tier must stay a fast check, not a 40-minute duplicate C++ run")
        self.assertRegex(QUICK.head(), r"(?m)^on:\n  pull_request:\n(?:    #.*\n)*    types: \[opened, synchronize, reopened, ready_for_review\]\n  merge_group:\n")
        self.assertIn("group: quick-${{ github.workflow }}-${{ github.event.pull_request.number || github.ref }}\n", QUICK.text)
        self.assertIn("cancel-in-progress: true\n", QUICK.text)
        self.assertRegex(QUICK.text, r"(?m)^permissions:\n  contents: read\n")
        self.assertNotIn("write", re.findall(r"(?m)^\s+(?:actions|contents|pull-requests|issues|packages|id-token|checks|statuses|deployments): (read|write)$", QUICK.text))
        for word in ("secrets.", "vars.", "webhook", "deploy", "self-hosted"):
            self.assertNotIn(word, QUICK.code().lower())
        self.assertIn("persist-credentials: false", block)
        for package in ("cmake", "ninja-build", "libfreetype-dev", "libharfbuzz-dev", "python3-yaml"):
            self.assertRegex(block, r"apt-get install [^\n]* %s\b" % package)
        self.assertNotIn("./run_tests.sh", block, "Quick tier must stay a fast check and not run the heavy C++ + Python ./run_tests.sh matrix of ci.yml")
        self.assertNotIn("CMAKE_GENERATOR", block)

    def test_heavy_ci_is_manual_workflow_dispatch_while_quick_gates_pull_requests(self):
        self.assertRegex(FULL.head(), r"(?m)^on:\n(?:  #.*\n)*  workflow_dispatch:\n\n")
        for automatic in ("pull_request:", "pull_request_target:", "merge_group:", "push:", "schedule:", "workflow_run:"):
            self.assertNotRegex(FULL.head(), r"(?m)^  " + re.escape(automatic))
        if yaml:
            full_on = triggers_of(FULL.doc)
            self.assertEqual(set(full_on), {"workflow_dispatch"})
            self.assertIsNone(full_on["workflow_dispatch"])
            quick_on = triggers_of(QUICK.doc)
            self.assertEqual(set(quick_on), {"pull_request", "merge_group"})

    def test_local_quick_matches_workflow_checks(self):
        from tools import prepush_quick
        hygiene = "\n".join(step_named(QUICK, "quick", "Repository hygiene, version consistency, and portable paths"))
        self.assertEqual(re.findall(r"python3 tools/(\w+)\.py", hygiene), list(prepush_quick.CHECKS))
        self.assertEqual(QUICK_SMOKE_STEP.split()[3:], ["tests.scripts." + name for name in prepush_quick.SMOKE])

    def test_quick_runs_fast_hygiene_syntax_and_workflow_smoke_checks(self):
        hygiene = "\n".join(step_named(QUICK, "quick", "Repository hygiene, version consistency, and portable paths"))
        for needle in ("python3 tools/check_version_consistency.py || status=1", "python3 tools/check_hygiene.py || status=1", "python3 tools/check_portable_paths.py || status=1"):
            self.assertIn(needle, hygiene)
        syntax = "\n".join(step_named(QUICK, "quick", "Fast Electron, Web JS, and Python syntax checks"))
        self.assertIn("electron-client", syntax)
        self.assertIn("node --check", syntax)
        self.assertIn("python3 -m compileall -q hub tools", syntax)
        smoke = "\n".join(step_named(QUICK, "quick", "Lightweight workflow, version, hygiene, and mutant-spec smoke tests"))
        self.assertIn("run: " + QUICK_SMOKE_STEP, smoke)

    @unittest.skipUnless(yaml, "PyYAML is needed")
    def test_no_failure_is_swallowed_in_quick_workflow(self):
        self.assertEqual(ci.problems_of_swallowed_failures(QUICK.doc, {}), [])
        self.assertNotIn("continue-on-error", QUICK.text)
        for old, new, word in (
                ("        run: " + QUICK_SMOKE_STEP + "\n", "        run: " + QUICK_SMOKE_STEP + " || true\n", "quick: 'Lightweight workflow"),
                ("      - name: Lightweight workflow, version, hygiene, and mutant-spec smoke tests\n",
                 "      - name: Lightweight workflow, version, hygiene, and mutant-spec smoke tests\n        continue-on-error: true\n", "quick: 'Lightweight workflow")):
            with self.subTest(word):
                doc = yaml.safe_load(QUICK.text.replace(old, new, 1))
                problems = ci.problems_of_swallowed_failures(doc, {})
                self.assertTrue(any(p.startswith(word) for p in problems), (word, problems))


class TheRunTestsTable(unittest.TestCase):
    """The table of ./run_tests.sh covers every CMake-registered test and every script suite once, with sufficient per-suite time limits."""

    def test_the_table_of_run_tests_runs_every_registered_test_and_every_script_suite_once(self):
        tests = registered_tests()
        self.assertGreater(len(tests), 120)
        parts = subprocess.run(["bash", os.path.join(REPO, "tests", "scripts", "test_ants_server.sh"), "--list-parts"], capture_output=True, text=True).stdout.split()
        self.assertGreaterEqual(len(parts), 6)
        self.assertEqual(problems_of_the_table(suite_table(), tests, parts), [])

    def test_no_suite_that_ctest_ran_has_less_time_than_it_had_there_and_the_ones_that_take_long_have_more(self):
        given = DEFAULT_SUITE_LIMIT
        self.assertGreaterEqual(given, 900)
        limits = {}
        for ident, _, command, resources in suite_table():
            own = re.search(r"\blimit=(\d+)\b", resources)
            limits[ident] = max(given, int(own.group(1)) if own else 0)
        files = [os.path.join(REPO, "CMakeLists.txt")] + sorted(glob.glob(os.path.join(REPO, "tests", "test_*", "CMakeLists.txt")))
        longer = {name: int(seconds) for path in files for name, seconds in re.findall(r"set_tests_properties\((\w+) PROPERTIES [^)]*?\bTIMEOUT (\d+)", read(path))}
        self.assertEqual(longer.get("test_engine_lookups"), 1800, "the reading of the TIMEOUT properties")
        for name, (program, _) in sorted(registered_tests().items()):
            for ident, _, command, _ in suite_table():
                if re.search(r"/%s\b(?![./-])" % re.escape(program), command):
                    self.assertGreaterEqual(limits[ident], max(900, longer.get(name, 0)), "%s: suite %s" % (name, ident))
        for ident, at_least in (("5.2", 2400), ("2.20", 1500), ("2.20.1", 2100)):
            self.assertGreaterEqual(limits[ident], at_least, ident)

    @unittest.skipUnless(shutil.which("cmake") and shutil.which("ctest"), "CMake is needed")
    def test_the_registered_tests_that_were_read_are_the_ones_that_cmake_knows(self):
        with tempfile.TemporaryDirectory() as tmp:
            configured = subprocess.run(["cmake", "-S", REPO, "-B", tmp], capture_output=True, text=True)
            if configured.returncode != 0:
                if os.environ.get("GITHUB_ACTIONS") == "true" and os.environ.get("RUNNER_OS") == "Linux":
                    self.fail("CMake did not configure on a Linux machine of the CI:\n" + configured.stdout[-2000:] + configured.stderr[-2000:])
                self.skipTest("this machine cannot configure the project (SDL2?)")
            listed = subprocess.run(["ctest", "--test-dir", tmp, "-N"], capture_output=True, text=True).stdout
        self.assertEqual(set(re.findall(r"Test\s+#\d+: (\w+)", listed)), set(registered_tests()), "a test that CMake knows and the check of the table does not")

    def test_a_test_that_the_table_does_not_run_is_found(self):
        rows, tests = suite_table(), registered_tests()
        parts = subprocess.run(["bash", os.path.join(REPO, "tests", "scripts", "test_ants_server.sh"), "--list-parts"], capture_output=True, text=True).stdout.split()
        self.assertIn("a_new_test: no suite of the table runs test_a_new_one", problems_of_the_table(rows, dict(tests, a_new_test=("test_a_new_one", [])), parts))
        for drop, word in (("test_start_game.sh", "the start script's suite"), ("run_python_tests.py", "the python tests"), ("--part replays", "the part replays"),
                           ("submissions_server_check.py", "the server's check submissions_server_check.py"), ("test_engine_lookups\" --big", "test_engine_lookups"),
                           ("Community-Maps", "the sweep of the players' maps")):
            with self.subTest(word):
                fewer = [r for r in rows if drop not in r[2]]
                self.assertEqual(len(fewer), len(rows) - 1, drop)
                self.assertTrue(any(word in p for p in problems_of_the_table(fewer, tests, parts)), problems_of_the_table(fewer, tests, parts))
        twice = problems_of_the_table(rows + [rows[0]], tests, parts)
        self.assertTrue(any("in the table twice" in p for p in twice), twice)
        sliced = [(i, q, c.replace("run_python_tests.py", "run_python_tests.py --shard 1/3"), r) for i, q, c, r in rows]
        self.assertTrue(any("not all of them" in p for p in problems_of_the_table(sliced, tests, parts)))


class TheDockerImagesJob(unittest.TestCase):
    """The job `web_images` ("Docker images") in .github/workflows/ci.yml builds and checks all four Docker images and the compose stack on ubuntu-24.04."""

    def block(self):
        return "\n".join(FULL.job_block("web_images"))

    def test_it_builds_the_four_images_checks_them_and_the_stack_file_on_github_hosted_runner(self):
        block = self.block()
        self.assertEqual([l for l in FULL.job_block("web_images") if l.startswith("    runs-on:")], ["    runs-on: ubuntu-24.04"])
        for needle in (" -t ants-beta:ci-$RUN_TAG ", " -f Dockerfile.server -t ants-server:ci-$RUN_TAG ", " -f Dockerfile.hub -t ants-hub:ci-$RUN_TAG .", " -f Dockerfile.img -t ants-img:ci-$RUN_TAG .",
                       "nginx -t", "web_routes_check.py", "lvl_core_check.js", "ants_server ants-server:ci-$RUN_TAG --version", "docker compose -f docker-compose.stack.yml config --quiet"):
            self.assertIn(needle, block)
        self.assertNotIn("--target", block)
        for line in FULL.job_block("web_images"):
            if "docker buildx build" in line:
                self.assertIn("--load", line, "an image that is not loaded cannot be run by the next step: " + line)
                self.assertNotIn("--push", line)
        self.assertNotIn("docker build ", "\n".join(code_lines(FULL, "web_images")))

    def test_the_image_check_lists_the_map_makers_files(self):
        for script in sorted(os.path.basename(f) for f in glob.glob(os.path.join(REPO, "web", "front", "mapmaker_*.js"))):
            self.assertTrue(("front/" + script) in self.block(), "the image check does not list the map maker's script %s" % script)

    def test_a_failure_of_the_web_image_does_not_keep_the_other_images_from_being_checked(self):
        after = "        if: ${{ !cancelled() && steps.decide.outputs.run == 'true' }}"
        for name in ("Build the game server image and run its --version", "Build the chat hub image and start it with the stack's hardening",
                     "Build the image converter and start it with the stack's hardening", "Check the stack file"):
            self.assertIn(after, step_named(FULL, "web_images", name), name)

    def test_every_step_that_builds_has_a_time_limit(self):
        builds = 0
        for job in DOCKER_JOBS:
            for step in FULL.steps_of(job):
                text = "\n".join(step)
                if "docker buildx build" in text or "image_files_diff.sh --base" in text:
                    builds += 1
                    limit = next((int(m.group(1)) for m in [re.search(r"(?m)^        timeout-minutes: (\d+)$", text)] if m), None)
                    self.assertIsNotNone(limit, step[0])
                    self.assertLessEqual(limit, 60 if "image_files_diff" in text else 20, step[0])
        self.assertEqual(builds, 5)

    def test_the_server_is_the_last_stage_of_its_dockerfile_because_the_ci_and_the_stacks_build_it_without_a_target(self):
        stages = re.findall(r"(?m)^FROM\s+\S+\s+AS\s+(\S+)\s*$", read(os.path.join(REPO, "Dockerfile.server")))
        self.assertEqual(stages[-1], "runner")
        code = "\n".join(l for l in read(os.path.join(REPO, "docker-compose.stack.yml")).splitlines() if not l.lstrip().startswith("#"))
        self.assertNotIn("target:", code)

    def test_the_emscripten_image_of_the_workflow_is_the_one_that_the_dockerfile_builds_with(self):
        pinned = re.search(r"(?m)^FROM (emscripten/emsdk:\S+) AS ", read(os.path.join(REPO, "Dockerfile")))
        used = re.search(r"(?m)^      EMSDK_IMAGE: (\S+)$", FULL.text)
        self.assertTrue(pinned and used)
        self.assertEqual(used.group(1), pinned.group(1), "the web check builds with the compiler that the site's image is built with")


@unittest.skipUnless(yaml, "PyYAML is needed")
class TheReleaseInstallersWorkflow(unittest.TestCase):
    """The manual-only desktop installer workflow (.github/workflows/release-installers.yml): never triggers automatically, defaults to dry-run (publish=false), pins all actions,
    verifies downloaded tarballs by SHA-256, builds release binaries with -DANTS_RELEASE_BUILD=ON across all 3 OSes, and only uploads to dchadd427/ants in the final publish job
    when inputs.publish is true."""

    def test_manual_dispatch_only_with_dry_run_default_and_read_only_permissions(self):
        self.assertTrue(INSTALLERS.exists)
        on = triggers_of(INSTALLERS.doc)
        self.assertEqual(set(on), {"workflow_dispatch"})
        self.assertEqual(on["workflow_dispatch"]["inputs"]["publish"]["default"], False)
        self.assertEqual(on["workflow_dispatch"]["inputs"]["promote_live"]["default"], True)
        self.assertEqual(INSTALLERS.doc.get("permissions"), {"contents": "read"})
        for job_id, job in INSTALLERS.doc["jobs"].items():
            perms = job.get("permissions") or {}
            if job_id == "publish":
                self.assertEqual(perms, {"contents": "write", "actions": "read"})
            else:
                self.assertNotIn("write", perms.values(), "%s must not request write permission on the source repository" % job_id)
            self.assertIn("timeout-minutes", job, job_id)

    def test_every_action_is_pinned_and_checkouts_keep_no_credentials_and_no_script_injection(self):
        self.assertEqual(checkouts_that_keep_credentials(INSTALLERS.text), [])
        self.assertGreaterEqual(len(re.findall(r"uses: actions/checkout@", INSTALLERS.text)), 4)
        lines = [l for l in INSTALLERS.text.splitlines() if re.match(r"^\s+(- )?uses: ", l)]
        self.assertGreaterEqual(len(lines), 10)
        for line in lines:
            self.assertRegex(line.strip(), r"^(- )?uses: [A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+@[0-9a-f]{40} # v\d+(\.\d+){0,2}$", line.strip())
        for job_id, job in INSTALLERS.doc["jobs"].items():
            for step in job.get("steps", []):
                uses = str(step.get("uses", ""))
                if uses.startswith("actions/checkout@"):
                    self.assertEqual(step.get("with", {}).get("ref"), "${{ github.sha }}",
                                     "%s must check out the immutable workflow commit github.sha (no dynamic ref)" % job_id)
                self.assertFalse(uses.startswith("actions/cache"),
                                 "%s must not read or write GitHub Actions cache in a release workflow" % job_id)
                if uses.startswith("actions/setup-node@"):
                    self.assertNotIn("cache", step.get("with", {}),
                                     "%s must not use setup-node cache in a release workflow" % job_id)
                script = step.get("run", "")
                self.assertNotIn("${{", script, "%s: expression inside run script (pass via env)" % job_id)
                self.assertNotRegex(script, r"(curl|wget)[^\n|]*\|\s*(ba|z)?sh\b", job_id)
        plan_text = "\n".join(step.get("run", "") for step in INSTALLERS.doc["jobs"]["plan"]["steps"])
        self.assertIn("GITHUB_SHA", plan_text)
        macos_text = "\n".join(step.get("run", "") for step in INSTALLERS.doc["jobs"]["macos"]["steps"])
        self.assertIn("shasum -a 256 -c -", macos_text)

    def test_three_os_builds_are_release_dry_run_and_only_publish_job_uploads_to_ants_dist(self):
        jobs = INSTALLERS.doc["jobs"]
        self.assertEqual(set(jobs), {"plan", "assets-3d", "windows", "macos", "linux", "publish"})
        pack_files = ("manifest_3d.json", "textures_3d.pack", "ants_3d.pack", "items_3d.pack", "terrain_3d.pack")

        assets_job = jobs["assets-3d"]
        self.assertEqual(assets_job["needs"], "plan")
        assets_text = "\n".join(step.get("run", "") for step in assets_job["steps"])
        self.assertIn("python3 -m tools.ant_models.build_game_pack --out assets/models_3d", assets_text)
        self.assertNotIn("--web", assets_text)
        self.assertIn("rm -f assets/models_3d/*.gz", assets_text)
        for pack_file in pack_files:
            self.assertIn(pack_file, assets_text)
        self.assertNotIn("ANTS_DIST_TOKEN", "\n".join(code_lines(INSTALLERS, "assets-3d")))
        self.assertNotIn("secrets.", "\n".join(code_lines(INSTALLERS, "assets-3d")))
        assets_uploads = [s for s in assets_job["steps"] if str(s.get("uses", "")).startswith("actions/upload-artifact@")]
        self.assertEqual(len(assets_uploads), 1)
        self.assertEqual(assets_uploads[0].get("with", {}).get("name"), "models-3d-packs")

        expected_unpacked = {
            "windows": "dist/win-unpacked/resources/assets/models_3d",
            "macos": "Contents/Resources/assets/models_3d",
            "linux": "dist/linux-unpacked/resources/assets/models_3d",
        }
        for os_job in ("windows", "macos", "linux"):
            self.assertEqual(set(jobs[os_job]["needs"]), {"plan", "assets-3d"}, os_job)
            downloads = [s for s in jobs[os_job]["steps"] if str(s.get("uses", "")).startswith("actions/download-artifact@")]
            self.assertEqual(len(downloads), 1, os_job)
            self.assertEqual(downloads[0].get("with", {}).get("name"), "models-3d-packs", os_job)
            self.assertEqual(downloads[0].get("with", {}).get("path"), "assets/models_3d", os_job)
            text = "\n".join(step.get("run", "") for step in jobs[os_job]["steps"])
            self.assertIn("-DANTS_RELEASE_BUILD=ON", text, os_job)
            self.assertIn("--publish never", text, os_job)
            self.assertIn("../assets/models_3d/", text, os_job)
            self.assertIn(expected_unpacked[os_job], text, os_job)
            for pack_file in pack_files:
                self.assertIn(pack_file, text, os_job)
            self.assertNotIn("ANTS_DIST_TOKEN", "\n".join(code_lines(INSTALLERS, os_job)), os_job)
            self.assertNotIn("secrets.", "\n".join(code_lines(INSTALLERS, os_job)), os_job)
        win_text = "\n".join(step.get("run", "") for step in jobs["windows"]["steps"])
        self.assertIn("-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded", win_text)
        self.assertIn("dumpbin", win_text)
        for dll in ("ants.exe", "SDL3.dll", "SDL3_ttf.dll"):
            self.assertIn(dll, win_text)
        self.assertIn("build/src/ants_app/Release", win_text)

        pub = jobs["publish"]
        self.assertEqual(set(pub["needs"]), {"plan", "windows", "macos", "linux"})
        pub_steps = pub["steps"]
        upload_steps = [s for s in pub_steps if "gh release upload" in s.get("run", "")]
        self.assertEqual(len(upload_steps), 1)
        upload = upload_steps[0]
        self.assertIn("inputs.publish", str(upload.get("if", "")))
        self.assertEqual(upload.get("env", {}).get("GH_TOKEN"), "${{ github.token }}")
        self.assertEqual(upload.get("env", {}).get("RELEASE_REPO"), "dchadd427/ants")
        self.assertIn('if [ -z "$GH_TOKEN" ]', upload["run"])
        for step in pub_steps:
            self.assertNotRegex(step.get("run", ""), r"\b(cmake|ninja|make|msbuild|electron-builder)\b", "publish job builds nothing")
        promote_steps = [s for s in pub_steps if "live_branch_gate.py check-release-assets" in s.get("run", "")]
        self.assertEqual(len(promote_steps), 1, "publish job must verify published release assets before advancing live")
        promote_step = promote_steps[0]
        self.assertIn("inputs.publish", str(promote_step.get("if", "")))
        self.assertIn("inputs.promote_live", str(promote_step.get("if", "")))
        self.assertIn("force=false", promote_step["run"])
        self.assertIn("live_branch_gate.py check-fast-forward", promote_step["run"])


@unittest.skipUnless(yaml, "PyYAML is needed")
class ThePromoteLiveWorkflow(unittest.TestCase):
    """The manual-only live branch promotion workflow (.github/workflows/promote-live.yml): defaults to dry-run, enforces protocol gating via live_branch_gate.py, never force-pushes, and uses zero secrets."""

    def test_manual_dispatch_dry_run_protocol_gate_and_security(self):
        self.assertTrue(PROMOTE_LIVE.exists)
        on = triggers_of(PROMOTE_LIVE.doc)
        self.assertEqual(set(on), {"workflow_dispatch"})
        inputs = on["workflow_dispatch"]["inputs"]
        self.assertEqual(inputs["dry_run"]["default"], True)
        self.assertEqual(inputs["allow_protocol_change"]["default"], False)
        self.assertEqual(PROMOTE_LIVE.doc.get("permissions"), {"contents": "read"})
        self.assertEqual(list(PROMOTE_LIVE.doc["jobs"]), ["promote"])
        job = PROMOTE_LIVE.doc["jobs"]["promote"]
        self.assertEqual(job.get("runs-on"), "ubuntu-24.04")
        self.assertEqual(job.get("permissions"), {"contents": "write"})
        self.assertEqual(checkouts_that_keep_credentials(PROMOTE_LIVE.text), [])
        for word in ("secrets.", "vars.", "webhook", "self-hosted", "force=true", "--force"):
            self.assertNotIn(word, PROMOTE_LIVE.code().lower())
        script = "\n".join(step.get("run", "") for step in job.get("steps", []))
        self.assertNotIn("${{", script)
        for needle in (
            "tools/live_branch_gate.py parse-protocol",
            "tools/live_branch_gate.py check-hotfix",
            "tools/live_branch_gate.py check-fast-forward",
            "force=false",
        ):
            self.assertIn(needle, script)


class TheCodeQLWorkflow(unittest.TestCase):
    """CodeQL static analysis (.github/workflows/codeql.yml): runs on GitHub-hosted ubuntu-latest for actions, c-cpp, javascript-typescript, and python with minimal permissions and SHA-pinned actions."""

    def test_runner_languages_triggers_and_security(self):
        self.assertTrue(CODEQL.exists)
        self.assertEqual(CODEQL.job_ids(), ["analyze"])
        self.assertEqual([l for l in CODEQL.job_block("analyze") if l.startswith("    runs-on:")], ["    runs-on: ubuntu-latest"])
        self.assertTrue(any(re.match(r"^    timeout-minutes: \d+$", l) for l in CODEQL.job_block("analyze")))
        self.assertEqual(checkouts_that_keep_credentials(CODEQL.text), [])
        for word in ("secrets.", "vars.", "webhook", "deploy", "self-hosted", "continue-on-error"):
            self.assertNotIn(word, CODEQL.code().lower())
        if yaml:
            on = triggers_of(CODEQL.doc)
            self.assertEqual(on["push"]["branches"], ["main"])
            self.assertEqual(on["pull_request"]["branches"], ["main"])
            self.assertGreaterEqual(len(on["schedule"]), 1)
            self.assertEqual(CODEQL.doc.get("permissions"), {"contents": "read"})
            job = CODEQL.doc["jobs"]["analyze"]
            self.assertEqual(job.get("permissions"), {"actions": "read", "contents": "read", "security-events": "write"})
            self.assertEqual(job["strategy"]["fail-fast"], False)
            langs = [entry["language"] for entry in job["strategy"]["matrix"]["include"]]
            self.assertEqual(langs, ["actions", "c-cpp", "javascript-typescript", "python"])
            init_step = next(s for s in job["steps"] if str(s.get("uses", "")).startswith("github/codeql-action/init@"))
            self.assertIn("third_party", init_step["with"]["config"])
            for path in sorted(glob.glob(os.path.join(REPO, ".github", "ISSUE_TEMPLATE", "*.yml"))):
                self.assertIsInstance(yaml.safe_load(read(path)), dict, path)


class TheCiMachinesHavePyYAML(unittest.TestCase):
    def test_the_linux_jobs_of_the_ci_check_the_structure_of_the_workflows(self):
        """The checks above are skipped without PyYAML, which would leave the files unchecked without a word: on the Linux machines of the CI it must be there (the jobs install python3-yaml)."""
        if os.environ.get("GITHUB_ACTIONS") == "true" and os.environ.get("RUNNER_OS") == "Linux":
            self.assertIsNotNone(yaml, "PyYAML is missing on a Linux machine of the CI: the structure of the workflows is not checked")


if __name__ == "__main__":
    unittest.main()
