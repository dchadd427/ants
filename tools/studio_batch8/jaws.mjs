import fs from "node:fs";
import * as T from "three";
import { GLTFLoader } from "three/examples/jsm/loaders/GLTFLoader.js";
import { MeshBVH } from "three-mesh-bvh";
import v from "gltf-validator";
import assert from "node:assert/strict";
globalThis.self = globalThis;
for (const role of ["swimmer"]) {
  const file = "hyper_ant_" + role + "_pbr.glb";
  const raw = fs.readFileSync("batch8/out/" + file),
    old = fs.readFileSync("batch8/orig/" + file);
  const parse = (b) =>
    JSON.parse(b.toString("utf8", 20, 20 + b.readUInt32LE(12)));
  const j = parse(raw),
    base = parse(old);

  const payload = (buf, h, i) => {
    const view = h.bufferViews[i];
    const start = 28 + buf.readUInt32LE(12) + (view.byteOffset || 0);
    return buf.subarray(start, start + view.byteLength);
  };
  assert.deepEqual(j.materials, base.materials);
  assert.equal(j.animations.length, 26);
  base.animations.forEach((a, i) => {
    const b = j.animations[i];
    assert.equal(a.name, b.name);
    assert.deepEqual(a.channels, b.channels.slice(0, a.channels.length));
    a.samplers.forEach((s, k) => {
      const t = b.samplers[k];
      assert.equal(s.interpolation, t.interpolation);
      for (const key of ["input", "output"])
        assert(
          payload(old, base, base.accessors[s[key]].bufferView).equals(
            payload(raw, j, j.accessors[t[key]].bufferView),
          ),
        );
    });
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
  const harness = process.argv[3] === "harness";
  const kit = objects.filter(({ id, p }) =>
    harness ? (id === 7 && p >= 11) || id === 43 : id === 36,
  );
  const other = objects.filter(({ id }) =>
    (harness
      ? [8, 9, 10, 11, 12, 20, 21, 22, 23, 24, 32, 36, 37, 40, 41]
      : [40, 41]
    ).includes(id),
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
    const steps = Math.max(
      20,
      Math.ceil(clip.duration * Number(process.argv[2] || 60)),
    );
    const times = new Set(clip.tracks.flatMap((t) => Array.from(t.times)));
    for (let i = 0; i <= steps; i++) times.add((clip.duration * i) / steps);
    for (const time of [...times].sort((a, b) => a - b)) {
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
            const key = a.id + "." + a.p + "-" + b.id + "." + b.p;
            hits[key] = (hits[key] || 0) + 1;
          }
        }
    }
    console.log(clip.name, times.size, JSON.stringify(hits));
    if (Object.keys(hits).length) process.exitCode = 1;
  }
}
