// SPDX-License-Identifier: MIT
#include "ExperimentalFishIdleFbx.h"
#include "BakedMesh.h"
#include "Cancellation.h"
#include "GeneratedRigDrawOwner.h"
#include "GroundedFishIdleFbx.h"
#include <algorithm>
#include <optional>

using namespace dust3d;
using namespace dust3d::native;

struct Dust3DExperimentalFishIdleFbx {
    OwnedFbxDocument document;
};

static Dust3DExperimentalFishIdleFbx* createFishIdleFbx(
    const uint8_t* archive, size_t archiveSize, const Dust3DGeneratedRigBoneInput* bones, size_t boneCount,
    const Dust3DExperimentalFishIdleFbxClipID* ids, size_t clipCount, const Dust3DGeneratedRigOptions* options,
    const Dust3DBakeOptions* bakeOptions, const Dust3DSourceBakeOptions* sourceOptions, size_t maximumFbxBytes, Dust3DError* error)
{
    setError(error, DUST3D_STATUS_OK, "");
    try {
        if (!ids || !clipCount || clipCount > 128)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Animated FishIdle FBX requires selected clip identities.");
        if (maximumFbxBytes <= sizeof(OwnedFbxDocument) || maximumFbxBytes > 256 * 1024 * 1024)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "Animated FishIdle FBX exceeds its writer quota.");
        const auto config = options ? *options : dust3d_generated_rig_default_options();
        if (config.version != 1 || config.struct_size != sizeof(config))
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Unsupported FishIdle FBX rig options.");
        if (bakeOptions && (bakeOptions->struct_size != sizeof(*bakeOptions) || bakeOptions->cancellation != config.cancellation || !bakeOptions->maximum_uv_payload_bytes || !bakeOptions->maximum_bake_payload_bytes))
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Animated FBX bake options require explicit budgets and a shared token.");
        if (sourceOptions && sourceOptions->legacy.cancellation && sourceOptions->legacy.cancellation != config.cancellation)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Animated FBX bake and rig cancellation tokens must agree.");
        checkCancellation(config.cancellation);
        std::vector<std::string_view> requested;
        requested.reserve(clipCount);
        for (size_t index = 0; index < clipCount; ++index) {
            if (!ids[index].id || !ids[index].length || ids[index].length > 1024)
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Invalid animated FishIdle clip identity span.");
            requested.emplace_back(ids[index].id, ids[index].length);
        }
        std::string rigType;
        auto clips = readSelectedClips(archive, archiveSize, requested,
            config.cancellation ? &config.cancellation->cancelled : nullptr, rigType);
        checkCancellation(config.cancellation);
        std::unique_ptr<Snapshot> authored;
        std::optional<FishIdleFbxBakeInput> bake;
        auto sourceSettings = sourceOptions ? *sourceOptions : Dust3DSourceBakeOptions {};
        sourceSettings.legacy.cancellation = config.cancellation;
        if (bakeOptions || sourceOptions) {
            std::string warning;
            authored = readDocumentMetadata(archive, archiveSize, warning);
            bake.emplace(FishIdleFbxBakeInput { *authored, sourceOptions ? sourceSettings.legacy : *bakeOptions });
        }
        auto source = sourceOptions ? prepareGeneratedRigSource(archive, archiveSize, rigType.data(), rigType.size(), bones, boneCount, config,
                                          &sourceSettings, GeneratedRigImportMode::sourceExport)
                                    : prepareGeneratedRigSource(archive, archiveSize, rigType.data(), rigType.size(), bones, boneCount, config);
        if (sourceOptions)
            bake->sources = source.bake.get();
        auto document = encodeGroundedFishIdleFbx(*source.input, source.rig, clips, nullptr,
            source.options, { maximumFbxBytes, 65536 }, bake ? &*bake : nullptr);
        checkCancellation(config.cancellation);
        return new Dust3DExperimentalFishIdleFbx { std::move(document) };
    } catch (const RigFinalDataError& cause) {
        const auto status = cause.failure() == RigFinalDataFailure::invalidData ? DUST3D_STATUS_INVALID_DOCUMENT
            : cause.failure() == RigFinalDataFailure::limitExceeded             ? DUST3D_STATUS_LIMIT_EXCEEDED
                                                                                : DUST3D_STATUS_CANCELLED;
        setError(error, status, cause.what());
    } catch (const DocumentError& cause) {
        setError(error, cause.status(), cause.what());
    } catch (const PositionQuantizationError& cause) {
        setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, cause.what());
    } catch (const TextureBakeError& cause) {
        const auto status = cause.code() == TextureBakeErrorCode::cancelled ? DUST3D_STATUS_CANCELLED
            : cause.code() == TextureBakeErrorCode::limitExceeded           ? DUST3D_STATUS_LIMIT_EXCEEDED
            : cause.code() == TextureBakeErrorCode::invalidInput            ? DUST3D_STATUS_INVALID_DOCUMENT
                                                                            : DUST3D_STATUS_GENERATION_FAILED;
        setError(error, status, cause.what());
    } catch (const UvAtlasError& cause) {
        const auto status = cause.code() == UvAtlasErrorCode::cancelled ? DUST3D_STATUS_CANCELLED
            : cause.code() == UvAtlasErrorCode::limitExceeded           ? DUST3D_STATUS_LIMIT_EXCEEDED
            : cause.code() == UvAtlasErrorCode::invalidInput            ? DUST3D_STATUS_INVALID_DOCUMENT
                                                                        : DUST3D_STATUS_GENERATION_FAILED;
        setError(error, status, cause.what());
    } catch (const std::bad_alloc& cause) {
        setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, cause.what());
    } catch (const std::exception& cause) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, cause.what());
    } catch (...) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, "Unknown animated FishIdle FBX failure.");
    }
    return nullptr;
}

