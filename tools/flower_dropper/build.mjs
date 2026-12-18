import fs from "node:fs";
import { createHash } from "node:crypto";
import assert from "node:assert/strict";
import * as T from "three";
import { MeshBVH } from "three-mesh-bvh";
import validator from "gltf-validator";

// The original animated studio export carries two clips and seated dew geometry.
// Pin the layout so a later sculpt cannot accidentally receive this edit twice.
const raw = fs.readFileSync(process.argv[2]);
assert.equal(
    createHash("sha256").update(raw).digest("hex"),
    "2a2d425663733c3f019c6d7828bac386dd78ce0eacfd01149e93476549a4ac9d",
);
const end = 20 + raw.readUInt32LE(12);
const doc = JSON.parse(raw.toString("utf8", 20, end));
const bin = raw.subarray(end + 8);
const head = doc.meshes.find((m) => m.name === "dflower_head");
function geometry(name) {
    const p = head.primitives.find(
        (p) => doc.materials[p.material].name === "mat_" + name,
    );
    const g = new T.BufferGeometry();
    function attr(id, size) {
        const a = doc.accessors[id],
            v = doc.bufferViews[a.bufferView];
        const Type = a.componentType === 5126 ? Float32Array : Uint16Array;
        return new T.BufferAttribute(
            new Type(bin.buffer, bin.byteOffset + v.byteOffset, a.count * size),
            size,
        );
    }
    g.setIndex(attr(p.indices, 1));
    for (const [key, k, size] of [
        ["POSITION", "position", 3],
        ["NORMAL", "normal", 3],
        ["TANGENT", "tangent", 4],
        ["TEXCOORD_0", "uv", 2],
    ])
        if (key in p.attributes)
            g.setAttribute(k, attr(p.attributes[key], size));
    return g;
}
const g = geometry("petal_white");
const { position, normal, tangent } = g.attributes;
const point = (i) => new T.Vector3().fromBufferAttribute(position, i);
const stride = 33,
    rings = 36,
    shell = stride * rings + 2;
assert.equal(position.count, 8 * shell);
const seams = [];
for (let i = 0; i < 8; i++) {
    const base = i * shell;
    const radial = point(base + shell - 2)
        .setY(0)
        .normalize();
    const across = new T.Vector3(-radial.z, 0, radial.x);
    for (let j = 0; j < rings; j++) {
        const row = base + j * stride;
        seams.push([row, row + 32]);
        const t = 1 - (1 - j / 35) ** 1.55;
        // 14-16 pixels across on a 118 pixel head. Carry width nearly to the end,
        // then roll into a short elliptical cap. Keep the cup, twist and spine.
        const old =
            point(row)
                .sub(point(row + 16))
                .dot(across) / 2;
        const flare = T.MathUtils.smoothstep(t, 0, 0.55);
        const cap = Math.max(0, (t - 0.865) / 0.135);
        const width =
            (0.009 + (0.042 + 0.0015 * Math.sin(i * 2.4)) * flare) *
            Math.sqrt(1 - 0.998 * cap * cap);
        for (let k = 0; k <= 32; k++) {
            const id = row + k,
                p = point(id),
                x = Math.cos((k * Math.PI) / 16);
            // Leave the middle of each wet seat untouched.
            const side = T.MathUtils.smoothstep(Math.abs(x), 0.46, 1);
            const wet =
                i === 0 || i === 3
                    ? 1 -
                      T.MathUtils.smoothstep(
                          Math.abs(t - (i === 0 ? 0.6 : 0.56)),
                          0.055,
                          0.19,
                      )
                    : 0;
            p.addScaledVector(
                across,
                x * (width - old) * (1 - wet * (1 - side)),
            );
            position.setXYZ(id, p.x, p.y, p.z);
        }
    }
}
function smooth(attr) {
    for (const [a, b] of seams) {
        const v = new T.Vector3()
            .fromBufferAttribute(attr, a)
            .add(new T.Vector3().fromBufferAttribute(attr, b))
            .normalize();
        for (const id of [a, b]) attr.setXYZ(id, v.x, v.y, v.z);
    }
}
g.computeVertexNormals();
smooth(normal);
g.computeTangents();
smooth(tangent);
// Cap centers have no UV gradient. Construct an orthogonal basis there.
for (let i = 0; i < 8; i++)
    for (const id of [(i + 1) * shell - 2, (i + 1) * shell - 1]) {
        const v = new T.Vector3()
            .fromBufferAttribute(normal, id)
            .cross(new T.Vector3(0, 1, 0))
            .normalize();
        tangent.setXYZ(id, v.x, v.y, v.z);
    }
g.computeBoundingBox();
const acc =
    doc.accessors[
        head.primitives.find(
            (p) => doc.materials[p.material].name === "mat_petal_white",
        ).attributes.POSITION
    ];
acc.min = g.boundingBox.min.toArray();
acc.max = g.boundingBox.max.toArray();
console.log("width", acc.max[0] - acc.min[0]);
const tree = new MeshBVH(g, { indirect: true });
assert(
    !tree.intersectsGeometry(geometry("acetate_black"), new T.Matrix4()),
    "frame contact",
);
const json = Buffer.from(JSON.stringify(doc));
assert(json.length <= end - 20);
raw.fill(32, 20, end);
json.copy(raw, 20);
const { issues } = await validator.validateBytes(raw);
console.log(issues);
assert.equal(issues.numErrors + issues.numWarnings, 0);
for (const name of ["flower_dropper", "flower1"])
    fs.writeFileSync("hyper_" + name + ".glb", raw);
