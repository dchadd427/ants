#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const path = require('node:path');
const { execFileSync } = require('node:child_process');
const { normalizeBuildInfo } = require('../src/build_info');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');
const DEFAULT_OUT_PATH = path.join(CLIENT_DIR, 'build_info.json');

function runGit(args, cwd) {
  try {
    return execFileSync('git', args, {
      cwd: cwd || REPO_ROOT,
      encoding: 'utf8',
      stdio: ['ignore', 'pipe', 'ignore'],
      timeout: 3000,
    }).trim();
  } catch (_err) {
    return '';
  }
}

function resolveBuildInfo(options = {}) {
  const env = options.env || process.env;
  const cwd = options.cwd || REPO_ROOT;
  const gitRunner = typeof options.runGit === 'function' ? options.runGit : (args) => runGit(args, cwd);
  const nowIso = typeof options.nowIso === 'string' && options.nowIso
    ? options.nowIso
    : new Date().toISOString();

  const rawNumber = env.ANTS_BUILD_NUMBER || env.GITHUB_RUN_NUMBER || gitRunner(['rev-list', '--count', 'HEAD']);
  const rawId = env.ANTS_BUILD_ID || env.GITHUB_SHA || gitRunner(['rev-parse', '--short', 'HEAD']);
  const rawDate = env.ANTS_BUILD_DATE || nowIso;

  return normalizeBuildInfo({
    buildNumber: rawNumber,
    buildId: rawId,
    buildDate: rawDate,
  });
}

function writeBuildInfoFile(outPath = DEFAULT_OUT_PATH, options = {}) {
  const info = resolveBuildInfo(options);
  fs.mkdirSync(path.dirname(outPath), { recursive: true });
  fs.writeFileSync(outPath, JSON.stringify(info, null, 2) + '\n', 'utf8');
  return info;
}

if (require.main === module) {
  let outPath = DEFAULT_OUT_PATH;
  const argv = process.argv.slice(2);
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--out' && argv[i + 1]) {
      outPath = path.resolve(argv[++i]);
    }
  }
  const info = writeBuildInfoFile(outPath);
  process.stdout.write(
    `Stamped build metadata to ${outPath}: buildNumber=${info.buildNumber || 'none'} buildId=${info.buildId || 'none'} buildDate=${info.buildDate || 'none'}\n`
  );
}

module.exports = {
  DEFAULT_OUT_PATH,
  resolveBuildInfo,
  writeBuildInfoFile,
};
