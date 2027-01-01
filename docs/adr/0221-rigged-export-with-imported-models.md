# ADR 0221: Rigged export with imported models

The animated GLB and FBX exports refused documents with imported models. Qt rigs and exports such documents:
an imported vertex has no source node, so it follows the nearest bound vertex. The animated preview already did the same.

## Decision

`dust3d_experimental_animated_glb_create_with_models` and `dust3d_experimental_fish_idle_fbx_create_with_models`
take the source bake options from ADR 0220. Procedural documents give a correct result there too, but callers should keep the
older entry points for them, because those build mipmaps.

The rig input and the bake come from one read of the archive. `GeneratedRigImportMode::sourceExport` marks that use.
The preview charges the bake budgets against its output quota and needs them to be explicit. A file writer has its own
file and image quotas, so zero budgets select the bake defaults here.

Skin weights, joints and clips come from the same preparation as in ADR 0219. Materials, atlas and sampler follow ADR 0220.

## Limits

- A document still needs a procedural part that defines the skeleton. An imported model cannot name bones.
- Skeletons and clips inside an imported GLB stay out, as ADR 0217 reports at import.

## Verification

A contract combines the rigged fish with the textured fixture model. It checks the skin, the clip, both materials,
the weights of every imported corner, the shared color map in FBX, quotas, cancellation and a missing image. The Khronos
glTF validator reported no errors or warnings for that GLB. That check ran once by hand. No file was compared with a Qt export.
