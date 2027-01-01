# ADR 0217: Import GLB files with unsupported extras

Issue: #66. This extends ADR 0016 and ADR 0216, which refused these files.

## Decision

`GlbReader` imports the geometry it can represent and lists the rest in `GlbAsset::omissions`.
`ImportedModels` adds that list to the mesh and OBJ export warnings. No C ABI, dependency or archive format changes.

- **Materials:** the first material drawn in the scene applies to the whole model, and its
  UVs are required if it has a texture. Qt uses the first material in the file. The two differ
  only when the scene draws the materials in another order. Parts with another material and
  no UVs take one flat color from the texture.
- **Texture maps:** normal, occlusion, emissive and metallic-roughness maps are left out. A
  color texture that uses a second UV set or a transform is left out too, because sampling the
  first UV set would misplace it.
- **Vertex attributes:** unknown sets are left out. Tangents are left out without a notice,
  since they only orient normal maps.
- **Skeletons, animation and morph targets:** the mesh is imported in its stored shape. The
  format says that a skinned node's own transform is ignored, so it is not applied.
- **Zero-area triangles** are removed. A zero-length normal takes the direction of the
  remaining triangles around it. A model without any triangle that has area is invalid.

Malformed references, colors, indices and required extensions are still errors.
Removed triangles still count toward the triangle limit, and repeated vertex buffers have a
separate scan limit, so leaving content out cannot hide the cost of reading it.

## Limits

Joint matrices are not evaluated. A file whose skeleton rescales or turns the mesh at rest
therefore imports with its stored size and direction, as in Qt. Per-triangle materials remain
in #66 and #67, and the catalog quarantine is unchanged.

## Verification

Reader tests cover each omission, material order, missing UVs, mirrored zero-area geometry
and filled normals. An archive test checks the warning. Real files from Blender and other
tools have not been checked yet.
