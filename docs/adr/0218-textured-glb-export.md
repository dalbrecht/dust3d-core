# ADR 0218: Textured static GLB export

`dust3d_glb_export_load_textured` writes procedural geometry with its baked atlas as embedded PNG
textures. It uses the same atlas bake as the baked FBX export, so both formats carry the same maps.
The untextured entry point from ADR 0214 keeps its stricter contract.

The file holds one material. It always has a color map. Normal, metallic-roughness and emissive maps
are written only when the bake produced them. Metallic and roughness share one image, with roughness in
green and metallic in blue, as glTF requires. The bake has no ambient occlusion, so none is declared.
The sampler matches the Qt exporter.

Vertex colors are not written, because viewers would multiply them into the baked colors. The material
blends only when an authored color is translucent. Transparency inside a color image stays in the color
map, but the material remains opaque, as in the Qt and FBX exports. Otherwise one soft-edged decal would
make a whole model sort as transparent.

Dense models can contain triangles that collapse when positions become 32-bit floats. Textured output
keeps them, as the Qt exporter does, and gives their unusable normals the preview's up direction.

Imported models and authored rigs still reject with a typed cause. Rigs need joints, weights and clips in
the same file, and imported models need a source-aligned atlas. Settings that only affect a rig do not
block a model without one.

Contracts compare each embedded map with an independent bake and each UV with the atlas. They also cover
translucency, color images, hollow parts, quotas, cancellation and re-import. The Khronos glTF validator
reported no errors or warnings for the twelve procedural fixtures in the core and app repositories that
this path accepts. That check ran once by hand and is not part of CI.
