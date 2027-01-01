// SPDX-License-Identifier: MIT
#include "GlbReader.h"
#include "EngineInternal.h"
#include "GlbContainer.h"
#include "GlbScene.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <json/json.hpp>
#include <limits>
#include <map>
#include <set>

namespace dust3d {
namespace native {
    namespace {
        using Json = nlohmann::json;
        constexpr size_t maximumInput = 64 * 1024 * 1024;
        constexpr size_t maximumVertices = 250000;
        constexpr size_t maximumFaces = 500000;
        constexpr double maximumCoordinate = std::numeric_limits<long>::max() / 100000.0 < 1000000.0 ? std::numeric_limits<long>::max() / 100000.0 - 1 : 1000000.0;

        [[noreturn]] void invalid(const std::string& message)
        {
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "GLB: " + message);
        }
        [[noreturn]] void unsupported(const std::string& message)
        {
            throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "GLB: " + message);
        }
        [[noreturn]] void limit(const std::string& message)
        {
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB: " + message);
        }
        uint32_t word(const uint8_t* bytes)
        {
            return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
        }
        size_t number(const Json& value)
        {
            if (value.is_number_unsigned()) {
                const auto result = value.get<uint64_t>();
                if (result > std::numeric_limits<size_t>::max())
                    limit("integer exceeds host size");
                return static_cast<size_t>(result);
            }
            if (!value.is_number_integer() || value.get<int64_t>() < 0)
                invalid("expected a nonnegative integer");
            return static_cast<size_t>(value.get<int64_t>());
        }
        size_t optionalNumber(const Json& object, const char* key, size_t fallback = 0)
        {
            return object.count(key) ? number(object.at(key)) : fallback;
        }
        const Json& indexed(const Json& array, size_t index)
        {
            if (!array.is_array() || index >= array.size())
                invalid("array reference is out of range");
            return array.at(index);
        }
        void object(const Json& value)
        {
            if (!value.is_object())
                invalid("expected an object");
        }
        double scalar(const Json& value, double magnitude = maximumCoordinate)
        {
            if (!value.is_number())
                invalid("expected a number");
            const double result = value.get<double>();
            if (!std::isfinite(result) || std::abs(result) > magnitude)
                invalid("nonfinite or out-of-range numeric value");
            return result;
        }
        struct View {
            const uint8_t* bytes;
            size_t size;
            size_t stride;
        };
        class Decoder {
        public:
            Decoder(const Json& document, const uint8_t* binary, size_t binarySize)
                : m_document(document)
                , m_binary(binary)
            {
                object(document);
                const auto& buffers = document.at("buffers");
                if (!buffers.is_array() || buffers.size() != 1)
                    unsupported("exactly one embedded buffer is required");
                const auto& buffer = buffers.at(0);
                object(buffer);
                if (buffer.count("uri"))
                    unsupported("external and data URI buffers are not supported");
                m_bufferSize = number(buffer.at("byteLength"));
                if (!m_bufferSize || m_bufferSize > binarySize || binarySize - m_bufferSize > 3)
                    invalid("embedded buffer length does not match BIN chunk");
            }
            View view(size_t index) const
            {
                const auto& description = indexed(m_document.at("bufferViews"), index);
                object(description);
                if (number(description.at("buffer")) != 0)
                    invalid("buffer view references a missing buffer");
                const size_t offset = optionalNumber(description, "byteOffset");
                const size_t size = number(description.at("byteLength"));
                if (!size || offset > m_bufferSize || size > m_bufferSize - offset)
                    invalid("buffer view exceeds embedded buffer");
                return { m_binary + offset, size, optionalNumber(description, "byteStride") };
            }
            struct Accessor {
                const uint8_t* bytes;
                size_t count;
                size_t stride;
                size_t componentType;
                bool normalized;
            };
            Accessor accessor(size_t index, const std::string& type, size_t maximumCount) const
            {
                const auto& description = indexed(m_document.at("accessors"), index);
                object(description);
                if (description.count("sparse"))
                    unsupported("sparse accessors are not supported yet");
                if (description.at("type") != type)
                    invalid("accessor shape does not match its attribute");
                const size_t count = number(description.at("count"));
                if (!count)
                    invalid("empty accessor");
                if (count > maximumCount)
                    limit("accessor count exceeds geometry budget");
                const size_t component = number(description.at("componentType"));
                const size_t width = component == 5121 ? 1 : component == 5123 ? 2
                    : (component == 5125 || component == 5126)                 ? 4
                                                                               : 0;
                if (!width)
                    unsupported("unsupported accessor component type");
                const size_t dimensions = type == "SCALAR" ? 1 : type == "VEC2" ? 2
                    : type == "VEC3"                                            ? 3
                                                                                : 4;
                const size_t element = dimensions * width;
                const auto storage = view(number(description.at("bufferView")));
                const size_t offset = optionalNumber(description, "byteOffset");
                const size_t stride = storage.stride ? storage.stride : element;
                if (stride < element || stride > 252 || stride % width || offset % width)
                    invalid("invalid accessor stride or alignment");
                if (offset > storage.size || element > storage.size - offset || (count - 1) > (storage.size - offset - element) / stride)
                    invalid("accessor exceeds its buffer view");
                const size_t absoluteOffset = static_cast<size_t>(storage.bytes - m_binary) + offset;
                if (absoluteOffset % width)
                    invalid("buffer view and accessor component alignment differ");
                if (type == "SCALAR" && storage.stride)
                    invalid("index buffer views must not declare byteStride");
                if (type != "SCALAR" && (absoluteOffset % 4 || (count > 1 && stride % 4)))
                    invalid("vertex attributes require four-byte alignment");
                bool normalized = false;
                if (description.count("normalized")) {
                    if (!description.at("normalized").is_boolean())
                        invalid("accessor normalized flag must be boolean");
                    normalized = description.at("normalized").get<bool>();
                }
                return { storage.bytes + offset, count, stride, component, normalized };
            }
            double floating(const Accessor& values, size_t index, size_t axis, double magnitude = maximumCoordinate) const
            {
                if (values.componentType != 5126 || values.normalized)
                    unsupported("this attribute requires unnormalized float components");
                const uint32_t bits = word(values.bytes + index * values.stride + axis * 4);
                float result;
                std::memcpy(&result, &bits, sizeof(result));
                if (!std::isfinite(result) || std::abs(result) > magnitude)
                    invalid("nonfinite or out-of-range attribute");
                return result;
            }
            uint32_t unsignedValue(const uint8_t* data, size_t component) const
            {
                if (component == 5121)
                    return data[0];
                if (component == 5123)
                    return uint32_t(data[0]) | (uint32_t(data[1]) << 8);
                return word(data);
            }
            double color(const Accessor& values, size_t index, size_t axis) const
            {
                double result;
                if (values.componentType == 5126) {
                    result = floating(values, index, axis);
                } else {
                    if (!values.normalized || (values.componentType != 5121 && values.componentType != 5123))
                        unsupported("vertex colors require float or normalized unsigned components");
                    const size_t width = values.componentType == 5121 ? 1 : 2;
                    result = double(unsignedValue(values.bytes + index * values.stride + axis * width, values.componentType)) / (width == 1 ? 255 : 65535);
                }
                if (result < 0 || result > 1)
                    invalid("vertex color is outside zero to one");
                return result;
            }

