// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_GLB_GEOMETRY_H
#define DUST3D_NATIVE_GLB_GEOMETRY_H

#include "Cancellation.h"
#include "GlbContainer.h"
#include "GlbPartMetadata.h"
#include "GlbRig.h"
#include "GlbTextures.h"
#include <cmath>
#include <cstring>
#include <ostream>
#include <streambuf>

namespace dust3d::native {

/// Collect compact JSON without appending bytes beyond the container's remaining budget.
class GlbJsonBuffer final : public std::streambuf {
public:
    GlbJsonBuffer(size_t maximumBytes, const Dust3DCancellationToken* cancellation)
        : m_maximumBytes(maximumBytes)
        , m_cancellation(cancellation)
    {
    }

    std::string_view bytes() const { return m_bytes; }

protected:
    std::streamsize xsputn(const char* bytes, std::streamsize count) override
    {
        if (count <= 0)
            return 0;
        checkCancellation(m_cancellation);
        if (static_cast<uint64_t>(count) > m_maximumBytes - m_bytes.size())
            throw std::length_error("GLB JSON exceeds its byte limit");
        m_bytes.append(bytes, static_cast<size_t>(count));
        return count;
    }

    int_type overflow(int_type character) override
    {
        if (traits_type::eq_int_type(character, traits_type::eof()))
            return traits_type::not_eof(character);
        const auto byte = traits_type::to_char_type(character);
        xsputn(&byte, 1);
        return character;
    }

private:
    size_t m_maximumBytes;
    const Dust3DCancellationToken* m_cancellation;
    std::string m_bytes;
};

/// Encode original static triangles, retaining available corner attributes.
/// Textures replace vertex colors and procedural UVs. Textured output also keeps triangles
/// that collapse at float precision, because a dense model can contain such slivers.
/// A rig adds skin weights, joints and clips. Without one, bound geometry is rejected.
inline std::vector<uint8_t> encodeGlbGeometry(const Object& object, size_t maximumBytes,
    const Dust3DCancellationToken* cancellation, const Snapshot* snapshot = nullptr, const GlbTextures* textures = nullptr, const GlbRig* rig = nullptr)
{
    checkCancellation(cancellation);
    if (!rig && (!object.vertexBone1.empty() || !object.vertexBone2.empty() || !object.vertexBone3.empty() || !object.vertexBone4.empty()))
        throw std::invalid_argument("Static GLB export cannot encode skin bindings");
    const bool hasParts = object.triangleComponentIds.size() == object.triangles.size();
    const auto* normals = object.triangleVertexNormals();
    if (normals && normals->size() != object.triangles.size())
        throw std::invalid_argument("GLB normals must align with triangles");
    const auto* uvs = textures ? nullptr : object.triangleVertexUvs();
    if (textures && (textures->triangleUvs.size() != object.triangles.size() || textures->color.empty()))
        throw std::invalid_argument("GLB textures must align with triangles");
    const bool hasPolicies = textures && !textures->materials.empty();
    if (hasPolicies && textures->triangleMaterials.size() != object.triangles.size())
        throw std::invalid_argument("GLB materials must align with triangles");
    const bool hasIndices = hasPolicies && textures->materials.size() > 1;
    if (uvs && uvs->size() != object.triangles.size())
        throw std::invalid_argument("GLB UVs must align with triangles");
    const auto& proceduralUvs = object.triangleProceduralUvs;
    const bool hasProceduralUvs = proceduralUvs.size() == object.triangles.size()
        && std::any_of(proceduralUvs.begin(), proceduralUvs.end(), [](const auto& record) { return record.has_value(); });
    const bool hasUvs = textures || uvs || hasProceduralUvs;
    const bool vertexColors = !object.vertexColors.empty();
    const bool cornerColors = !object.triangleVertexColors.empty();
    if ((vertexColors && object.vertexColors.size() != object.vertices.size())
        || (cornerColors && object.triangleVertexColors.size() != object.triangles.size()))
        throw std::invalid_argument("GLB colors must align with geometry");
    const bool hasColors = vertexColors || cornerColors;
    const size_t stride = 36 + (hasParts ? 12 : 0) + (normals ? 36 : 0) + (hasUvs ? 24 : 0) + (hasColors && !textures ? 48 : 0) + (rig ? 72 : 0) + (hasIndices ? 12 : 0);
    const auto rigWriter = rig ? std::make_optional<GlbRigWriter>(*rig, cancellation) : std::nullopt;
    if (object.triangles.empty() || object.triangles.size() > std::min<size_t>(maximumBytes, UINT32_MAX) / stride)
        throw std::length_error("GLB geometry exceeds its bounds");

    std::vector<uint8_t> binary;
    binary.reserve(object.triangles.size() * stride);
    auto appendFloat = [&](float value) {
        uint32_t word;
        static_assert(sizeof(word) == sizeof(value));
        std::memcpy(&word, &value, sizeof(word));
        for (unsigned shift = 0; shift < 32; shift += 8)
            binary.push_back(static_cast<uint8_t>(word >> shift));
    };
    size_t inspected = 0;
    const auto checkBatch = [&] {
        if (inspected++ % 256 == 0)
            checkCancellation(cancellation);
    };
    std::array<float, 3> minimum, maximum;
    minimum.fill(std::numeric_limits<float>::infinity());
    maximum.fill(-std::numeric_limits<float>::infinity());
    for (const auto& triangle : object.triangles) {
        checkBatch();
        if (triangle.size() != 3)
            throw std::invalid_argument("GLB geometry requires triangles");
        std::array<Vector3, 3> converted;
        for (size_t corner = 0; corner < triangle.size(); ++corner) {
            const auto& vertex = object.vertices.at(triangle[corner]);
            std::array<float, 3> values;
            for (size_t axis = 0; axis < values.size(); ++axis) {
                if (!std::isfinite(vertex[axis]) || std::abs(vertex[axis]) > std::numeric_limits<float>::max())
                    throw std::invalid_argument("Invalid GLB position");
                values[axis] = static_cast<float>(vertex[axis]);
                minimum[axis] = std::min(minimum[axis], values[axis]);
                maximum[axis] = std::max(maximum[axis], values[axis]);
                appendFloat(values[axis]);
            }
            converted[corner] = Vector3(values[0], values[1], values[2]);
        }
        const auto normal = Vector3::crossProduct(converted[1] - converted[0], converted[2] - converted[0]);
        if (!textures && normal.length() < 1e-12)
            throw std::invalid_argument("GLB triangle collapses at float precision");
    }

    using Json = nlohmann::json;
    const auto count = object.triangles.size() * 3;
    const auto positionBytes = binary.size();
    Json views = Json::array({ { { "buffer", 0 }, { "byteLength", positionBytes }, { "target", 34962 } } });
    Json accessors = Json::array({ { { "bufferView", 0 }, { "componentType", 5126 }, { "count", count },
        { "type", "VEC3" }, { "min", minimum }, { "max", maximum } } });
    Json attributes { { "POSITION", 0 } };
    auto addAttribute = [&](const char* semantic, const char* type, size_t offset) {
        const auto view = views.size();
        views.push_back({ { "buffer", 0 }, { "byteOffset", offset },
            { "byteLength", binary.size() - offset }, { "target", 34962 } });
        attributes[semantic] = accessors.size();
        accessors.push_back({ { "bufferView", view }, { "componentType", 5126 }, { "count", count }, { "type", type } });
    };
    Json mesh = Json::object();
    if (hasParts) {
        const auto metadata = buildGlbPartMetadata(object, cancellation, snapshot);
        for (const auto part : metadata.triangleParts) {
            checkBatch();
            // Qt uses FLOAT scalars and each part index must be exactly representable.
            if (part > (uint32_t { 1 } << std::numeric_limits<float>::digits))
                throw std::length_error("GLB part index exceeds float precision");
            const auto index = static_cast<float>(part);
            for (size_t corner = 0; corner < 3; ++corner)
                appendFloat(index);
        }
        addAttribute("_PART", "SCALAR", positionBytes);
        mesh["extras"]["dust3dParts"] = glbPartTableJson(metadata, cancellation);
    }
    if (normals) {
        const auto offset = binary.size();
        for (size_t face = 0; face < normals->size(); ++face) {
            const auto& triangle = (*normals)[face];
            checkBatch();
            if (triangle.size() != 3)
                throw std::invalid_argument("GLB normals must align with corners");
            for (auto normal : triangle) {
                auto length = normal.length();
                if (textures && length <= 0) {
                    // A collapsed face has no direction of its own. Match the preview's up normal.
                    normal = Vector3(0, 1, 0);
                    length = 1;
                }
                if (!std::isfinite(length) || length <= 0)
                    throw std::invalid_argument("Invalid GLB normal");
                for (size_t axis = 0; axis < 3; ++axis)
                    appendFloat(static_cast<float>(normal[axis] / length));
            }
        }
        addAttribute("NORMAL", "VEC3", offset);
    }
    if (hasUvs) {
        const auto offset = binary.size();
        for (size_t face = 0; face < object.triangles.size(); ++face) {
            checkBatch();
            if (uvs && uvs->at(face).size() != 3)
                throw std::invalid_argument("GLB UVs must align with corners");
            for (size_t corner = 0; corner < 3; ++corner) {
                // A glTF primitive needs UVs at every corner. Static geometry uses
                // the origin for unmapped corners while retaining authored values.
                Vector2 uv(0, 0);
                if (textures)
                    uv = textures->triangleUvs[face][corner];
                else if (uvs)
                    uv = uvs->at(face)[corner];
                else if (proceduralUvs[face])
                    uv = proceduralUvs[face]->uv[corner];
                for (size_t axis = 0; axis < 2; ++axis) {
                    if (!std::isfinite(uv[axis]) || std::abs(uv[axis]) > std::numeric_limits<float>::max())
                        throw std::invalid_argument("Invalid GLB UV");
                    appendFloat(static_cast<float>(uv[axis]));
                }
            }
        }
        addAttribute("TEXCOORD_0", "VEC2", offset);
    }
    if (rigWriter) {
        const auto offset = binary.size();
        for (const auto& triangle : object.triangles) {
            checkBatch();
            for (const auto vertex : triangle) {
                for (const auto joint : rigWriter->weights(object, vertex).joints) {
                    binary.push_back(static_cast<uint8_t>(joint));
                    binary.push_back(static_cast<uint8_t>(joint >> 8));
                }
            }
        }
        addAttribute("JOINTS_0", "VEC4", offset);
        accessors.back()["componentType"] = 5123;
        const auto weightOffset = binary.size();
        for (const auto& triangle : object.triangles) {
            checkBatch();
            for (const auto vertex : triangle) {
                for (const auto weight : rigWriter->weights(object, vertex).weights)
                    appendFloat(weight);
            }
        }
        addAttribute("WEIGHTS_0", "VEC4", weightOffset);
    }
    bool hasTransparency = false;
    if (hasColors) {
        const auto offset = binary.size();
        for (size_t face = 0; face < object.triangles.size(); ++face) {
            checkBatch();
            for (size_t corner = 0; corner < 3; ++corner) {
                const auto vertex = object.triangles[face][corner];
                auto color = vertexColors ? object.vertexColors[vertex] : Color(1, 1, 1);
                if (cornerColors && object.triangleVertexColors[face])
                    color = (*object.triangleVertexColors[face])[corner];
                hasTransparency |= color.alpha() < 1;
                const auto linear = [](double channel) {
                    return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
                };
                for (auto channel : { color.red(), color.green(), color.blue(), color.alpha() }) {
                    if (!std::isfinite(channel) || channel < 0 || channel > 1)
                        throw std::invalid_argument("Invalid GLB color");
                }
                // The baked color map already holds these colors. Keep only their transparency.
                if (textures)
                    continue;
                appendFloat(static_cast<float>(linear(color.red())));
                appendFloat(static_cast<float>(linear(color.green())));
                appendFloat(static_cast<float>(linear(color.blue())));
                appendFloat(static_cast<float>(color.alpha()));
            }
        }
        if (!textures)
            addAttribute("COLOR_0", "VEC4", offset);
    }
    mesh["primitives"] = Json::array();
    if (!hasIndices) {
        mesh["primitives"].push_back({ { "attributes", attributes }, { "material", 0 } });
    } else {
        // Every primitive shares the corner attributes and selects its own triangles.
        for (size_t material = 0; material < textures->materials.size(); ++material) {
            const auto offset = binary.size();
            for (size_t face = 0; face < object.triangles.size(); ++face) {
                checkBatch();
                if (textures->triangleMaterials[face] != material)
                    continue;
                for (size_t corner = 0; corner < 3; ++corner) {
                    const auto index = static_cast<uint32_t>(face * 3 + corner);
                    for (unsigned shift = 0; shift < 32; shift += 8)
                        binary.push_back(static_cast<uint8_t>(index >> shift));
                }
            }
            if (binary.size() == offset)
                throw std::invalid_argument("GLB materials must each own a triangle");
            mesh["primitives"].push_back({ { "attributes", attributes }, { "indices", accessors.size() }, { "material", material } });
            accessors.push_back({ { "bufferView", views.size() }, { "componentType", 5125 },
                { "count", (binary.size() - offset) / 4 }, { "type", "SCALAR" } });
            views.push_back({ { "buffer", 0 }, { "byteOffset", offset }, { "byteLength", binary.size() - offset }, { "target", 34963 } });
        }
    }
    Json material = { { "pbrMetallicRoughness", { { "metallicFactor", 0 }, { "roughnessFactor", 1 } } } };
    if (hasTransparency && !hasPolicies)
        material["alphaMode"] = "BLEND";
    Json document = Json::object();
    if (rigWriter) {
        if (rigWriter->binaryBytes() > std::min<size_t>(maximumBytes, UINT32_MAX) - std::min<size_t>(maximumBytes, binary.size()))
            throw std::length_error("GLB animation exceeds the output quota");
        rigWriter->write(binary, appendFloat, views, accessors, document);
    }
    Json images = Json::array();
    Json textureTable = Json::array();
    if (textures) {
        const auto addTexture = [&](const std::vector<uint8_t>& png) {
            checkCancellation(cancellation);
            const auto offset = static_cast<size_t>(glbPaddedSize(binary.size()));
            const auto limit = std::min<size_t>(maximumBytes, UINT32_MAX);
            if (offset > limit || png.size() > limit - offset)
                throw std::length_error("GLB textures exceed the output quota");
            binary.resize(offset, 0);
            binary.insert(binary.end(), png.begin(), png.end());
            images.push_back({ { "bufferView", views.size() }, { "mimeType", "image/png" } });
            views.push_back({ { "buffer", 0 }, { "byteOffset", offset }, { "byteLength", png.size() } });
            const auto index = textureTable.size();
            textureTable.push_back({ { "sampler", 0 }, { "source", index } });
            return Json { { "index", index } };
        };
        auto& surface = material["pbrMetallicRoughness"];
        surface["baseColorTexture"] = addTexture(textures->color);
        if (!textures->normal.empty())
            material["normalTexture"] = addTexture(textures->normal);
        if (!textures->metallicRoughness.empty()) {
            surface["metallicRoughnessTexture"] = addTexture(textures->metallicRoughness);
            surface["metallicFactor"] = 1;
            surface["roughnessFactor"] = 1;
        }
        if (!textures->emissive.empty()) {
            material["emissiveTexture"] = addTexture(textures->emissive);
            material["emissiveFactor"] = Json::array({ 1, 1, 1 });
        }
    }
    document["asset"] = { { "version", "2.0" } };
    document["scene"] = 0;
    if (!rigWriter) {
        document["scenes"] = Json::array({ { { "nodes", Json::array({ 0 }) } } });
        document["nodes"] = Json::array({ { { "mesh", 0 } } });
    }
    document["meshes"] = Json::array({ mesh });
    document["buffers"] = Json::array({ { { "byteLength", binary.size() } } });
    document["bufferViews"] = std::move(views);
    document["accessors"] = std::move(accessors);
    document["materials"] = Json::array();
    if (!hasPolicies)
        document["materials"].push_back(material);
    else
        for (const auto& policy : textures->materials) {
            auto variant = material;
            if (policy.alphaMode == SourceTextureAlphaMode::blend)
                variant["alphaMode"] = "BLEND";
            if (policy.alphaMode == SourceTextureAlphaMode::mask) {
                variant["alphaMode"] = "MASK";
                variant["alphaCutoff"] = policy.alphaCutoff;
            }
            if (policy.isDoubleSided)
                variant["doubleSided"] = true;
            document["materials"].push_back(std::move(variant));
        }
    if (textures) {
        document["images"] = std::move(images);
        document["textures"] = std::move(textureTable);
        // Qt's sampler: linear, mipmapped when the atlas allows it, mirrored at the atlas border.
        document["samplers"] = Json::array({ { { "magFilter", 9729 }, { "minFilter", textures->canUseMipmaps ? 9987 : 9729 }, { "wrapS", 33648 }, { "wrapT", 33648 } } });
    }
    // Every joint of every clip adds table rows, so animated files need more JSON than the importer reads.
    const auto jsonLimit = rigWriter ? maximumAnimatedGlbJsonBytes : maximumGlbJsonBytes;
    GlbJsonBuffer json(std::min(jsonLimit, glbJsonByteLimit(binary.size(), maximumBytes)), cancellation);
    std::ostream stream(&json);
    // Use the vendored compact serializer. Rethrow a write failure instead of continuing with a partial chunk.
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream << document;
    checkCancellation(cancellation);
    return encodeGlbContainer(json.bytes(), binary, maximumBytes);
}

}
#endif
