#include "AtlasUvCompletion.h"
#include "BakedMesh.h"
#include "FbxAtlasGeometry.h"
#include "FbxGeometrySelection.h"
#include "GeneratedRigInput.h"
#include "GenerationPipeline.h"
#include "GlbGeometry.h"
#include "ImportedModels.h"
#include "ImportedSurface.h"
#include "ObjDocument.h"
#include "SourceBakedMesh.h"
#include "SourceProvenance.h"
#include "UvMetadata.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <dust3d/base/string.h>
#include <dust3d/mesh/mesh_generator.h>
#include <mutex>
#include <numeric>
#include <tuple>

namespace dust3d {
namespace native {
    Color sourceCornerColor(const Object& object, size_t triangleIndex, size_t corner)
    {
        const auto vertexIndex = object.triangles.at(triangleIndex).at(corner);
        if (triangleIndex < object.triangleVertexColors.size() && object.triangleVertexColors[triangleIndex])
            return object.triangleVertexColors[triangleIndex]->at(corner);
        return vertexIndex < object.vertexColors.size() ? object.vertexColors[vertexIndex] : Color(0.65, 0.7, 0.8);
    }

    namespace {
        void validateGenerationOutputs(const GenerationOutputs& outputs)
        {
            if (outputs.purpose != GenerationPurpose::preview && outputs.purpose != GenerationPurpose::originalExport && outputs.purpose != GenerationPurpose::rigInputOnly)
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Unknown generation output purpose.");
            if (outputs.purpose == GenerationPurpose::rigInputOnly
                && (!outputs.rigInput || outputs.previewVertexIndices || outputs.sources || outputs.uvs || outputs.baked
                    || outputs.surfaces || outputs.sourceBaked || outputs.fbxGeometry || outputs.objDocument || outputs.glbDocument || outputs.images || outputs.useFbxAtlasUvs))
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Rig-input-only generation requires its owner and no other output hooks.");
            if (outputs.rigInput && outputs.maximumRigInputBytes > 256 * 1024 * 1024)
                throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "Generated rig input quota exceeds 256 MiB.");
            if (outputs.purpose == GenerationPurpose::originalExport) {
                if ((!outputs.fbxGeometry && !outputs.objDocument && !outputs.glbDocument) || outputs.sources || outputs.surfaces || outputs.sourceBaked || outputs.previewVertexIndices || outputs.rigInput)
                    throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Original exports require an export owner and cannot return render source descriptors.");
                if (!outputs.glbDocument && ((outputs.uvs && !outputs.fbxGeometry) || (outputs.baked && (!outputs.uvs || !outputs.useFbxAtlasUvs))))
                    throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Original baked export requires aligned FBX atlas outputs.");
            }
            if (outputs.glbDocument && !outputs.sourceBaked && (outputs.purpose != GenerationPurpose::originalExport || bool(outputs.uvs) != bool(outputs.baked)))
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "GLB export requires original geometry and either a complete atlas bake or none.");
            if (outputs.glbDocument && outputs.sourceBaked && (outputs.uvs || outputs.baked))
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "GLB export accepts one atlas bake.");
            if (outputs.useFbxAtlasUvs && (!outputs.fbxGeometry || bool(outputs.uvs) == bool(outputs.sourceBaked)))
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "FBX atlas export requires geometry and UV generation outputs.");
            if (outputs.fbxGeometry)
                planFbxGeometrySelection(1, 1, 1, false, false, outputs.maximumFbxGeometryBytes);
            if (outputs.objDocument)
                planObjGeometry(1, 1, outputs.maximumObjPayloadBytes);
        }
        void checkOutputCancellation(const GenerationOutputs& outputs)
        {
            checkCancellation(outputs.cancellation);
            if (outputs.baked)
                checkCancellation(outputs.baked->cancellation());
            if (outputs.sourceBaked)
                checkCancellation(outputs.sourceBaked->cancellation());
        }
        struct PreparedExports {
            std::unique_ptr<OwnedObjDocument> obj;
            std::vector<uint8_t> glb;
            std::unique_ptr<FbxGeometrySelection> fbx;
        };
        /// Move packed source UVs back onto the original triangles. Triangles that collapse in the
        /// float preview have no record and stay unknown.
        UvAtlas originalSourceAtlas(const Object& object, const std::vector<size_t>& originals, const SourceBakedData& bake)
        {
            if (originals.size() != bake.triangles.size())
                throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "Source bake records are not aligned with the original geometry.");
            UvAtlas result;
            result.triangleUvs.resize(object.triangles.size());
            result.triangleUvKnown.resize(object.triangles.size());
            for (size_t index = 0; index < originals.size(); ++index) {
                const auto& record = bake.triangles[index];
                if (!record.uv_known)
                    continue;
                auto& uvs = result.triangleUvs.at(originals[index]);
                for (size_t corner = 0; corner < 3; ++corner)
                    uvs[corner] = { record.uv[corner][0], record.uv[corner][1] };
                result.triangleUvKnown[originals[index]] = 1;
            }
            return result;
        }
        /// Keep each imported model's alpha and side settings. Other triangles blend only when their
        /// own authored color is translucent. Triangles that collapse in the float preview have no record
        /// and no visible area, so they share a neighbor's material instead of adding one.
        void assignSourceMaterials(const Object& object, const std::vector<size_t>& originals, const SourceBakedData& bake, GlbTextures& textures)
        {
            std::vector<SourceTexturePolicy> policies(object.triangles.size());
            std::vector<uint8_t> isModel(object.triangles.size());
            std::vector<uint8_t> hasRecord(object.triangles.size());
            for (size_t index = 0; index < originals.size(); ++index) {
                const auto& record = bake.triangles[index];
                hasRecord[originals[index]] = 1;
                if (record.model_index == SIZE_MAX || !record.policy_known)
                    continue;
                isModel[originals[index]] = 1;
                auto& policy = policies[originals[index]];
                policy.alphaMode = record.alpha_mode == DUST3D_IMPORTED_ALPHA_MASK ? SourceTextureAlphaMode::mask
                    : record.alpha_mode == DUST3D_IMPORTED_ALPHA_BLEND             ? SourceTextureAlphaMode::blend
                                                                                   : SourceTextureAlphaMode::opaque;
                policy.alphaCutoff = record.alpha_cutoff;
                policy.isDoubleSided = record.is_double_sided;
            }
            std::map<std::tuple<SourceTextureAlphaMode, double, bool>, uint32_t> known;
            textures.triangleMaterials.reserve(object.triangles.size());
            for (size_t face = 0; face < object.triangles.size(); ++face) {
                if (!hasRecord[face]) {
                    // The first recorded triangle always creates material zero.
                    textures.triangleMaterials.push_back(face ? textures.triangleMaterials.back() : 0);
                    continue;
                }
                auto& policy = policies[face];
                for (size_t corner = 0; !isModel[face] && corner < 3; ++corner) {
                    if (sourceCornerColor(object, face, corner).alpha() < 1)
                        policy.alphaMode = SourceTextureAlphaMode::blend;
                }
                // The cutoff has no meaning outside mask mode and must not split a material.
                const auto cutoff = policy.alphaMode == SourceTextureAlphaMode::mask ? policy.alphaCutoff : 0;
                const auto [entry, inserted] = known.try_emplace({ policy.alphaMode, cutoff, policy.isDoubleSided }, static_cast<uint32_t>(textures.materials.size()));
                if (inserted)
                    textures.materials.push_back(policy);
                textures.triangleMaterials.push_back(entry->second);
            }
        }
        PreparedExports prepareExports(const Object& object, const Snapshot* generated, const GenerationOutputs& outputs, const std::vector<size_t>& sourceOriginals = {})
        {
            PreparedExports prepared;
            std::optional<UvAtlas> sourceAtlas;
            if (outputs.sourceBaked && (outputs.glbDocument || outputs.useFbxAtlasUvs))
                sourceAtlas = originalSourceAtlas(object, sourceOriginals, *outputs.sourceBaked);
            if (outputs.glbDocument && sourceAtlas) {
                auto textures = makeGlbTextures(object, *sourceAtlas, outputs.sourceBaked->maps, outputs.maximumGlbPngBytes, outputs.cancellation);
                textures.canUseMipmaps = outputs.sourceBaked->maximumSamplingLod > 0;
                assignSourceMaterials(object, sourceOriginals, *outputs.sourceBaked, textures);
                prepared.glb = encodeGlbGeometry(object, outputs.maximumGlbBytes, outputs.cancellation, generated, &textures, outputs.glbRig);
            }
            // A textured GLB needs the baked maps, so it is encoded after baking.
            if (outputs.glbDocument && !outputs.baked && !sourceAtlas)
                prepared.glb = encodeGlbGeometry(object, outputs.maximumGlbBytes, outputs.cancellation, generated);
            if (outputs.objDocument)
                prepared.obj = std::make_unique<OwnedObjDocument>(encodeObjDocument(object, outputs.maximumObjPayloadBytes));
            if (outputs.fbxGeometry) {
                if (outputs.useFbxAtlasUvs) {
                    UvAtlas completed;
                    completed.triangleUvs = completeAtlasUvs(object, sourceAtlas ? *sourceAtlas : outputs.uvs->atlas(), outputs.cancellation);
                    completed.triangleUvKnown.assign(object.triangles.size(), 1);
                    prepared.fbx = std::make_unique<FbxGeometrySelection>(selectFbxAtlasGeometry(object, completed, outputs.maximumFbxGeometryBytes));
                } else {
                    planFbxGeometrySelection(object.vertices.size(), object.triangles.size(), object.triangles.size(),
                        object.triangleVertexNormals() != nullptr, object.triangleVertexUvs() != nullptr, outputs.maximumFbxGeometryBytes);
                    std::vector<size_t> originalFaces(object.triangles.size());
                    std::iota(originalFaces.begin(), originalFaces.end(), size_t { 0 });
                    prepared.fbx = std::make_unique<FbxGeometrySelection>(selectFbxGeometry(object, originalFaces, nullptr, outputs.maximumFbxGeometryBytes));
                }
            }
            return prepared;
        }
    }
    void prepareGeneratedObject(const Object& original, const Snapshot* generated, Dust3DMesh& result, GenerationOutputs outputs)
    {
        validateGenerationOutputs(outputs);
        checkOutputCancellation(outputs);
        if (outputs.rigInput)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Borrowed Object preparation cannot retain generated rig inputs.");
        if (!result.vertices.empty())
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Output preparation requires fresh preview storage.");
        if (original.triangles.size() > 5000000)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "The generated mesh exceeds the five million triangle limit.");
        if (original.triangles.empty() && (outputs.purpose == GenerationPurpose::preview || !outputs.objDocument))
            throw DocumentError(DUST3D_STATUS_NO_GEOMETRY, "Generation completed with no mesh-producing geometry.");
        const auto* object = &original;
        auto* mesh = &result;
        auto* sources = outputs.sources;
        auto* uvs = outputs.uvs;
        auto* baked = outputs.baked;
        auto* surfaces = outputs.surfaces;
        auto* sourceBaked = outputs.sourceBaked;
        const std::map<Uuid, UvAtlasImage> emptyImages;
        const auto& images = outputs.images ? *outputs.images : emptyImages;
        const size_t textureSize = outputs.textureSize;
        if (surfaces)
            surfaces->prepare(*object, mesh->warning);
        if (uvs || sourceBaked) {
            if (!generated)
                throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "The generator returned no UV material snapshot.");
            if (uvs)
                uvs->prepare(*object, *generated, images, textureSize, [&](const UvAtlas& atlas) {
                    return baked ? baked->chartSpacing(*object, *generated, atlas) : ChartPacker::defaultPadding;
                });
        }
        PreparedExports prepared;
        std::vector<size_t> sourceOriginals;
        std::vector<size_t> previewVertexIndices;
        // Validate/copy original geometry before any bake now that float validation is skipped.
        if (outputs.purpose == GenerationPurpose::originalExport)
            prepared = prepareExports(*object, generated, outputs);
        if (outputs.purpose == GenerationPurpose::preview) {
            mesh->vertices.reserve(object->triangles.size() * 3);
            if (outputs.previewVertexIndices)
                previewVertexIndices.reserve(object->triangles.size() * 3);
            const auto* normals = object->triangleVertexNormals();
            for (size_t triangleIndex = 0; triangleIndex < object->triangles.size(); ++triangleIndex) {
                if (triangleIndex % 256 == 0)
                    checkOutputCancellation(outputs);
                const auto& triangle = object->triangles[triangleIndex];
                if (triangle.size() != 3)
                    throw dust3d::native::DocumentError(DUST3D_STATUS_GENERATION_FAILED, "The engine returned an invalid triangle.");
                std::array<Dust3DVertex, 3> exportedTriangle {};
                for (size_t corner = 0; corner < 3; ++corner) {
                    const auto vertexIndex = triangle[corner];
                    if (vertexIndex >= object->vertices.size())
                        throw dust3d::native::DocumentError(DUST3D_STATUS_GENERATION_FAILED, "The engine returned an invalid vertex index.");
                    const auto& position = object->vertices[vertexIndex];
                    auto normal = normals && triangleIndex < normals->size() && (*normals)[triangleIndex].size() == 3
                        ? (*normals)[triangleIndex][corner]
                        : dust3d::Vector3(0, 1, 0);
                    if (normal.length() < 0.000001)
                        normal = dust3d::Vector3(0, 1, 0);
                    normal.normalize();
                    const auto color = sourceCornerColor(*object, triangleIndex, corner);
                    Dust3DVertex vertex {};
                    for (size_t axis = 0; axis < 3; ++axis) {
                        if (!std::isfinite(position[axis]) || !std::isfinite(normal[axis]))
                            throw dust3d::native::DocumentError(DUST3D_STATUS_GENERATION_FAILED, "The engine produced nonfinite geometry.");
                        vertex.position[axis] = static_cast<float>(position[axis]);
                        vertex.normal[axis] = static_cast<float>(normal[axis]);
                        if (!std::isfinite(vertex.position[axis]))
                            throw dust3d::native::DocumentError(DUST3D_STATUS_GENERATION_FAILED, "The geometry exceeds the renderer's coordinate range.");
                    }
                    vertex.color[0] = static_cast<float>(color.r());
                    vertex.color[1] = static_cast<float>(color.g());
                    vertex.color[2] = static_cast<float>(color.b());
                    // Baked previews need the authored alpha when the atlas is hidden.
                    vertex.color[3] = baked ? static_cast<float>(color.alpha()) : 1.0f;
                    exportedTriangle[corner] = vertex;
                }
                auto exportedPosition = [](const Dust3DVertex& vertex) {
                    return dust3d::Vector3(vertex.position[0], vertex.position[1], vertex.position[2]);
                };
                const auto first = exportedPosition(exportedTriangle[0]);
                const auto second = exportedPosition(exportedTriangle[1]);
                const auto third = exportedPosition(exportedTriangle[2]);
                // Double-precision surface slivers can collapse only when converted to the
                // ABI's float coordinates. Validate first so invalid geometry is never hidden.
                if (dust3d::Vector3::crossProduct(second - first, third - first).lengthSquared() == 0)
                    continue;
                if (surfaces)
                    surfaces->appendTriangle(triangleIndex);
                if (uvs)
                    uvs->appendTriangle(triangleIndex);
                if (baked)
                    baked->appendTriangle(triangleIndex);
                if (sourceBaked)
                    sourceBaked->appendTriangle(triangleIndex);
                if (sources) {
                    for (size_t cornerIndex = 0; cornerIndex < triangle.size(); ++cornerIndex)
                        sources->appendCorner(*object, object->vertices[triangle[cornerIndex]], triangleIndex, cornerIndex);
                }
                mesh->vertices.insert(mesh->vertices.end(), exportedTriangle.begin(), exportedTriangle.end());
                if (outputs.previewVertexIndices)
                    previewVertexIndices.insert(previewVertexIndices.end(), triangle.begin(), triangle.end());
            }
            if (mesh->vertices.empty())
                throw dust3d::native::DocumentError(DUST3D_STATUS_GENERATION_FAILED, "All generated triangles collapse at the exported coordinate precision.");
        }
        if (baked) {
            if (!uvs || !generated)
                throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "Baking requires locally retained UV generation metadata.");
            baked->prepare(*object, *generated, uvs->atlas());
            if (outputs.glbDocument) {
                const auto textures = makeGlbTextures(*object, uvs->atlas(), baked->maps, outputs.maximumGlbPngBytes, outputs.cancellation);
                prepared.glb = encodeGlbGeometry(*object, outputs.maximumGlbBytes, outputs.cancellation, generated, &textures, outputs.glbRig);
            }
        }
        if (surfaces)
            surfaces->finish(*mesh);
        if (sourceBaked) {
            if (!surfaces || !generated)
                throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "Source baking requires retained surface and generated metadata.");
            if (outputs.glbDocument || outputs.useFbxAtlasUvs)
                sourceOriginals = sourceBaked->originalIndices();
            sourceBaked->prepare(*object, *generated, *mesh, *surfaces);
        }
        if (outputs.purpose == GenerationPurpose::preview)
            prepared = prepareExports(*object, generated, outputs, sourceOriginals);
        checkOutputCancellation(outputs);
        if (outputs.previewVertexIndices)
            *outputs.previewVertexIndices = std::move(previewVertexIndices);
        if (outputs.fbxGeometry)
            *outputs.fbxGeometry = std::move(prepared.fbx);
        if (outputs.glbDocument)
            *outputs.glbDocument = std::move(prepared.glb);
        if (outputs.objDocument)
            *outputs.objDocument = std::move(prepared.obj);
    }

    std::unique_ptr<Dust3DMesh> generateMesh(std::unique_ptr<dust3d::Snapshot> snapshot, const std::string& warning, ImportedModels* imports,
        MeshGenerator::GeneratedCacheContext* cache, MeshGenerator::GenerationMetrics* metrics, GenerationOutputs outputs)
    {
        validateGenerationOutputs(outputs);
        auto mesh = std::make_unique<Dust3DMesh>();
        mesh->nodeCount = snapshot->nodes.size();
        mesh->partCount = snapshot->parts.size();
        mesh->warning = warning;
        // MeshGenerator owns the raw Snapshot constructor argument.
        dust3d::MeshGenerator generator(snapshot.get());
        snapshot.release();
        if (outputs.purpose == GenerationPurpose::originalExport && outputs.objDocument && !outputs.fbxGeometry)
            generator.setGenerateNormals(false);
        if (imports)
            generator.setImportedModelData(imports->takeGeometry());
        if (cache)
            generator.setGeneratedCacheContext(cache);
        checkOutputCancellation(outputs);
        generator.generate();
        checkOutputCancellation(outputs);
        if (metrics)
            *metrics = generator.generationMetrics();
        std::unique_ptr<dust3d::Object> object(generator.takeObject());
        if (!generator.isSuccessful() || !object)
            throw dust3d::native::DocumentError(DUST3D_STATUS_GENERATION_FAILED, "Dust3D could not generate a complete mesh from this document.");
        if (object->triangles.empty())
            throw dust3d::native::DocumentError(DUST3D_STATUS_NO_GEOMETRY, "Generation completed with no mesh-producing geometry.");
        if (object->triangles.size() > 5000000)
            throw dust3d::native::DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "The generated mesh exceeds the five million triangle limit.");
        std::unique_ptr<Snapshot> generated;
        if (outputs.uvs || outputs.sourceBaked || outputs.rigInput || outputs.glbDocument) {
            generated.reset(generator.takeSnapshot());
            if (!generated)
                throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "The generator returned no UV material snapshot.");
        }
        // Stage retention before preparation publishes any other requested output.
        std::unique_ptr<GeneratedRigInput> rigInput;
        if (outputs.rigInput)
            rigInput = retainGeneratedRigInput(std::move(generated), std::move(object), outputs.maximumRigInputBytes);
        auto preparationOutputs = outputs;
        preparationOutputs.rigInput = nullptr;
        if (outputs.purpose != GenerationPurpose::rigInputOnly)
            prepareGeneratedObject(rigInput ? rigInput->object() : *object,
                rigInput ? &rigInput->snapshot() : generated.get(), *mesh, preparationOutputs);
        else
            checkOutputCancellation(outputs);
        if (outputs.rigInput)
            *outputs.rigInput = std::move(rigInput);
        return mesh;
    }

}
}