        private:
            const Json& m_document;
            const uint8_t* m_binary;
            size_t m_bufferSize = 0;
        };
        Json parseJson(const uint8_t* bytes, size_t size)
        {
            size_t events = 0;
            std::map<int, std::set<std::string>> keys;
            return Json::parse(bytes, bytes + size, [&](int depth, Json::parse_event_t event, Json& value) {
                if (depth > 64 || ++events > 100000)
                    limit("JSON nesting or value count exceeds budget");
                if (event == Json::parse_event_t::object_start)
                    keys[depth].clear();
                else if (event == Json::parse_event_t::object_end)
                    keys.erase(depth);
                else if (event == Json::parse_event_t::key) {
                    const auto key = value.get<std::string>();
                    if (!keys[depth - 1].insert(key).second)
                        invalid("duplicate JSON object key");
                }
                return true;
            });
        }
        void validateRequirements(const Json& document)
        {
            if (document.at("asset").at("version") != "2.0")
                unsupported("only glTF 2.0 assets are supported");
            if (document.at("asset").count("minVersion") && document.at("asset").at("minVersion") != "2.0")
                unsupported("asset requires an unsupported minimum version");
            if (document.count("extensionsRequired") && (!document.at("extensionsRequired").is_array() || !document.at("extensionsRequired").empty()))
                unsupported("extensionsRequired is not supported");
        }
        double unitScalar(const Json& value)
        {
            const double result = scalar(value, 1);
            if (result < 0)
                invalid("material channel is outside zero to one");
            return result;
        }
        uint32_t samplerValue(const Json& sampler, const char* key, const std::set<size_t>& allowed, size_t fallback)
        {
            const size_t value = optionalNumber(sampler, key, fallback);
            if (!allowed.count(value))
                invalid(std::string("unsupported sampler enum: ") + key);
            return static_cast<uint32_t>(value);
        }
        void readMaterial(const Json& document, const Decoder& decoder, const std::optional<size_t>& materialIndex, GlbAsset& result)
        {
            if (!materialIndex)
                return;
            const auto& material = indexed(document.at("materials"), *materialIndex);
            object(material);
            if (material.count("normalTexture") || material.count("occlusionTexture") || material.count("emissiveTexture"))
                result.omissions.insert("extra texture maps");
            if (material.count("alphaMode")) {
                const auto mode = material.at("alphaMode").get<std::string>();
                if (mode == "OPAQUE")
                    result.alphaMode = GlbAlphaMode::Opaque;
                else if (mode == "MASK")
                    result.alphaMode = GlbAlphaMode::Mask;
                else if (mode == "BLEND")
                    result.alphaMode = GlbAlphaMode::Blend;
                else
                    invalid("unknown material alpha mode");
            }
            if (material.count("alphaCutoff")) {
                // A material threshold is double metadata, not a bounded spatial coordinate.
                result.alphaCutoff = scalar(material.at("alphaCutoff"), std::numeric_limits<double>::max());
                if (result.alphaCutoff < 0)
                    invalid("negative alpha cutoff");
            }
            if (material.count("doubleSided")) {
                if (!material.at("doubleSided").is_boolean())
                    invalid("doubleSided must be boolean");
                result.isDoubleSided = material.at("doubleSided").get<bool>();
            }
            if (material.count("emissiveFactor")) {
                const auto& channels = material.at("emissiveFactor");
                if (!channels.is_array() || channels.size() != 3)
                    invalid("emissive factor requires three channels");
                for (size_t axis = 0; axis < 3; ++axis)
                    result.emissive[axis] = unitScalar(channels.at(axis));
            }
            if (!material.count("pbrMetallicRoughness"))
                return;
            const auto& pbr = material.at("pbrMetallicRoughness");
            object(pbr);
            if (pbr.count("metallicRoughnessTexture"))
                result.omissions.insert("extra texture maps");
            if (pbr.count("metallicFactor"))
                result.metallic = unitScalar(pbr.at("metallicFactor"));
            if (pbr.count("roughnessFactor"))
                result.roughness = unitScalar(pbr.at("roughnessFactor"));
            if (pbr.count("baseColorFactor")) {
                const auto& factor = pbr.at("baseColorFactor");
                if (!factor.is_array() || factor.size() != 4)
                    invalid("base color factor requires four channels");
                for (size_t axis = 0; axis < 4; ++axis) {
                    result.baseColor[axis] = scalar(factor.at(axis), 1);
                    if (result.baseColor[axis] < 0)
                        invalid("base color factor is outside zero to one");
                }
            }
            if (!pbr.count("baseColorTexture"))
                return;
            const auto& binding = pbr.at("baseColorTexture");
            object(binding);
            if (optionalNumber(binding, "texCoord") != 0 || binding.count("extensions")) {
                // Sampling the first UV set without the authored mapping would misplace the texture.
                result.omissions.insert("color texture with a second UV set or a texture transform");
                return;
            }
            const auto& texture = indexed(document.at("textures"), number(binding.at("index")));
            object(texture);
            result.sampler.emplace();
            if (texture.count("sampler")) {
                const auto& sampler = indexed(document.at("samplers"), number(texture.at("sampler")));
                object(sampler);
                result.sampler->wrapS = samplerValue(sampler, "wrapS", { 33071, 33648, 10497 }, 10497);
                result.sampler->wrapT = samplerValue(sampler, "wrapT", { 33071, 33648, 10497 }, 10497);
                if (sampler.count("magFilter"))
                    result.sampler->magnification = samplerValue(sampler, "magFilter", { 9728, 9729 }, 9729);
                if (sampler.count("minFilter"))
                    result.sampler->minification = samplerValue(sampler, "minFilter", { 9728, 9729, 9984, 9985, 9986, 9987 }, 9987);
            }
            const auto& image = indexed(document.at("images"), number(texture.at("source")));
            object(image);
            if (image.count("uri"))
                unsupported("external and data URI images are not supported");
            const std::string mime = image.at("mimeType").get<std::string>();
            if (mime != "image/png" && mime != "image/jpeg")
                unsupported("unsupported embedded image MIME type");
            const auto storage = decoder.view(number(image.at("bufferView")));
            if (storage.stride)
                invalid("encoded image buffer view has a vertex stride");
            if (storage.size > 16 * 1024 * 1024)
                limit("embedded image exceeds 16 MiB");
            result.image = GlbEncodedImage { mime, { storage.bytes, storage.bytes + storage.size } };
        }
        GlbAsset decode(const Json& document, const uint8_t* binary, size_t binarySize, GlbGeometryMode geometryMode)
        {
            validateRequirements(document);
            Decoder decoder(document, binary, binarySize);
            GlbAsset result;
            for (const auto& [key, omission] : { std::pair<const char*, const char*> { "skins", "skeleton" }, { "animations", "animation" } }) {
                if (document.count(key) && !document.at(key).empty())
                    result.omissions.insert(omission);
            }
            const auto instances = readGlbScene(document);
            struct InstancedPrimitive {
                size_t instance;
                const Json* primitive;
            };
            std::vector<InstancedPrimitive> instancedPrimitives;
            for (size_t instance = 0; instance < instances.size(); ++instance) {
                const auto& mesh = document.at("meshes").at(instances[instance].mesh);
                object(mesh);
                const auto& primitives = mesh.at("primitives");
                if (!primitives.is_array() || primitives.empty())
                    invalid("mesh has no primitives");
                // Every primitive adds at least one triangle.
                if (primitives.size() > maximumFaces - instancedPrimitives.size())
                    limit("total triangle count exceeds budget");
                for (const auto& primitive : primitives)
                    instancedPrimitives.push_back({ instance, &primitive });
            }
            const auto partTableSize = [&](const Json& mesh) {
                if (!mesh.count("extras") || !mesh.at("extras").is_object() || !mesh.at("extras").count("dust3dParts"))
                    invalid("Dust3D part attribute requires a part table");
                const auto& table = mesh.at("extras").at("dust3dParts");
                if (!table.is_array())
                    invalid("Dust3D part table must be an array");
                for (const auto& entry : table) {
                    if (!entry.is_object() || !entry.count("id") || !entry.at("id").is_string()
                        || !entry.count("name") || !entry.at("name").is_string())
                        invalid("Dust3D part rows require a string ID and name");
                }
                return table.size();
            };
            std::map<size_t, size_t> partCounts;
            // One imported model has one material, as in the Qt application: the first one drawn.
            std::optional<size_t> selectedMaterial;
            for (const auto& source : instancedPrimitives) {
                object(*source.primitive);
                if (!source.primitive->count("material"))
                    continue;
                const size_t material = number(source.primitive->at("material"));
                indexed(document.at("materials"), material);
                if (!selectedMaterial)
                    selectedMaterial = material;
                else if (material != *selectedMaterial)
                    result.omissions.insert("extra materials");
            }
            bool selectedMaterialLacksUvs = false;
            bool hasVertexColors = false;
            std::map<std::array<size_t, 3>, size_t> canonicalPositions;
            std::map<std::pair<size_t, size_t>, std::vector<Vector3>> indexedPositions;
            size_t remainingIndexedPositions = 4 * maximumVertices;
            size_t remainingIndexedAttributes = 8 * maximumVertices;
            size_t remainingRepeatedRows = 8 * maximumVertices;
            // Removed triangles leave no output, so bound the authored input as well.
            size_t remainingSourceVertices = 8 * maximumVertices;
            size_t remainingTriangles = maximumFaces;
            for (const auto& source : instancedPrimitives) {
                const auto& primitive = *source.primitive;
                const size_t instanceIndex = source.instance;
                const auto& instance = instances[instanceIndex];
                const auto& transform = instance.transform;
                const bool isReflected = transform.isReflected();
                if (optionalNumber(primitive, "mode", 4) != 4)
                    unsupported("only triangle primitives are supported");
                if (primitive.count("targets"))
                    result.omissions.insert("morph shapes");
                const auto& attributes = primitive.at("attributes");
                object(attributes);
                for (auto it = attributes.begin(); it != attributes.end(); ++it) {
                    // Tangents only orient normal maps, which are reported separately.
                    if (it.key() == "JOINTS_0" || it.key() == "WEIGHTS_0")
                        result.omissions.insert("skeleton");
                    else if (it.key() != "POSITION" && it.key() != "NORMAL" && it.key() != "TANGENT" && it.key() != "TEXCOORD_0" && it.key() != "COLOR_0" && it.key() != "_PART")
                        result.omissions.insert("extra vertex data");
                }
                const auto positionAccessor = number(attributes.at("POSITION"));
                const auto positions = decoder.accessor(positionAccessor, "VEC3", maximumVertices);
                if (instanceIndex > 0) {
                    // Small triangle lists can share one large accessor, so bound repeated scans as well as output.
                    const size_t rows = positions.count * attributes.size();
                    if (rows > remainingRepeatedRows)
                        limit("repeated instance decoding exceeds budget");
                    remainingRepeatedRows -= rows;
                }
                const bool indexedOutput = geometryMode == GlbGeometryMode::originalIndexed;
                if (indexedOutput) {
                    // Primitives may reuse accessors, so charge every repeated scan, including part validation.
                    const size_t attributeRows = positions.count * (attributes.count("NORMAL") + attributes.count("TEXCOORD_0") + attributes.count("COLOR_0") + attributes.count("_PART"));
                    if (attributeRows > remainingIndexedAttributes)
                        limit("OBJ attribute decoding exceeds budget");
                    remainingIndexedAttributes -= attributeRows;
                }
                if (attributes.count("_PART")) {
                    const auto [partCount, inserted] = partCounts.try_emplace(instance.mesh, 0);
                    if (inserted)
                        partCount->second = partTableSize(document.at("meshes").at(instance.mesh));
                    const auto parts = decoder.accessor(number(attributes.at("_PART")), "SCALAR", maximumVertices);
                    if (parts.count != positions.count)
                        invalid("part index and position counts differ");
                    // Static exporters use exactly representable float component IDs.
                    // Geometry import validates this metadata without assigning authoring roles.
                    constexpr double maximumPartIndex = uint32_t { 1 } << std::numeric_limits<float>::digits;
                    for (size_t index = 0; index < parts.count; ++index) {
                        const double part = decoder.floating(parts, index, 0, maximumPartIndex);
                        if (part < 0 || std::floor(part) != part || part >= static_cast<double>(partCount->second))
                            invalid("part index does not resolve to a Dust3D part row");
                    }
                }
                const size_t base = result.model.vertices.size();
                const auto localPosition = [&](size_t index) {
                    return Vector3(decoder.floating(positions, index, 0), decoder.floating(positions, index, 1), decoder.floating(positions, index, 2));
                };
                const auto readPosition = [&](size_t index) {
                    const auto position = transform.position(localPosition(index));
                    for (const double value : { position.x(), position.y(), position.z() }) {
                        if (!std::isfinite(value) || std::abs(value) > maximumCoordinate)
                            limit("transformed position exceeds the coordinate range");
                    }
                    return position;
                };
                const std::vector<Vector3>* cachedPositions = nullptr;
                if (indexedOutput) {
                    const auto [entry, inserted] = indexedPositions.try_emplace({ instanceIndex, positionAccessor });
                    if (inserted) {
                        if (positions.count > remainingIndexedPositions)
                            limit("distinct OBJ position decoding exceeds budget");
                        remainingIndexedPositions -= positions.count;
                        entry->second.reserve(positions.count);
                        for (size_t index = 0; index < positions.count; ++index)
                            entry->second.push_back(readPosition(index));
                    }
                    cachedPositions = &entry->second;
                } else {
                    if (positions.count > remainingSourceVertices)
                        limit("repeated vertex decoding exceeds budget");
                    remainingSourceVertices -= positions.count;
                    if (positions.count > maximumVertices - base)
                        limit("total vertex count exceeds budget");
                    for (size_t index = 0; index < positions.count; ++index)
                        result.model.vertices.push_back(readPosition(index));
                }
                const auto& positionAt = [&](size_t index) -> const Vector3& {
                    return indexedOutput ? cachedPositions->at(index) : result.model.vertices[base + index];
                };
                if (selectedMaterial && primitive.count("material") && number(primitive.at("material")) == *selectedMaterial && !attributes.count("TEXCOORD_0"))
                    selectedMaterialLacksUvs = true;
                std::vector<Vector3> normals(attributes.count("NORMAL") ? positions.count : 0);
                std::vector<bool> lacksNormal(normals.size());
                if (attributes.count("NORMAL")) {
                    const auto values = decoder.accessor(number(attributes.at("NORMAL")), "VEC3", maximumVertices);
                    if (values.count != positions.count)
                        invalid("normal and position counts differ");
                    for (size_t index = 0; index < values.count; ++index) {
                        normals[index] = Vector3(decoder.floating(values, index, 0), decoder.floating(values, index, 1), decoder.floating(values, index, 2));
                        if (normals[index].length() < 1e-12) {
                            // Exporters write these beside zero-area triangles. The kept triangles supply a direction below.
                            lacksNormal[index] = true;
                            normals[index] = Vector3();
                            continue;
                        }
                        normals[index] = transform.normal(normals[index].normalized());
                    }
                }
                std::vector<Vector2> uvs;
                if (attributes.count("TEXCOORD_0")) {
                    const auto values = decoder.accessor(number(attributes.at("TEXCOORD_0")), "VEC2", maximumVertices);
                    if (values.count != positions.count)
                        invalid("UV and position counts differ");
                    for (size_t index = 0; index < values.count; ++index)
                        uvs.emplace_back(decoder.floating(values, index, 0), decoder.floating(values, index, 1));
                }
                std::vector<Color> colors(!indexedOutput || attributes.count("COLOR_0") ? positions.count : 0, Color(1, 1, 1, 1));
                if (attributes.count("COLOR_0")) {
                    hasVertexColors = true;
                    const size_t index = number(attributes.at("COLOR_0"));
                    const auto& description = indexed(document.at("accessors"), index);
                    const std::string type = description.at("type").get<std::string>();
                    if (type != "VEC3" && type != "VEC4")
                        invalid("invalid vertex color shape");
                    const auto values = decoder.accessor(index, type, maximumVertices);
                    if (values.count != positions.count)
                        invalid("color and position counts differ");
                    for (size_t i = 0; i < values.count; ++i)
                        colors[i] = Color(decoder.color(values, i, 0), decoder.color(values, i, 1), decoder.color(values, i, 2), type == "VEC4" ? decoder.color(values, i, 3) : 1);
                }
                std::vector<size_t> indices;
                const auto chargeTriangles = [&](size_t indexCount) {
                    if (indexCount / 3 > remainingTriangles)
                        limit("total triangle count exceeds budget");
                    remainingTriangles -= indexCount / 3;
                };
                if (primitive.count("indices")) {
                    const auto values = decoder.accessor(number(primitive.at("indices")), "SCALAR", maximumFaces * 3);
                    if (values.componentType == 5126 || values.normalized)
                        invalid("triangle indices require unsigned integer components");
                    chargeTriangles(values.count);
                    for (size_t index = 0; index < values.count; ++index) {
                        const size_t vertex = decoder.unsignedValue(values.bytes + index * values.stride, values.componentType);
                        const size_t reserved = values.componentType == 5121 ? 255 : values.componentType == 5123 ? 65535
                                                                                                                  : std::numeric_limits<uint32_t>::max();
                        if (vertex == reserved)
                            invalid("triangle index uses the reserved primitive-restart value");
                        if (vertex >= positions.count)
                            invalid("triangle index exceeds primitive vertex count");
                        indices.push_back(vertex);
                    }
                } else {
                    chargeTriangles(positions.count);
                    for (size_t index = 0; index < positions.count; ++index)
                        indices.push_back(index);
                }
                if (indices.size() % 3)
                    invalid("triangle index count is not divisible by three");
                // Exporters commonly leave zero-area triangles behind. They draw nothing and have no normal.
                // Check the authored triangle, because a small node scale shrinks valid geometry.
                size_t keptIndices = 0;
                for (size_t index = 0; index < indices.size(); index += 3) {
                    const auto origin = localPosition(indices[index]);
                    if (Vector3::crossProduct(localPosition(indices[index + 1]) - origin, localPosition(indices[index + 2]) - origin).length() < 1e-12)
                        continue;
                    for (size_t corner = 0; corner < 3; ++corner)
                        indices[keptIndices++] = indices[index + corner];
                }
                if (keptIndices != indices.size())
                    result.omissions.insert("zero-area triangles");
                indices.resize(keptIndices);
                if (isReflected) {
                    for (size_t index = 0; index < indices.size(); index += 3)
                        std::swap(indices[index + 1], indices[index + 2]);
                }
                const size_t firstFace = result.model.faces.size();
                const bool synthesizeFlatNormals = geometryMode == GlbGeometryMode::renderable && !attributes.count("NORMAL");
                std::vector<Vector3> faceNormals;
                if (synthesizeFlatNormals) {
                    if (indices.size() > maximumVertices - base)
                        limit("flat-normal corner expansion exceeds vertex budget");
                    faceNormals.reserve(indices.size() / 3);
                }
                for (size_t index = 0; index < indices.size(); index += 3) {
                    const size_t a = indices[index], b = indices[index + 1], c = indices[index + 2];
                    const auto origin = localPosition(a);
                    const auto normal = Vector3::crossProduct(localPosition(b) - origin, localPosition(c) - origin);
                    result.model.faces.push_back({ base + a, base + b, base + c });
                    const auto faceNormal = transform.normal((isReflected ? normal * -1.0 : normal).normalized());
                    if (synthesizeFlatNormals)
                        faceNormals.push_back(faceNormal);
                    for (const size_t vertex : { a, b, c }) {
                        if (!lacksNormal.empty() && lacksNormal[vertex])
                            normals[vertex] += faceNormal;
                    }
                    result.model.triangleCornerUvs.push_back(std::nullopt);
                    if (!uvs.empty()) {
                        const std::array<Vector2, 3> corners { uvs[a], uvs[b], uvs[c] };
                        result.model.triangleCornerUvs.back() = corners;
                        const std::array<PositionKey, 3> key { PositionKey(positionAt(a)), PositionKey(positionAt(b)), PositionKey(positionAt(c)) };
                        // Retain the inherited lookup for legacy consumers; parallel
                        // corners are authoritative when source positions coincide.
                        result.model.triangleUvs.emplace(key, corners);
                    }
                }
                for (size_t index = 0; index < lacksNormal.size(); ++index) {
                    if (lacksNormal[index])
                        normals[index] = normals[index].length() < 1e-6 ? Vector3(0, 0, 1) : normals[index].normalized();
                }
                if (synthesizeFlatNormals) {
                    // glTF requires flat normals when NORMAL is absent. Shared indexed
                    // corners must split so adjacent faces cannot smooth each other.
                    std::vector<Vector3> flatVertices;
                    std::vector<Vector3> flatNormals;
                    std::vector<Color> flatColors;
                    flatVertices.reserve(indices.size());
                    flatNormals.reserve(indices.size());
                    flatColors.reserve(indices.size());
                    for (size_t faceIndex = firstFace; faceIndex < result.model.faces.size(); ++faceIndex) {
                        auto& face = result.model.faces[faceIndex];
                        for (auto& vertex : face) {
                            flatVertices.push_back(result.model.vertices[vertex]);
                            flatNormals.push_back(faceNormals[faceIndex - firstFace]);
                            flatColors.push_back(colors[vertex - base]);
                            vertex = base + flatVertices.size() - 1;
                        }
                    }
                    result.model.vertices.resize(base);
                    result.model.vertices.insert(result.model.vertices.end(), flatVertices.begin(), flatVertices.end());
                    normals = std::move(flatNormals);
                    colors = std::move(flatColors);
                }
                if (indexedOutput) {
                    // Match preview bounds by retaining all authored-normal positions
                    // and only referenced positions when normals would be synthesized.
                    const auto retain = [&](size_t sourceIndex) {
                        const auto [alias, inserted] = canonicalPositions.try_emplace(
                            std::array<size_t, 3> { instanceIndex, positionAccessor, sourceIndex }, result.model.vertices.size());
                        if (inserted) {
                            if (result.model.vertices.size() == maximumVertices)
                                limit("total canonical vertex count exceeds budget");
                            result.model.vertices.push_back(positionAt(sourceIndex));
                            result.model.vertexColors.push_back(colors.empty() ? Color(1, 1, 1, 1) : colors[sourceIndex]);
                        }
                        return alias->second;
                    };
                    if (attributes.count("NORMAL")) {
                        for (size_t index = 0; index < positions.count; ++index)
                            retain(index);
                    } else {
                        std::sort(indices.begin(), indices.end());
                        const auto uniqueEnd = std::unique(indices.begin(), indices.end());
                        for (auto index = indices.begin(); index != uniqueEnd; ++index)
                            retain(*index);
                    }
                    for (size_t faceIndex = firstFace; faceIndex < result.model.faces.size(); ++faceIndex)
                        for (auto& vertex : result.model.faces[faceIndex])
                            vertex = canonicalPositions.at({ instanceIndex, positionAccessor, vertex - base });
                } else {
                    result.model.vertexNormals.insert(result.model.vertexNormals.end(), normals.begin(), normals.end());
                    result.model.vertexColors.insert(result.model.vertexColors.end(), colors.begin(), colors.end());
                }
            }
            if (result.model.faces.empty())
                invalid("the model has no triangles with area");
            // An empty color array lets the inherited generator retain part colors.
            // Mixed primitives need aligned white defaults only when colors are present.
            if (!hasVertexColors)
                result.model.vertexColors.clear();
            readMaterial(document, decoder, selectedMaterial, result);
            if (result.image && selectedMaterialLacksUvs)
                invalid("textured primitives require UVs on every triangle");
            if (result.image) {
                // Primitives with another material may lack UVs, but texture baking needs them on every
                // triangle of a textured model. A single point gives those triangles one flat color.
                for (auto& corners : result.model.triangleCornerUvs) {
                    if (!corners)
                        corners = std::array<Vector2, 3> {};
                }
            }
            return result;
        }
    }
    GlbAsset readGlb(const uint8_t* bytes, size_t size, GlbGeometryMode geometryMode)
    {
        if (size > maximumInput)
            limit("input exceeds 64 MiB");
        if (!bytes || size < 28)
            invalid("truncated header");
        if (word(bytes) != 0x46546c67 || word(bytes + 4) != 2 || word(bytes + 8) != size)
            invalid("invalid magic, version or total length");
        const uint8_t* json = nullptr;
        const uint8_t* binary = nullptr;
        size_t jsonSize = 0, binarySize = 0;
        for (size_t offset = 12; offset < size;) {
            if (size - offset < 8)
                invalid("truncated chunk header");
            const size_t length = word(bytes + offset);
            const uint32_t type = word(bytes + offset + 4);
            offset += 8;
            if (length % 4 || length > size - offset)
                invalid("invalid chunk length");
            if (type == 0x4e4f534a) {
                if (json || offset != 20 || !length)
                    invalid("JSON must be the first and only JSON chunk");
                if (length > maximumGlbJsonBytes)
                    limit("JSON exceeds 1 MiB");
                json = bytes + offset;
                jsonSize = length;
            } else if (type == 0x004e4942) {
                if (!json || binary || !length)
                    invalid("invalid BIN chunk ordering");
                binary = bytes + offset;
                binarySize = length;
            }
            offset += length;
        }
        if (!json || !binary)
            invalid("JSON and BIN chunks are required");
        try {
            return decode(parseJson(json, jsonSize), binary, binarySize, geometryMode);
        } catch (const Json::exception& cause) {
            invalid(std::string("invalid JSON or schema: ") + cause.what());
        }
    }
}
}
