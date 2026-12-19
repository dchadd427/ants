import fs from "node:fs";
import * as T from "three";
import { GLTFLoader } from "three/examples/jsm/loaders/GLTFLoader.js";
import { MeshBVH } from "three-mesh-bvh";
import v from "gltf-validator";
import assert from "node:assert/strict";
globalThis.self = globalThis;
for (const role of ["swimmer"]) {
    const file = "hyper_ant_" + role + "_pbr.glb";
    const raw = fs.readFileSync("batch4/" + file),
        old = fs.readFileSync("sculpt/tmp_backups/" + file);
    const parse = (b) =>
        JSON.parse(b.toString("utf8", 20, 20 + b.readUInt32LE(12)));
    const j = parse(raw),
        base = parse(old);
    assert.deepEqual(j.skins, base.skins);
    assert.deepEqual(j.materials, base.materials);
    assert.deepEqual(j.images, base.images);
    assert(
        old
            .subarray(28 + old.readUInt32LE(12))
            .equals(
                raw.subarray(
                    28 + raw.readUInt32LE(12),
                    28 + raw.readUInt32LE(12) + base.buffers[0].byteLength,
                ),
            ),
    );
    assert.equal(j.animations.length, base.animations.length);
    base.animations.forEach((a, i) => {
        const b = j.animations[i];
        assert.equal(a.name, b.name);
        for (const k of ["channels", "samplers"])
            assert.deepEqual(a[k], b[k].slice(0, a[k].length));
    });
    const q = (await v.validateBytes(raw, { maxIssues: 0 })).issues;
    console.log(role, q.numErrors, q.numWarnings, j.animations.length, "clips");
    assert.equal(q.numErrors + q.numWarnings, 0);
    j.materials = j.materials.map(() => ({}));
    raw.fill(32, 20, 20 + raw.readUInt32LE(12));
    raw.write(JSON.stringify(j), 20);
    const { scene, animations, parser } = await new GLTFLoader().parseAsync(
        raw.buffer.slice(raw.byteOffset, raw.byteOffset + raw.length),
        "",
    );
    const objects = [],
        vec = new T.Vector3();
    scene.updateMatrixWorld(true);
    let min = Infinity;
    scene.traverse((o) => {
        if (!o.isMesh) return;
        const { meshes: id, primitives: p } = parser.associations.get(o);
        objects.push({ o, id, p });
        for (let i = 0; i < o.geometry.attributes.position.count; i++)
            min = Math.min(
                min,
                o.getVertexPosition(i, vec).applyMatrix4(o.matrixWorld).y,
            );
    });
    console.log("minY", min);
    assert(Math.abs(min) < 1e-7);
    const kit = objects.filter(({ id, p }) => id === 7 || id === 136);
    const other = objects.filter(({ id }) =>
        [
            6, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24,
            25, 26, 27, 28, 29, 30, 31, 32, 36, 37, 40, 41,
        ].includes(id),
    );
    console.log(
        "test",
        kit.map((a) => [a.id, a.p]),
        other.length,
    );
    for (const item of [...kit, ...other]) {
        const { o, id, p } = item;
        const geo = (item.geo = o.geometry.clone());
        item.bvh = new MeshBVH(geo);
        geo.boundsTree = item.bvh;
    }
    const mix = new T.AnimationMixer(scene),
        M = new T.Matrix4();
    for (const clip of animations) {
        mix.stopAllAction();
        const action = mix.clipAction(clip);
        action.clampWhenFinished = true;
        action.setLoop(T.LoopOnce, 1).play();
        const hits = {};
        let contacts = 0;
        const steps = Math.max(
            20,
            Math.ceil(clip.duration * Number(process.argv[2] || 60)),
        );
        const times = new Set(clip.tracks.flatMap((t) => Array.from(t.times)));
        for (let i = 0; i <= steps; i++) times.add((clip.duration * i) / steps);
        for (const time of [...times].sort((a, b) => a - b)) {
            let socket = false;
            mix.setTime(time);
            scene.updateMatrixWorld(true);
            for (const { o, geo, bvh } of [...kit, ...other])
                if (o.isSkinnedMesh || o.morphTargetInfluences) {
                    const a = geo.attributes.position;
                    for (let k = 0; k < a.count; k++) {
                        o.getVertexPosition(k, vec);
                        a.setXYZ(k, vec.x, vec.y, vec.z);
                    }
                    bvh.refit();
                    bvh.getBoundingBox(geo.boundingBox);
                }
            for (const a of kit)
                for (const b of other) {
                    M.copy(a.o.matrixWorld).invert().multiply(b.o.matrixWorld);
                    if (a.bvh.intersectsGeometry(b.geo, M)) {
                        if (a.id === 136 && b.id === 36 && b.p >= 6) {
                            socket = true;
                            continue;
                        }
                        const key = a.id + "." + a.p + "-" + b.id + "." + b.p;
                        hits[key] = (hits[key] || 0) + 1;
                    }
                }
            if (socket) contacts++;
        }
        console.log(clip.name, times.size, contacts, JSON.stringify(hits));
        if (Object.keys(hits).length) process.exitCode = 1;
    }
}
