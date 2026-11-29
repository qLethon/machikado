// meshoptimizer 1.1.1, MIT. Pinned locally so art exports also work offline.
import fs from 'node:fs';
import path from 'node:path';
import { MeshoptSimplifier } from './meshoptimizer/meshopt_simplifier.mjs';

const folder = process.argv[2];
const read = name => fs.readFileSync(path.join(folder, name));
const floats = name => {
    const b = read(name);
    return new Float32Array(b.buffer, b.byteOffset, b.length / 4);
};
const positions = floats('positions');
const features = floats('features');
const data = read('indices');
const indices = new Uint32Array(data.buffer, data.byteOffset, data.length / 4);
const { groups, weights, permissive } = JSON.parse(read('request.json'));
await MeshoptSimplifier.ready;
let offset = 0;
const outputs = [], counts = [];
for (const { count, target, seams, layered } of groups) {
    let group = indices.subarray(offset, offset + count * 3);
    offset += group.length;
    if (count > target) {
        const flags = ['Sparse'];
        if (!layered) flags.push('Prune');
        if (permissive && !seams) flags.push('Permissive');
        [group] = MeshoptSimplifier.simplifyWithAttributes(group, positions, 3, features,
            weights.length, weights, null, target * 3, layered ? .012 : 12, flags);
    }
    outputs.push(Buffer.from(group.buffer, group.byteOffset, group.byteLength));
    counts.push(group.length / 3);
}
fs.writeFileSync(path.join(folder, 'result'), Buffer.concat(outputs));
fs.writeFileSync(path.join(folder, 'counts.json'), JSON.stringify(counts));