Dust3DMesh* dust3d_mesh_load(const uint8_t* bytes, size_t size, Dust3DError* error)
{
    return dust3d_mesh_load_with_cancellation(bytes, size, nullptr, error);
}

Dust3DMesh* dust3d_mesh_load_with_cancellation(const uint8_t* bytes, size_t size,
    const Dust3DCancellationToken* cancellation, Dust3DError* error)
{
    dust3d::native::setError(error, DUST3D_STATUS_OK, "");
    try {
        dust3d::native::checkCancellation(cancellation);
        std::lock_guard<std::mutex> lock(dust3d::native::engineMutex());
        dust3d::native::checkCancellation(cancellation);
        std::string warning;
        dust3d::native::ImportedModels imports;
        auto snapshot = dust3d::native::readDocument(bytes, size, warning, nullptr, &imports);
        dust3d::native::GenerationOutputs outputs;
        outputs.cancellation = cancellation;
        return dust3d::native::generateMesh(std::move(snapshot), warning, &imports, nullptr, nullptr, outputs).release();
    } catch (const dust3d::native::DocumentError& exception) {
        dust3d::native::setError(error, exception.status(), exception.what());
    } catch (const std::bad_alloc&) {
        dust3d::native::setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, "Not enough memory to open this document.");
    } catch (const std::exception& exception) {
        dust3d::native::setError(error, DUST3D_STATUS_INVALID_DOCUMENT, exception.what());
    } catch (...) {
        dust3d::native::setError(error, DUST3D_STATUS_GENERATION_FAILED, "An unknown error occurred in the modeling engine.");
    }
    return nullptr;
}

void dust3d_mesh_destroy(Dust3DMesh* mesh) { delete mesh; }
const Dust3DVertex* dust3d_mesh_vertices(const Dust3DMesh* mesh) { return mesh ? mesh->vertices.data() : nullptr; }
size_t dust3d_mesh_vertex_count(const Dust3DMesh* mesh) { return mesh ? mesh->vertices.size() : 0; }
size_t dust3d_mesh_node_count(const Dust3DMesh* mesh) { return mesh ? mesh->nodeCount : 0; }
size_t dust3d_mesh_part_count(const Dust3DMesh* mesh) { return mesh ? mesh->partCount : 0; }
const char* dust3d_mesh_warning(const Dust3DMesh* mesh) { return mesh ? mesh->warning.c_str() : ""; }
