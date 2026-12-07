// SPDX-License-Identifier: MIT
#include <dust3d/base/ds3_file.h>
#include <dust3d/base/snapshot_xml.h>
#include <iostream>
#include <json/json.hpp>
#include <native/Engine/Cancellation.h>
#include <native/Engine/GenerationPipeline.h>
#include <native/Engine/GlbGeometry.h>
#include <native/Engine/GlbReader.h>
#include <stdexcept>

namespace {
using Export = std::unique_ptr<Dust3DGlbExport, decltype(&dust3d_glb_export_destroy)>;

const std::string part = "{00000000-0000-4000-8000-000000000010}";
const std::string node = "{00000000-0000-4000-8000-000000000011}";
const std::string component = "{00000000-0000-4000-8000-000000000001}";

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

dust3d::Snapshot makeSnapshot()
{
    dust3d::Snapshot snapshot;
    snapshot.canvas = { { "originX", ".5" }, { "originY", ".5" }, { "originZ", ".5" } };
    snapshot.parts[part] = { { "id", part } };
    snapshot.nodes[node] = { { "id", node }, { "partId", part }, { "x", ".3" },
        { "y", ".5" }, { "z", ".5" }, { "radius", ".2" } };
    snapshot.components[component] = { { "id", component }, { "name", "vest @armor/2" },
        { "linkDataType", "partId" }, { "linkData", part }, { "combineMode", "Uncombined" } };
    snapshot.rootComponent["children"] = component;
    return snapshot;
}

std::vector<uint8_t> archiveXml(std::string_view xml, bool includesImport = false)
{
    dust3d::Ds3FileWriter writer;
    require(writer.add("model.xml", "model", xml.data(), xml.size()), "Could not prepare model XML");
    const char opaque = 'x';
    if (includesImport)
        require(writer.add("models/synthetic.glb", "asset", &opaque, 1), "Could not prepare opaque import item");
    std::vector<uint8_t> bytes;
    writer.save(bytes);
    return bytes;
}

std::vector<uint8_t> archive(const dust3d::Snapshot& snapshot, bool includesImport = false, bool includesFolds = false,
    std::string_view animationXml = {})
{
    std::string xml;
    dust3d::saveSnapshotToXmlString(snapshot, xml);
    if (includesFolds) {
        const auto attribute = xml.find("<component ");
        require(attribute != std::string::npos, "Could not locate the fixture component");
        xml.insert(attribute + sizeof("<component") - 1, " __wrapFolds=\"1\"");
    }
    if (!animationXml.empty()) {
        const auto animationEnd = xml.find("</animations>");
        require(animationEnd != std::string::npos, "Could not locate the fixture animation section");
        xml.insert(animationEnd, animationXml);
    }
    return archiveXml(xml, includesImport);
}

Export load(const std::vector<uint8_t>& bytes, const Dust3DGlbExportOptions& options, Dust3DError& error)
{
    return Export(dust3d_glb_export_load(bytes.data(), bytes.size(), &options, &error), dust3d_glb_export_destroy);
}

uint32_t word(const uint8_t* bytes)
{
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}

nlohmann::json readOutput(const uint8_t* bytes, size_t count)
{
    require(bytes && count >= 28, "GLB output is absent or truncated");
    require(word(bytes) == 0x46546c67 && word(bytes + 4) == 2 && word(bytes + 8) == count, "Invalid GLB header");
    const size_t length = word(bytes + 12);
    require(length <= count - 28 && length % 4 == 0 && word(bytes + 16) == 0x4e4f534a, "Invalid JSON chunk");
    require(word(bytes + 20 + length) == count - 28 - length && word(bytes + 24 + length) == 0x004e4942,
        "Invalid BIN chunk");
    return nlohmann::json::parse(bytes + 20, bytes + 20 + length);
}

void originalGenerationAndPublication()
{
    const Dust3DGlbExportOptions options { sizeof(Dust3DGlbExportOptions), 1024 * 1024, nullptr };
    Dust3DError error {};
    auto snapshot = makeSnapshot();
    snapshot.parts[part]["roughness"] = "1,0";
    snapshot.parts[part]["metallic"] = "0.0";
    snapshot.components[component]["wrapPattern"] = "None";
    snapshot.components[component]["wrapWrinkles"] = "0,0";
    const auto bytes = archive(snapshot);
    const auto exported = load(bytes, options, error);
    require(exported && error.status == DUST3D_STATUS_OK, "Static procedural export failed");
    const auto json = readOutput(dust3d_glb_export_bytes(exported.get()), dust3d_glb_export_byte_count(exported.get()));
    const auto& mesh = json.at("meshes").at(0);
    require(mesh.at("extras").at("dust3dParts").at(0).at("id") == component, "Component identity changed");
    require(mesh.at("extras").at("dust3dParts").at(0).at("name") == "vest @armor/2", "Equipment name changed");
    const auto& attributes = mesh.at("primitives").at(0).at("attributes");
    require(attributes.count("POSITION") && attributes.count("NORMAL") && attributes.count("_PART"), "Static attributes are missing");
    require(!json.count("images") && !json.count("skins") && !json.count("animations"), "Unexpected GLB capability");
    const auto reimported = dust3d::native::readGlb(
        dust3d_glb_export_bytes(exported.get()), dust3d_glb_export_byte_count(exported.get()));
    const auto positionAccessor = attributes.at("POSITION").get<size_t>();
    const auto positionCount = json.at("accessors").at(positionAccessor).at("count").get<size_t>();
    require(reimported.model.vertices.size() == positionCount && reimported.model.faces.size() * 3 == positionCount,
        "Independent reader must recover the exported triangle topology");
    auto malformed = json;
    const auto partAccessor = attributes.at("_PART").get<size_t>();
    malformed["accessors"][partAccessor]["count"] = positionCount - 1;
    const auto* exportedBytes = dust3d_glb_export_bytes(exported.get());
    const auto binaryOffset = 28 + word(exportedBytes + 12);
    const auto binarySize = dust3d_glb_export_byte_count(exported.get()) - binaryOffset;
    const auto invalidParts = dust3d::native::encodeGlbContainer(
        malformed.dump(), { exportedBytes + binaryOffset, exportedBytes + binaryOffset + binarySize }, 1024 * 1024);
    try {
        (void)dust3d::native::readGlb(invalidParts.data(), invalidParts.size());
        throw std::runtime_error("Incorrect part accessor count was accepted");
    } catch (const dust3d::native::DocumentError& failure) {
        require(failure.status() == DUST3D_STATUS_INVALID_DOCUMENT, "Malformed part metadata retains typed failure");
    }
    require(dust3d_glb_export_payload_bytes(exported.get()) <= options.maximum_output_payload_bytes, "Owner exceeded quota");

    auto limited = options;
    limited.maximum_output_payload_bytes = 256;
    require(!load(bytes, limited, error) && error.status == DUST3D_STATUS_LIMIT_EXCEEDED, "Logical quota should reject");

    const std::unique_ptr<Dust3DCancellationToken, decltype(&dust3d_cancellation_token_destroy)> cancellation(
        dust3d_cancellation_token_create(&error), dust3d_cancellation_token_destroy);
    require(bool(cancellation), "Could not create cancellation token");
    dust3d_cancellation_token_cancel(cancellation.get());
    limited = options;
    limited.cancellation = cancellation.get();
    require(!load(bytes, limited, error) && error.status == DUST3D_STATUS_CANCELLED, "Cancelled export returned an owner");
}

void rejectsUnsupportedAuthorship()
{
    const Dust3DGlbExportOptions options { sizeof(Dust3DGlbExportOptions), 1024 * 1024, nullptr };
    Dust3DError error {};
    const auto reject = [&](const dust3d::Snapshot& snapshot, bool includesImport = false, bool includesFolds = false) {
        require(!load(archive(snapshot, includesImport, includesFolds), options, error)
                && error.status == DUST3D_STATUS_UNSUPPORTED_ASSET,
            "Unsupported authored feature did not receive a typed rejection");
    };
    reject(makeSnapshot(), true);
    reject(makeSnapshot(), false, true);
    auto snapshot = makeSnapshot();
    snapshot.parts[part]["target"] = "ImportedModel";
    reject(snapshot);
    snapshot = makeSnapshot();
    snapshot.canvas["rigType"] = "Biped";
    reject(snapshot);
    snapshot = makeSnapshot();
    const std::string animation = "{00000000-0000-4000-8000-000000000020}";
    snapshot.animations[animation] = { { "id", animation }, { "name", "Sample" } };
    reject(snapshot);
    for (const auto* property : { "colorImageId", "wrapPattern", "wrapWrinkles" }) {
        snapshot = makeSnapshot();
        snapshot.components[component][property] = "1";
        reject(snapshot);
    }
    for (const auto* property : { "metallic", "metalness", "roughness", "emissive" }) {
        snapshot = makeSnapshot();
        snapshot.parts[part][property] = ".5";
        reject(snapshot);
    }
}

void rejectsLatentRigHollowAndHiddenClips()
{
    const Dust3DGlbExportOptions options { sizeof(Dust3DGlbExportOptions), 1024 * 1024, nullptr };
    Dust3DError error {};
    const auto reject = [&](const std::vector<uint8_t>& bytes) {
        require(!load(bytes, options, error) && error.status == DUST3D_STATUS_UNSUPPORTED_ASSET,
            "Static export silently omitted unsupported authorship");
    };

    auto snapshot = makeSnapshot();
    snapshot.parts[part]["hollowThickness"] = "0,5";
    reject(archive(snapshot));
    for (const auto* thickness : { "0", "1,0" }) {
        snapshot.parts[part]["hollowThickness"] = thickness;
        require(bool(load(archive(snapshot), options, error)), "Solid hollow endpoint failed");
    }

    snapshot = makeSnapshot();
    snapshot.canvas["rigType"] = "None";
    const std::string second = "{00000000-0000-4000-8000-000000000012}";
    const std::string edge = "{00000000-0000-4000-8000-000000000013}";
    snapshot.nodes[second] = snapshot.nodes.at(node);
    snapshot.nodes[second]["id"] = second;
    snapshot.nodes[second]["x"] = ".7";
    snapshot.edges[edge] = { { "id", edge }, { "from", node }, { "to", second }, { "partId", part } };
    require(bool(load(archive(snapshot), options, error)), "Unassigned tube failed");
    snapshot.edges[edge]["boneName"] = "Root";
    reject(archive(snapshot));

    auto garment = makeSnapshot();
    garment.components[component]["wrapBindTo"] = component;
    reject(archive(garment));

    const auto blank = makeSnapshot();
    reject(archive(blank, false, false,
        "</animations><animations><animation id='{00000000-0000-4000-8000-000000000020}' name='Hidden'/>"));
    reject(archive(blank, false, false,
        "<animation name='Missing ID'/>"));
}

void rejectsAmbiguousStaticXmlAndLatentEyelids()
{
    const Dust3DGlbExportOptions options { sizeof(Dust3DGlbExportOptions), 1024 * 1024, nullptr };
    Dust3DError error {};
    auto source = makeSnapshot();
    source.canvas["rigType"] = "None";
    source.canvas["headHasEyelids"] = "false";
    const auto valid = load(archive(source), options, error);
    require(bool(valid), "Default eyelid setting rejected");
    const auto* before = dust3d_glb_export_bytes(valid.get());
    const auto size = dust3d_glb_export_byte_count(valid.get());
    require(before && size > 0, "Expected prior output");
    const std::vector<uint8_t> saved(before, before + size);

    source.canvas["headHasEyelids"] = "true";
    require(!load(archive(source), options, error) && error.status == DUST3D_STATUS_UNSUPPORTED_ASSET,
        "Enabled eyelid setting bypassed static admission with rig disabled");

    std::string xml;
    dust3d::saveSnapshotToXmlString(makeSnapshot(), xml);
    const auto reject = [&](std::string_view after, std::string_view extra) {
        auto malformed = xml;
        const auto position = malformed.find(after);
        require(position != std::string::npos, "Could not locate fixture insertion");
        malformed.insert(position + after.size(), extra);
        require(!load(archiveXml(malformed), options, error) && error.status == DUST3D_STATUS_INVALID_DOCUMENT,
            "Ambiguous source was not rejected before snapshot conversion");
    };
    const auto validArchive = archiveXml(xml);
    std::string malformedHeader(validArchive.begin(), validArchive.end());
    const auto firstLine = malformedHeader.find('\n');
    const auto offsetPosition = malformedHeader.rfind(' ', firstLine) + 1;
    const auto binaryOffset = std::stoul(malformedHeader.substr(offsetPosition, firstLine - offsetPosition));
    const auto itemOffset = malformedHeader.find("offset=", firstLine);
    const std::string duplicate = "offset='9' ";
    require(itemOffset < binaryOffset, "Could not locate the model item offset");
    malformedHeader.insert(itemOffset, duplicate);
    auto replacementOffset = std::to_string(binaryOffset + duplicate.size());
    require(replacementOffset.size() <= firstLine - offsetPosition, "Cannot preserve archive header width");
    replacementOffset.insert(replacementOffset.begin(), firstLine - offsetPosition - replacementOffset.size(), '0');
    malformedHeader.replace(offsetPosition, firstLine - offsetPosition, replacementOffset);
    const std::vector<uint8_t> duplicateHeader(malformedHeader.begin(), malformedHeader.end());
    require(!load(duplicateHeader, options, error) && error.status == DUST3D_STATUS_INVALID_DOCUMENT,
        "Duplicate archive item offsets must be rejected");
    reject("</parts>", "<parts><part id='" + part + "' hollowThickness='.5' metallic='.5'/></parts>");
    reject("</components>", "<components><component id='" + component + "' colorImageId='hidden'/></components>");
    reject("</edges>", "<edges/>");
    reject("</nodes>", "<nodes/>");
    reject("</animations>", "<animations/>");
    reject("</parts>", "<partIdList/><partIdList/>");
    reject("<canvas", " rigType='Biped' rigType='None'");
    reject("<part ", "hollowThickness='.5' hollowThickness='0' ");
    reject("<component ", "colorImageId='hidden' colorImageId='' ");
    require(dust3d_glb_export_byte_count(valid.get()) == size && std::equal(saved.begin(), saved.end(), before),
        "Rejected source changed a previously published owner");
}

void cancelledJsonWritePreservesBufferedPrefix()
{
    Dust3DCancellationToken token;
    dust3d::native::GlbJsonBuffer buffer(64, &token);
    std::ostream stream(&buffer);
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream << "{";
    token.cancelled.store(true, std::memory_order_relaxed);
    try {
        stream << nlohmann::json("part name");
        throw std::runtime_error("Cancelled JSON serialization continued");
    } catch (const dust3d::native::DocumentError& error) {
        require(error.status() == DUST3D_STATUS_CANCELLED && buffer.bytes() == "{",
            "Cancellation must stop JSON writes before changing the prefix");
    }
}

void combinedPartsKeepNamesAndGeneratedUvs()
{
    auto snapshot = makeSnapshot();
    snapshot.components[component]["combineMode"] = "Normal";
    const Dust3DGlbExportOptions options { sizeof(Dust3DGlbExportOptions), 1024 * 1024, nullptr };
    Dust3DError error {};
    const auto exported = load(archive(snapshot), options, error);
    require(exported && error.status == DUST3D_STATUS_OK, "Combined geometry must export");
    const auto json = readOutput(dust3d_glb_export_bytes(exported.get()), dust3d_glb_export_byte_count(exported.get()));
    const auto& mesh = json.at("meshes").at(0);
    require(mesh.at("extras").at("dust3dParts").at(0).at("name") == "vest @armor/2", "Combined component name changed");
    require(mesh.at("primitives").at(0).at("attributes").count("TEXCOORD_0"), "Generated procedural UVs are missing");
}

void collapsedFloatTriangleCannotReplacePublishedOutput()
{
    dust3d::Object object;
    object.vertices = { { 999999, 0, 0 }, { 999999.00001, 0, 0 }, { 999999, 1, 0 } };
    object.triangles = { { 0, 1, 2 } };
    std::vector<uint8_t> bytes { 1, 2, 3 };
    Dust3DMesh preview;
    dust3d::native::GenerationOutputs outputs;
    outputs.purpose = dust3d::native::GenerationPurpose::originalExport;
    outputs.glbDocument = &bytes;
    try {
        dust3d::native::prepareGeneratedObject(object, nullptr, preview, outputs);
    } catch (const std::invalid_argument& failure) {
        require(std::string_view(failure.what()).find("float precision") != std::string_view::npos,
            "Collapsed geometry must report the conversion failure");
        require(bytes == std::vector<uint8_t>({ 1, 2, 3 }), "Failed GLB preparation must preserve the previous result");
        return;
    }
    throw std::runtime_error("A triangle collapsed by float conversion was published");
}

void staticGeometryAndAtomicPreparation()
{
    dust3d::Object object;
    object.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
    object.triangles = { { 0, 1, 2 }, { 0, 1, 2 }, { 0, 1, 2 }, { 0, 1, 2 } };
    const dust3d::Uuid a(component);
    const dust3d::Uuid b("{00000000-0000-4000-8000-000000000002}");
    object.triangleComponentIds = { b, a, b, {} };
    const std::string shield = u8"shield \"\\\n雪 \U0001F6E1";
    object.componentNames = { { a, "vest @armor/2" }, { b, shield } };
    object.vertexColors = { { .5, 0, 0, .5 }, { 0, 1, 0 }, { 0, 0, 1 } };
    const dust3d::ProceduralTriangleUv procedural { a,
        { dust3d::Vector2(.125, .25), dust3d::Vector2(.75, .25), dust3d::Vector2(.125, .5) }, std::nullopt };
    object.triangleProceduralUvs.resize(object.triangles.size(), procedural);
    object.triangleProceduralUvs.back().reset();
    std::vector<uint8_t> bytes;
    Dust3DMesh preview;
    dust3d::native::GenerationOutputs outputs;
    outputs.purpose = dust3d::native::GenerationPurpose::originalExport;
    outputs.glbDocument = &bytes;
    dust3d::native::prepareGeneratedObject(object, nullptr, preview, outputs);
    const auto json = readOutput(bytes.data(), bytes.size());
    const size_t jsonSize = word(bytes.data() + 12);
    auto compact = json.dump();
    compact.resize((compact.size() + 3) & ~size_t { 3 }, ' ');
    require(std::string_view(reinterpret_cast<const char*>(bytes.data() + 20), jsonSize) == compact,
        "Streamed JSON must match the compact serializer and GLB padding");
    const auto& mesh = json.at("meshes").at(0);
    const auto& attributes = mesh.at("primitives").at(0).at("attributes");
    require(attributes.count("COLOR_0") == 1, "Vertex color missing");
    require(attributes.count("TEXCOORD_0"), "Procedural UVs must be exported");
    const auto uvRoundTrip = dust3d::native::readGlb(bytes.data(), bytes.size());
    require(std::abs(uvRoundTrip.model.vertexColors.front().red() - .214041) < .000001
            && uvRoundTrip.model.vertexColors.front().alpha() == .5,
        "Procedural midtones become linear while alpha stays unchanged");
    size_t triangleIndex = 0;
    for (const auto& triangle : uvRoundTrip.model.triangleCornerUvs) {
        const bool mapped = ++triangleIndex < object.triangles.size();
        require(triangle.has_value(), "Round-trip lost procedural UVs");
        for (size_t corner = 0; corner < 3; ++corner)
            require((*triangle)[corner].x() == (mapped ? procedural.uv[corner].x() : 0)
                    && (*triangle)[corner].y() == (mapped ? procedural.uv[corner].y() : 0),
                "Procedural UV values changed");
    }
    const auto& parts = mesh.at("extras").at("dust3dParts");
    require(parts.size() == 3, "Part table must deduplicate repeated owners");
    require(parts.at(0).at("id") == b.toString() && parts.at(0).at("name") == shield, "First owner changed");
    require(parts.at(1).at("id") == a.toString() && parts.at(1).at("name") == "vest @armor/2", "Second owner changed");
    require(parts.at(2).at("id") == "" && parts.at(2).at("name") == "", "Unknown owner changed");

    const auto& accessor = json.at("accessors").at(attributes.at("_PART").get<size_t>());
    require(accessor.at("type") == "SCALAR" && accessor.at("componentType") == 5126 && accessor.at("count") == 12
            && accessor.value("byteOffset", size_t { 0 }) == 0,
        "Part accessor must describe one FLOAT per corner");
    const auto& view = json.at("bufferViews").at(accessor.at("bufferView").get<size_t>());
    const size_t binStart = 28 + word(bytes.data() + 12);
    const auto partOffset = view.at("byteOffset").get<size_t>();
    const uint32_t expected[] = { 0, 0, 0, 0x3f800000, 0x3f800000, 0x3f800000, 0, 0, 0, 0x40000000, 0x40000000, 0x40000000 };
    require(view.at("buffer") == 0 && view.at("byteLength") == sizeof(expected) && !view.count("byteStride")
            && partOffset <= bytes.size() - binStart && sizeof(expected) <= bytes.size() - binStart - partOffset,
        "Part buffer view must describe a packed BIN range");
    for (size_t index = 0; index < 12; ++index)
        require(word(bytes.data() + binStart + partOffset + index * 4) == expected[index], "Part FLOAT bytes changed");
    auto danglingPart = bytes;
    const size_t firstPart = binStart + partOffset;
    // 3.0F is an exact integer, but the three-row table ends at index 2.
    danglingPart[firstPart + 2] = 0x40;
    danglingPart[firstPart + 3] = 0x40;
    bool rejectedDanglingPart = false;
    try {
        dust3d::native::readGlb(danglingPart.data(), danglingPart.size());
    } catch (const std::exception&) {
        rejectedDanglingPart = true;
    }
    require(rejectedDanglingPart, "Part metadata must resolve to an existing row");
    const auto& material = json.at("materials").at(0);
    require(material.at("alphaMode") == "BLEND", "Vertex alpha lost");
    require(material.at("pbrMetallicRoughness").at("metallicFactor") == 0, "Default material must be dielectric");
    const auto saved = bytes;
    outputs.maximumGlbBytes = saved.size();
    bytes.clear();
    dust3d::native::prepareGeneratedObject(object, nullptr, preview, outputs);
    require(bytes == saved && preview.vertices.empty(), "Exact output quota changed the GLB bytes");
    Dust3DCancellationToken token;
    outputs.cancellation = &token;
    require(dust3d::native::encodeGlbGeometry(object, saved.size(), &token) == saved,
        "An active cancellation token changed geometry bytes");
    token.cancelled.store(true, std::memory_order_relaxed);
    try {
        (void)dust3d::native::encodeGlbGeometry(object, saved.size(), &token);
        throw std::runtime_error("Cancelled geometry was encoded");
    } catch (const dust3d::native::DocumentError& error) {
        require(error.status() == DUST3D_STATUS_CANCELLED, "Geometry cancellation lost its typed status");
    }
    try {
        dust3d::native::prepareGeneratedObject(object, nullptr, preview, outputs);
        throw std::runtime_error("Cancelled geometry was published");
    } catch (const dust3d::native::DocumentError& error) {
        require(error.status() == DUST3D_STATUS_CANCELLED && bytes == saved && preview.vertices.empty(),
            "Cancelled preparation replaced published output");
    }
    outputs.cancellation = nullptr;
    outputs.maximumGlbBytes = saved.size() - 1;
    try {
        dust3d::native::prepareGeneratedObject(object, nullptr, preview, outputs);
        throw std::runtime_error("Logical quota accepted");
    } catch (const std::length_error& error) {
        require(std::string_view(error.what()) == "GLB JSON exceeds its byte limit", "Quota must stop JSON serialization");
        require(bytes == saved && preview.vertices.empty(), "Failed original export replaced published output");
    }
}
}

int main()
{
    try {
        originalGenerationAndPublication();
        rejectsUnsupportedAuthorship();
        rejectsLatentRigHollowAndHiddenClips();
        rejectsAmbiguousStaticXmlAndLatentEyelids();
        cancelledJsonWritePreservesBufferedPrefix();
        combinedPartsKeepNamesAndGeneratedUvs();
        collapsedFloatTriangleCannotReplacePublishedOutput();
        staticGeometryAndAtomicPreparation();
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
    return 0;
}
