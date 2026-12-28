// SPDX-License-Identifier: BSD-3-Clause
.pragma library

// Run the saved report's mesh upload and legend producer with observable browser boundaries.
function observe(html, meshData, entries) {
    const shared = html.match(/^  const sharedSites = mesh => \{[\s\S]*?^  \};/m);
    if (!shared)
        return { error: 'The saved HTML has no shared-site mesh upload' };
    const legend = html.match(/^  const legend = document\.createElement\('div'\);[\s\S]*?^  \};/m);
    if (!legend)
        return { error: 'The saved HTML has no structure legend renderer' };
    const inspect = new Function('meshData', 'entries', `
        class Geometry {
            constructor() { this.attributes = {}; }
            setAttribute(key, value) { this.attributes[key] = value; }
            setIndex(values) { this.indices = values; }
        }
        const THREE = {
            BufferGeometry: Geometry,
            Float32BufferAttribute: class {
                constructor(values, size) { this.values = Array.from(new Float32Array(values)); this.size = size; }
            },
            Mesh: class { constructor(geometry) { this.geometry = geometry; } }
        };
        const wedgeMaterial = {};
        const document = { createElement: () => ({children: [], style: {},
            append(...items) { this.children.push(...items); },
            appendChild(item) { this.children.push(item); },
            replaceChildren() { this.children = []; }
        }) };
        const figure = document.createElement('figure');
        const iconMarkup = name => name;
        ${shared[0]}
        ${legend[0]}
        const mesh = sharedSites(meshData);
        drawLegend(entries);
        return {positions: mesh.geometry.attributes.position.values,
            normals: mesh.geometry.attributes.normal.values, colours: mesh.geometry.attributes.color.values,
            indices: mesh.geometry.indices,
            legend: figure.children[0].children.map(row => ({color: row.children[0].style.color,
                mark: row.children[0].innerHTML, text: row.children[1]}))};
    `);
    return inspect(meshData, entries);
}
