// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_GROUNDED_FISH_IDLE_FBX_H_
#define DUST3D_NATIVE_GROUNDED_FISH_IDLE_FBX_H_

#include "FbxMeshScene.h"
#include "FinalRigGeneration.h"
#include "include/Dust3DBridge.h"

namespace dust3d::native {
struct FishIdleFbxClipInput {
    std::string name;
    AnimationParams parameters;
    std::string clipType = "FishIdle";
};

/// Everything a file writer needs from one grounded rig and its evaluated clips.
struct GroundedClips {
    FinalRigGeneration final;
    RigStructure rig;
    std::vector<RigAnimationClip> clips;
    /// Retained quota left after the rig and staged keys.
    size_t remainingBytes = 0;
};

/// Evaluate clips on the grounded rig whose weights the returned Object carries.
/// No clips is valid and yields the rest pose alone.
GroundedClips prepareGroundedClips(const GeneratedRigInput&, const RigStructure&,
    const std::vector<FishIdleFbxClipInput>&, const RigFinalDataOptions&);

/// Read unique authored clips in request order and check that they match the authored rig.
std::vector<FishIdleFbxClipInput> readSelectedClips(const uint8_t* archive, size_t archiveSize,
    const std::vector<std::string_view>& requested, const std::atomic_bool* cancellation, std::string& rigType);

struct GeneratedRigDrawBakeInput;
struct FishIdleFbxBakeInput {
    const Snapshot& authored;
    Dust3DBakeOptions options;
    /// Source bake prepared with the rig, for documents with imported models. Replaces the procedural bake.
    GeneratedRigDrawBakeInput* sources = nullptr;
};

/// Source-only route for authored FishIdle clips. The final grounded original
/// Object, skin bindings and animation keys must come from one generated rig.
/// The logical quota includes retained key staging and output bytes, not
/// the writer's transient node tree or evaluator workspace.
OwnedFbxDocument encodeGroundedFishIdleFbx(const GeneratedRigInput&, const RigStructure&,
    const std::vector<FishIdleFbxClipInput>&, const FbxSceneMaterial*, const RigFinalDataOptions&,
    FbxDocumentLimits = {}, const FishIdleFbxBakeInput* = nullptr);
}
#endif
