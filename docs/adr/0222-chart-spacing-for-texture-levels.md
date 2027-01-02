# ADR 0222: Space charts for the texture levels that were asked for

The source baker only returns a smaller texture level when no texel of that level can mix two charts. The inherited spacing of 0.5% on each side of a chart is about one texel in a 256 map, so a document with more than one chart never got a smaller level. Single-chart documents did.

When a caller asks for levels, lay out the atlas with enough space for them. Each side of a chart needs one texel of the smallest map at the smallest level. Only maps that the document needs count, so the size set for an absent normal map has no effect. Start with the number of levels requested and take the first one that passes two limits:

- The spacing takes at most 15% of the atlas width when charts stand in rows. More levels are not worth a visibly softer base texture.
- The smallest chart still covers a texel at that level. Otherwise no spacing helps, and the layout stays as it was.

The procedural charts sit in a region that is scaled down inside an atlas with imported models, so their spacing is divided by the size of that region.

The baker still checks every level on the finished layout, as ADR 0060 describes. The spacing makes a level likely, and the check decides. Callers that ask for the base texture only, including all exports, keep their layout byte for byte.

Models whose imported triangles each need their own chart run out of room after about 70 triangles at 256 texels, and keep the base texture only. Joining neighboring imported triangles into shared charts would be needed for those.
