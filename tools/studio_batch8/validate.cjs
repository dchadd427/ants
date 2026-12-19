const fs = require("node:fs");
const validator = require("gltf-validator");
async function check() {
  for (const id of fs.readdirSync("batch8/out").map((f) => f.slice(6, -4))) {
    const b = fs.readFileSync(
      (process.argv[2] || "batch8/out") + "/hyper_" + id + ".glb",
    );
    const report = await validator.validateBytes(new Uint8Array(b), {
      maxIssues: 10000,
    });
    const { numErrors, numWarnings, messages } = report.issues;
    console.log(
      id,
      numErrors,
      numWarnings,
      messages.filter((x) => x.severity < 2).slice(0, 2),
    );
    if (numErrors || numWarnings) process.exitCode = 1;
  }
}
check();
