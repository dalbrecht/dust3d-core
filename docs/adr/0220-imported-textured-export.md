# ADR 0220: Textured export of imported models

ADR 0218 and the baked FBX mode refuse documents with imported GLB models, because their atlas bake
knows only procedural surfaces. Qt assigns the imported texture to the component and bakes it into the exported atlas.

## Decision

`dust3d_glb_export_load_source_textured` and `dust3d_fbx_export_load_source_textured` use the source-aware
bake that the textured preview already uses. The caller decodes each model's image, as for the preview.
The older entry points keep their contracts.

Both files contain the original double-precision triangles. The bake works on the preview's triangles, so its UVs
are moved back by original triangle index. Slivers that collapse in the preview take a texel from a
neighbor, as in ADR 0218.

In GLB, imported alpha mode, cutoff and side settings survive. Triangles that differ in them get their own
material and primitive. All primitives share one set of corner attributes and one set of maps. A procedural triangle
blends only when its own color is translucent, so one imported cutout does not change the rest of the model. A document
with one policy still writes one primitive without indices. A triangle that collapses in the preview has no visible area
and shares a neighbor's material.

The atlas packs a chart for each imported triangle, and ordinary mipmaps would blend neighboring charts. The GLB sampler
therefore filters linearly without mipmaps. FBX has no such setting, so an importer that builds mipmaps can show seams
at a distance.

FBX keeps its single material. It has no standard cutoff or side setting, so those are left out.

The source bake now accepts a color image on an imported part's component, which ADR 0024 refused. Qt saves a model's
texture that way, and its users can pick another image. As in Qt, the image replaces the model's texture, base color and
vertex colors. The model's alpha settings, sampler, metallic, roughness and emissive values stay. Triangles without
authored UVs keep the model's own material. A component image without decoded pixels still rejects.

## Limits

- GLB with a rig still rejects here. FBX leaves the rig out, as in the baked FBX mode.
- Content that the importer leaves out (ADR 0217) is named in the export warning.

## Verification

Contracts compare the embedded maps and UVs with an independent source bake, check material separation in a mixed
document, import the results again, and cover quotas, cancellation and missing images. The Khronos glTF
validator reported no errors or warnings for the imported and mixed samples. That check ran once by hand.
No file was compared with a Qt export.
