const fs = require('node:fs');
const path = require('node:path');
const validator = require('gltf-validator');

const names = ['arm1', 'arm2', ...[1,2,3,4,5].map(i => 'corndog_s' + i)];
(async () => {
  for (const prop of names) {
    const uri = 'hyper_' + prop + '.glb';
    const data = fs.readFileSync(path.join(process.argv[2], uri));
    const report = await validator.validateBytes(new Uint8Array(data), {uri});
    const {numErrors, numWarnings, messages} = report.issues;
    console.log(uri, numErrors, numWarnings, messages.filter(m => m.severity < 2).slice(0,3));
    if (numErrors || numWarnings) process.exitCode = 1;
  }
})().catch(error => {
  console.error(error);
  process.exitCode = 1;
});
