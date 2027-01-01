# ADR 0215: Register the animation product by default

`Dust3DExperimentalAnimation` was registered only when `DUST3D_EXPERIMENTAL_ANIMATION=1`
was set while SwiftPM evaluated the manifest. An app that depends on this package
cannot set that variable from its own manifest, so a normal app build could never
link the animation runtime.

The product and its tests are now always registered. `Dust3DEngine` is unchanged and
does not depend on it, so consumers that do not name the product link no animation
code. The existing name and C API stay, because the app already uses them.

Evaluation keeps its bounds and validation. This decision does not claim Qt motion
parity, and it does not close #95. The GLB material catalog stays quarantined.
