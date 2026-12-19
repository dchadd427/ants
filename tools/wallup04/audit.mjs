import fs from "node:fs";
import * as T from "three";
import { GLTFLoader } from "three/examples/jsm/loaders/GLTFLoader.js";
import assert from "node:assert/strict";
globalThis.self = globalThis;
import validator from "gltf-validator";
const dir = process.argv[2] || ".";
for (const name of ["wallup04"]) {
    const raw = fs.readFileSync(dir + "/hyper_" + name + ".glb");
    const report = await validator.validateBytes(new Uint8Array(raw));
    console.log(report.issues);
    assert.equal(report.issues.numErrors + report.issues.numWarnings, 0);
    const end = 20 + raw.readUInt32LE(12);
    const j = JSON.parse(raw.toString("utf8", 20, end));
    const tris = j.meshes
        .flatMap((m) => m.primitives)
        .reduce((s, p) => s + j.accessors[p.indices].count / 3, 0);
    assert.deepEqual(
        j.nodes.map((n) => n.name),
        ["Flames", "Veils", "Vapor", "Embers"],
    );
    assert(j.materials.every((m) => m.alphaMode === "BLEND"));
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
    if (name === "wallup04") {
        const [clip] = animations;
        assert.equal(clip.name, "Idle");
        assert.equal(clip.duration, 2.5);
        for (const track of clip.tracks) {
            const n = track.getValueSize();
            assert.deepEqual(track.values.slice(0, n), track.values.slice(-n));
            assert(track.values.some((v) => v > 0));
        }
        const mix = new T.AnimationMixer(scene);
        mix.clipAction(clip).play();
        const all = new T.Box3();
        for (let i = 0; i <= 150; i++) {
            mix.setTime(i / 60);
            const frame = bounds();
            assert(Math.abs(frame.min.y) < 1e-7);
            all.union(frame);
        }
        console.log("swept fire bounds", all.min.toArray(), all.max.toArray());
        assert(
            all
                .getSize(vec)
                .distanceTo(new T.Vector3(29 / 32, 33 / 32, 12 / 32)) < 1e-6,
        );
    }
}
