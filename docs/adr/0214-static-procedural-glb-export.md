# ADR 0214: Owned static procedural GLB export

The Core C API provides an owned GLB 2.0 result for supported static procedural input. The exporter uses original generated triangles, retains available vertex and corner attributes, and preserves component identity through the existing part metadata convention.

The first stage accepts untextured static content with supported material defaults. The reader rejects ambiguous authored XML, models with imported geometry, unsupported surface effects, and authored rig or animation data. Byte quotas, cancellation, and exception containment remain at the API boundary. This change leaves the quarantined GLB material catalog unavailable.

The GLB reader validates the exported `_PART` accessor on re-import. It preserves
the original asset without assigning editor component roles from that metadata.

Contracts cover bounded output, round-trip topology, unsupported authorship, and preservation of an existing output on failed preparation. Swift bindings, editor and headless publication, textured materials, and rigged or animated output require separate integration and acceptance.
