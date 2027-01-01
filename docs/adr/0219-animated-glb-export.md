# ADR 0219: Rigged and animated GLB export

`dust3d_experimental_animated_glb_create` writes one GLB with the textured mesh from ADR 0218, its skin,
its joints and the selected authored clips. It belongs to the animation product, because evaluating clips
needs the animation generators. With no clip it writes the rig in its rest pose.

It uses the same grounded mesh, rig and evaluated clips as the animated FBX export. That preparation moved
out of the FBX encoder into `prepareGroundedClips`, so both formats carry the same bones, weights and keys.

The layout follows the Qt exporter. Node 0 holds the skinned mesh, node 1 is `Armature`, and joints follow
in rig order. Joints store translation and rotation only, since rig transforms are rigid. Each clip keeps its
Qt record under `animation.extras.dust3dClip`: type, rig, duration, loop, poses, events and movement.

Three details need care for other players:

- A vertex without any weight would collapse to the origin, so it follows the first root joint.
- `q` and `-q` are the same rotation. Neighboring keys stay on one side, so players take the short arc.
- Each clip uses one buffer view with an accessor range for each joint. Tables still grow with joints and
  clips, so the JSON limit for these files is 64 MiB. The importer's limit is unchanged.

Bake options are required. PNG data and the complete file have separate quotas. Every clip must match the
document's rig type. Duplicate or unknown clips reject the whole export, and imported models still reject.

Textured FBX refused a model when one sliver had no place in the atlas. The fox fixture has ten such
triangles. Both formats now share the completion from ADR 0218. `selectFbxAtlasGeometry` itself stays strict.

Contracts rebuild world transforms from the written nodes and keys and compare them with the source rig.
They also cover the bind pose, weights, unbound vertices, quotas, cancellation, invalid rigs and a rig with
no clips. All seven animation fixtures in the app repository, and the fox without clips, passed the Khronos
glTF validator with no errors or warnings. Three.js rendered the fox, goblin and bluebird. Those checks ran by
hand and are not part of CI. No file was compared with Qt output.
