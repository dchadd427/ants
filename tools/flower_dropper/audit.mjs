import fs from "node:fs";
import * as T from "three";
import { GLTFLoader } from "three/examples/jsm/loaders/GLTFLoader.js";
import assert from "node:assert/strict";
globalThis.self = globalThis;
import validator from "gltf-validator";
const dir = process.argv[2] || ".";
for (const name of ["flower_dropper", "flower1"]) {
    const raw = fs.readFileSync(dir + "/hyper_" + name + ".glb");
    assert(raw.equals(fs.readFileSync(dir + "/hyper_flower1.glb")));
    const report = await validator.validateBytes(new Uint8Array(raw));
    console.log(report.issues);
    assert.equal(report.issues.numErrors + report.issues.numWarnings, 0);
    const end = 20 + raw.readUInt32LE(12);
    const j = JSON.parse(raw.toString("utf8", 20, end));
    const tris = j.meshes
        .flatMap((m) => m.primitives)
        .reduce((s, p) => s + j.accessors[p.indices].count / 3, 0);

    const source = fs.readFileSync(process.argv[3]);
    const oldEnd = 20 + source.readUInt32LE(12);
    const original = JSON.parse(source.toString("utf8", 20, oldEnd));
    const petals = j.meshes[1].primitives.find(
        (p) => j.materials[p.material].name === "mat_petal_white",
    );
    const pos = petals.attributes.POSITION;
    assert.equal(j.accessors[pos].count, 8 * 1190);
    const changed = new Set(
        ["POSITION", "NORMAL", "TANGENT"].map(
            (k) => j.accessors[petals.attributes[k]].bufferView,
        ),
    );
    j.bufferViews.forEach(({ byteOffset: o = 0, byteLength: n }, i) => {
        if (!changed.has(i))
            assert(
                raw
                    .subarray(end + 8 + o, end + 8 + o + n)
                    .equals(
                        source.subarray(oldEnd + 8 + o, oldEnd + 8 + o + n),
                    ),
            );
    });
    for (const key of ["min", "max"])
        original.accessors[pos][key] = j.accessors[pos][key];
    assert.deepEqual(j, original);
    j.materials = j.materials.map(() => ({}));
    raw.fill(32, 20, end);
    raw.write(JSON.stringify(j), 20);
    const { scene, animations } = await new GLTFLoader().parseAsync(
        raw.buffer.slice(raw.byteOffset, raw.byteOffset + raw.length),
        "",
    );
    const vec = new T.Vector3();
    function bounds() {
        scene.updateMatrixWorld(true);
        const box = new T.Box3();
        scene.traverse((o) => {
            if (!o.isMesh) return;
            for (let k = 0; k < o.geometry.attributes.position.count; k++)
                box.expandByPoint(
                    o.getVertexPosition(k, vec).applyMatrix4(o.matrixWorld),
                );
        });
        return box;
    }
    const rest = bounds();
    console.log(
        name,
        tris,
        "triangles",
        rest.min.y.toFixed(4),
        rest
            .getSize(vec)
            .toArray()
            .map((v) => v.toFixed(4))
            .join(" x "),
        animations.length,
    );
    assert(Math.abs(rest.min.y) < 1e-7);

    assert.deepEqual(
        animations.map((c) => c.name),
        ["Idle", "Dance"],
    );
    for (const clip of animations) {
        const mix = new T.AnimationMixer(scene);
        mix.clipAction(clip).play();
        const steps = Math.round(clip.duration * 100);
        const sweep = new T.Box3();
        for (let i = 0; i <= steps; i++) {
            mix.setTime(i / 100);
            const frame = bounds();
            assert(Math.abs(frame.min.y) < 1e-7);
            sweep.expandByPoint(
                scene.getObjectByName("dflower_head").getWorldPosition(vec),
            );
        }
        console.log(
            clip.name,
            steps + 1,
            "grounded samples, head travel",
            sweep.getSize(vec).toArray(),
        );
        assert(sweep.max.x - sweep.min.x > 0.01);
        mix.stopAllAction();
    }
}
