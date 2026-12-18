import fs from "node:fs";
import validator from "gltf-validator";
import assert from "node:assert/strict";
const folder = process.argv[2] || "batch4";
const files = fs
    .readdirSync("sculpt/tmp_backups_batch4")
    .filter((f) => f.endsWith(".glb"));
assert.equal(files.length, 12);
for (const file of files) {
    const raw = fs.readFileSync(folder + "/" + file);
    const j = JSON.parse(raw.toString("utf8", 20, 20 + raw.readUInt32LE(12)));
    const q = (await validator.validateBytes(raw, { maxIssues: 0 })).issues;
    console.log(
        file,
        q.numErrors,
        q.numWarnings,
        j.animations?.length || 0,
        j.animations?.[0].name,
    );
    if (q.numErrors + q.numWarnings) {
        console.log(q.messages.filter((m) => m.severity < 2).slice(0, 3));
        process.exitCode = 1;
    }
    if (file.includes("swimmer")) {
        assert.equal(j.animations.length, 26);
        continue;
    }
    if (file.includes("safety")) continue;
    assert.equal(j.animations[0].name, "Idle");
    for (const s of j.animations[0].samplers) {
        const a = j.accessors[s.input],
            b = j.accessors[s.output];
        assert.equal(a.min[0], 0);
        assert.equal(a.max[0], file.includes("wall") ? 2.5 : 3);
        const v = j.bufferViews[b.bufferView],
            n = v.byteLength / a.count,
            o = 28 + raw.readUInt32LE(12) + v.byteOffset;
        assert(
            raw
                .subarray(o, o + n)
                .equals(raw.subarray(o + v.byteLength - n, o + v.byteLength)),
        );
    }
}
