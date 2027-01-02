# ADR 0223: Return smaller texture levels for plain models

Only the source baker, which handles documents with imported models, could return smaller texture levels. Most documents have no imported model and use the plain baker, so their textures had the base level only.

Add `dust3d_baked_mesh_load_with_mips` next to `dust3d_baked_mesh_load`, with the same level accessors as the source baker. The plain baker keeps making the base maps. `SourceTextureBaker::buildLevels` then filters them with the code that the source baker uses, so both follow the isolation rules of ADR 0060. Both use the chart spacing of ADR 0222.

The plain baker was not replaced by the source baker for these documents. That would bake every map twice and change which optional maps exist.

If a mapped triangle fits no single chart, or a level cannot keep charts apart, the result has fewer levels or only the base. That is not an error, and the caller sees it in the level count. The bake quota covers the base and every level. `dust3d_baked_mesh_load` keeps its layout, output and quota.

## Density of imported charts

Callers that want detailed procedural charts ask for a high atlas density, such as the 4096 that the original app uses. The same number also set the density of imported triangles. At a high density, a small imported triangle could fall between texels, and the bake failed.

The atlas with imported charts now uses at most one unit for three texels of the smallest map. The packer never makes a chart narrower than one unit, so each imported triangle covers a texel center. Small imported triangles get more room than their area asks for. Very large numbers of imported triangles can still run out of texels.
