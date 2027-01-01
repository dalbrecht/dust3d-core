// SPDX-License-Identifier: MIT
// Executed by the opt-in private animation runtime contract target.
#include "ExperimentalAnimatedGlb.h"
#include "ExperimentalFishIdle.h"
#include "fish_idle_pcm_fixture.h"
#include <cassert>
#include <iterator>
#include <json/json.hpp>
#include <memory>
#include <string_view>

void checkSelectedAnimatedGlbOwner()
{
    using Owner = std::unique_ptr<Dust3DExperimentalAnimatedGlb, decltype(&dust3d_experimental_animated_glb_destroy)>;
    Dust3DError error {};
    auto config = dust3d_generated_rig_default_options();
    Dust3DBakeOptions bake {};
    bake.struct_size = sizeof(bake);
    bake.atlas_texture_size = bake.color_size = 256;
    bake.normal_size = bake.material_size = 128;
    const Dust3DExperimentalFishIdleFbxClipID id { fishAnimationId, std::size(fishAnimationId) - 1 };
    const Dust3DExperimentalFishIdleFbxClipID duplicate[] { id, id };
    const Dust3DExperimentalFishIdleFbxClipID unknown { "missing", 7 };
    const auto create = [&](const Dust3DExperimentalFishIdleFbxClipID* ids, size_t count, const Dust3DBakeOptions* settings, size_t png, size_t glb) {
        return Owner(dust3d_experimental_animated_glb_create(fishArchive, std::size(fishArchive), fishBones, std::size(fishBones),
                         ids, count, &config, settings, nullptr, 0, png, glb, &error),
            dust3d_experimental_animated_glb_destroy);
    };
    const auto parse = [](const Owner& owner) {
        const auto* bytes = dust3d_experimental_animated_glb_bytes(owner.get());
        const auto size = dust3d_experimental_animated_glb_size(owner.get());
        assert(bytes && size > 28 && std::string_view(reinterpret_cast<const char*>(bytes), 4) == "glTF");
        const size_t length = bytes[12] | (bytes[13] << 8) | (bytes[14] << 16) | (size_t(bytes[15]) << 24);
        assert(length < size - 28);
        return nlohmann::json::parse(bytes + 20, bytes + 20 + length);
    };

    assert(!create(duplicate, 2, &bake, 0, 0) && error.status == DUST3D_STATUS_INVALID_DOCUMENT);
    assert(!create(&unknown, 1, &bake, 0, 0) && error.status == DUST3D_STATUS_INVALID_DOCUMENT);
    assert(!create(nullptr, 1, &bake, 0, 0) && error.status == DUST3D_STATUS_INVALID_DOCUMENT);
    assert(!create(&id, 1, nullptr, 0, 0) && error.status == DUST3D_STATUS_INVALID_DOCUMENT);
    assert(!create(&id, 1, &bake, 0, 1024) && error.status == DUST3D_STATUS_LIMIT_EXCEEDED);
    assert(!create(&id, 1, &bake, 57, 0) && error.status == DUST3D_STATUS_LIMIT_EXCEEDED);
    std::unique_ptr<Dust3DCancellationToken, decltype(&dust3d_cancellation_token_destroy)> token(
        dust3d_cancellation_token_create(&error), dust3d_cancellation_token_destroy);
    dust3d_cancellation_token_cancel(token.get());
    config.cancellation = token.get();
    assert(!create(&id, 1, &bake, 0, 0) && error.status == DUST3D_STATUS_CANCELLED);
    config.cancellation = nullptr;

    const auto animated = create(&id, 1, &bake, 0, 0);
    assert(animated && error.status == DUST3D_STATUS_OK);
    const auto document = parse(animated);
    const auto joints = document.at("skins").at(0).at("joints").size();
    assert(joints == std::size(fishBones));
    const auto& attributes = document.at("meshes").at(0).at("primitives").at(0).at("attributes");
    for (const auto* name : { "POSITION", "NORMAL", "TEXCOORD_0", "JOINTS_0", "WEIGHTS_0", "_PART" })
        assert(attributes.count(name));
    assert(!attributes.count("COLOR_0"));
    assert(document.at("materials").at(0).at("pbrMetallicRoughness").count("baseColorTexture"));
    assert(document.at("animations").size() == 1);
    const auto& clip = document.at("animations").at(0);
    assert(clip.at("channels").size() == joints * 2);
    const auto& metadata = clip.at("extras").at("dust3dClip");
    assert(metadata.at("rigType") == "Fish" && metadata.at("animationType") == "FishIdle");
    const auto& times = document.at("accessors").at(clip.at("samplers").at(0).at("input").get<size_t>());
    assert(times.at("count") == metadata.at("keyFrameCount") && times.at("min").at(0) == 0);

    const auto rest = create(nullptr, 0, &bake, 0, 0);
    assert(rest && error.status == DUST3D_STATUS_OK);
    const auto restDocument = parse(rest);
    assert(!restDocument.count("animations") && restDocument.at("skins") == document.at("skins") && restDocument.at("nodes") == document.at("nodes"));
    assert(!dust3d_experimental_animated_glb_bytes(nullptr) && !dust3d_experimental_animated_glb_size(nullptr));
}
