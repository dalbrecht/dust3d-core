# ADR 0213: Keep base textures when mip ownership is unproven

A valid base bake can contain procedural UV triangles whose corners cannot be assigned to one proven atlas island. Source mip generation keeps the base bake and reports LOD zero in this case. Guessing the charts’ ownership could blend unrelated surfaces during filtering.

The baker still rejects mismatched UV provenance, malformed charts, quota violations and cancellation. If a base-only result carries an ownership warning, the native owner preserves it alongside any existing warning and charges growth in retained storage.

The Core API and package origin are unchanged. The Apple integration requires a reviewed Core pin and separate viewer, editor and preview acceptance. See Core #59 and SwiftUI #180.
