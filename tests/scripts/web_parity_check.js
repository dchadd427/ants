#!/usr/bin/env node
// Verifies Web = Electron parity for replay/spectate controls & values:
// Every ReplayValue and ReplayControl enum value exported by C++ (include/ants_app/application.hpp)
// must be wired in web/player_replay.js so desktop and web spectate never drift out of parity.
'use strict';
const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..', '..');
const appHpp = fs.readFileSync(path.join(root, 'include', 'ants_app', 'replay_view.hpp'), 'utf8');
const replayJs = fs.readFileSync(path.join(root, 'web', 'player_replay.js'), 'utf8');

function parseCppEnum(src, enumName) {
  const re = new RegExp('enum class ' + enumName + '\\s*(?::\\s*[\\w:]+)?\\s*\\{([\\s\\S]*?)\\};');
  const m = re.exec(src);
  if (!m) throw new Error('Could not find enum class ' + enumName + ' in application.hpp');
  const values = [];
  let next = 0;
  for (const rawLine of m[1].split('\n')) {
    const line = rawLine.replace(/\/\/.*$/, '').trim();
    if (!line) continue;
    for (const part of line.split(',')) {
      const p = part.trim();
      if (!p) continue;
      const eq = p.split('=');
      const name = eq[0].trim();
      if (!/^[A-Za-z_][A-Za-z0-9_]*$/.test(name)) continue;
      if (eq.length > 1) next = parseInt(eq[1].trim(), 10);
      values.push({ name, num: next });
      next++;
    }
  }
  return values;
}

function parseJsMap(src, varName) {
  const re = new RegExp('var ' + varName + '\\s*=\\s*\\{([^}]*)\\}');
  const m = re.exec(src);
  if (!m) throw new Error('Could not find var ' + varName + ' in web/player_replay.js');
  const nums = new Set();
  for (const part of m[1].split(',')) {
    const kv = part.split(':');
    if (kv.length === 2) nums.add(parseInt(kv[1].trim(), 10));
  }
  return nums;
}

let failed = 0;
function checkEnum(enumName, jsVar) {
  const cppVals = parseCppEnum(appHpp, enumName);
  const jsNums = parseJsMap(replayJs, jsVar);
  for (const v of cppVals) {
    if (!jsNums.has(v.num)) {
      console.error(`FAIL parity: ${enumName}::${v.name} (${v.num}) is missing from ${jsVar} in web/player_replay.js`);
      failed++;
    }
  }
  return cppVals.length;
}

const nVal = checkEnum('ReplayValue', 'VALUE');
const nCtrl = checkEnum('ReplayControl', 'DO');
if (failed) process.exit(1);
console.log(`web parity: ${nVal} ReplayValue + ${nCtrl} ReplayControl entries verified, 0 missing`);