Dust3DExperimentalFishIdleFbx* dust3d_experimental_fish_idle_fbx_create(
    const uint8_t* archive, size_t archiveSize, const Dust3DGeneratedRigBoneInput* bones, size_t boneCount,
    const Dust3DExperimentalFishIdleFbxClipID* ids, size_t clipCount, const Dust3DGeneratedRigOptions* options,
    size_t maximumFbxBytes, Dust3DError* error)
{
    return createFishIdleFbx(archive, archiveSize, bones, boneCount, ids, clipCount, options, nullptr, nullptr, maximumFbxBytes, error);
}

Dust3DExperimentalFishIdleFbx* dust3d_experimental_fish_idle_fbx_create_baked(
    const uint8_t* archive, size_t archiveSize, const Dust3DGeneratedRigBoneInput* bones, size_t boneCount,
    const Dust3DExperimentalFishIdleFbxClipID* ids, size_t clipCount, const Dust3DGeneratedRigOptions* options,
    const Dust3DBakeOptions* bake, size_t maximumFbxBytes, Dust3DError* error)
{
    if (!bake) {
        setError(error, DUST3D_STATUS_INVALID_DOCUMENT, "Textured FishIdle FBX requires bake options.");
        return nullptr;
    }
    return createFishIdleFbx(archive, archiveSize, bones, boneCount, ids, clipCount, options, bake, nullptr, maximumFbxBytes, error);
}

Dust3DExperimentalFishIdleFbx* dust3d_experimental_fish_idle_fbx_create_with_models(
    const uint8_t* archive, size_t archiveSize, const Dust3DGeneratedRigBoneInput* bones, size_t boneCount,
    const Dust3DExperimentalFishIdleFbxClipID* ids, size_t clipCount, const Dust3DGeneratedRigOptions* options,
    const Dust3DSourceBakeOptions* bake, size_t maximumFbxBytes, Dust3DError* error)
{
    if (!bake) {
        setError(error, DUST3D_STATUS_INVALID_DOCUMENT, "Animated FBX with imported models requires bake options.");
        return nullptr;
    }
    return createFishIdleFbx(archive, archiveSize, bones, boneCount, ids, clipCount, options, nullptr, bake, maximumFbxBytes, error);
}

const uint8_t* dust3d_experimental_fish_idle_fbx_bytes(const Dust3DExperimentalFishIdleFbx* owner)
{
    return owner ? owner->document.bytes().data() : nullptr;
}

size_t dust3d_experimental_fish_idle_fbx_size(const Dust3DExperimentalFishIdleFbx* owner)
{
    return owner ? owner->document.bytes().size() : 0;
}

void dust3d_experimental_fish_idle_fbx_destroy(Dust3DExperimentalFishIdleFbx* owner)
{
    delete owner;
}
