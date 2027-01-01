# ADR 0216: GLB scene transforms and instances

Issues: #64, #65. This extends ADR 0016, which refused any transformed or nested model.

## Decision

`GlbScene` resolves the selected glTF scene into a list of mesh instances with composed
transforms. `GlbReader` decodes each instance and returns one combined model, as before.
No C ABI, dependency or archive format changes.

- The scene is `scene`, or the first one. Without scenes, all root nodes are used. Without
  nodes, the file must have exactly one mesh.
- A node has either a matrix or translation, rotation and scale, applied as T * R * S. A
  local matrix with shear is rejected, as the format requires. Shear that comes from a
  rotated child under a stretched parent is valid and kept.
- Normals use the inverse transpose. A mirroring transform reverses triangle winding, and
  texture corners follow it.
- A node that flattens its mesh is unsupported, because its normals are undefined. Repeated
  parents, cycles, bad references and nonfinite values are invalid.
- Skins, morph weights and animations are still refused. Cameras and empty nodes draw nothing.
- All instances must still share one material.

Qt ignores transforms, nesting and every mesh after the first. This reads the file as
authored instead.

## Limits

A file may have 10,000 nodes. The existing vertex, triangle and coordinate limits apply
after instancing and transformation. Repeated instances may scan at most eight times the
vertex limit, so many small instances cannot share one huge vertex buffer.

The reader checks for degenerate triangles before transforming them. A small node scale
therefore does not turn valid triangles into errors.

## Verification

Tests compare hand-computed positions and normals for translation, rotation, nonuniform
scale, matrix, mirror, shear and nesting in both reader modes. An archive test compares a
nested, mirrored model with a separately transformed copy through mesh generation. Real
files from Blender and other tools have not been checked yet.
