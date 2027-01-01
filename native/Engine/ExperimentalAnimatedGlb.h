// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_EXPERIMENTAL_ANIMATED_GLB_H_
#define DUST3D_NATIVE_EXPERIMENTAL_ANIMATED_GLB_H_

#include "ExperimentalFishIdleFbx.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Dust3DExperimentalAnimatedGlb Dust3DExperimentalAnimatedGlb;

/* Write a rigged, textured GLB from an authored rig: the grounded mesh with skin weights,
   its joints, baked atlas textures, and the selected authored clips in caller order.
   clip_count may be zero, which writes the rig in its rest pose. All spans are borrowed
   for this call only. bones is the template for the document's authored rig type.
   bake is required; zero sizes and budgets select its defaults, and its cancellation must
   be NULL or equal the rig options' token. Images are straight RGBA8 except the strictly
   increasing premultiplied_indices, as in dust3d_fbx_export_load_with_premultiplied_images.
   maximum_png_bytes: zero selects 64 MiB, maximum 64 MiB, shared by every map.
   maximum_glb_bytes: zero selects 64 MiB, maximum 256 MiB, the complete file.
   Imported models reject here. A clip that does not match the rig fails the whole export.
   Returns independent owned bytes, or NULL with a typed error. No files are written. */
Dust3DExperimentalAnimatedGlb* dust3d_experimental_animated_glb_create(
    const uint8_t* archive, size_t archive_size, const Dust3DGeneratedRigBoneInput* bones, size_t bone_count,
    const Dust3DExperimentalFishIdleFbxClipID* ids, size_t clip_count, const Dust3DGeneratedRigOptions*,
    const Dust3DBakeOptions* bake, const size_t* premultiplied_indices, size_t premultiplied_count,
    size_t maximum_png_bytes, size_t maximum_glb_bytes, Dust3DError*);
/* Like create, and also accepts imported models, whose textures join the atlas as in
   dust3d_glb_export_load_source_textured. bake needs one decoded image for each textured
   model; zero budgets select its defaults. */
Dust3DExperimentalAnimatedGlb* dust3d_experimental_animated_glb_create_with_models(
    const uint8_t* archive, size_t archive_size, const Dust3DGeneratedRigBoneInput* bones, size_t bone_count,
    const Dust3DExperimentalFishIdleFbxClipID* ids, size_t clip_count, const Dust3DGeneratedRigOptions*,
    const Dust3DSourceBakeOptions* bake, size_t maximum_png_bytes, size_t maximum_glb_bytes, Dust3DError*);
/* Borrow bytes until destruction; null owner returns null/zero. */
const uint8_t* dust3d_experimental_animated_glb_bytes(const Dust3DExperimentalAnimatedGlb*);
size_t dust3d_experimental_animated_glb_size(const Dust3DExperimentalAnimatedGlb*);
void dust3d_experimental_animated_glb_destroy(Dust3DExperimentalAnimatedGlb*);

#ifdef __cplusplus
}
#endif

#endif
