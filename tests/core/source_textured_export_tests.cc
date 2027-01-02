// SPDX-License-Identifier: MIT
#include <Dust3DBridge.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <dust3d/base/ds3_file.h>
#include <dust3d/base/snapshot_xml.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <json/json.hpp>
#include <memory>
#include <native/Engine/GlbReader.h>
#include <native/Engine/PngEncoding.h>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Glb = std::unique_ptr<Dust3DGlbExport, decltype(&dust3d_glb_export_destroy)>;
using Fbx = std::unique_ptr<Dust3DFbxExport, decltype(&dust3d_fbx_export_destroy)>;
using Bake = std::unique_ptr<Dust3DSourceBakedMesh, decltype(&dust3d_source_baked_mesh_destroy)>;
using Bytes = std::vector<uint8_t>;

const std::string modelId = "{00000300-0000-4000-8000-000000000300}";
const std::string assetName = "models/" + modelId + ".glb";

void require(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error(message);
}

Bytes read(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    require(bool(file), "Missing fixture " + path);
    return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
}

/// The fixture document, edited in memory and written with its original model.
struct Document {
    dust3d::Snapshot snapshot;
    Bytes model;

    explicit Document(const Bytes& archive)
    {
        dust3d::Ds3FileReader reader(archive.data(), archive.size());
        Bytes xml;
        reader.loadItem("model.xml", &xml);
        reader.loadItem(assetName, &model);
        require(!xml.empty() && !model.empty(), "Could not read the fixture archive");
        xml.push_back(0);
        dust3d::loadSnapshotFromXmlString(&snapshot, reinterpret_cast<char*>(xml.data()));
    }
    /// Add a separate sphere. Each index gives new identities and a new place.
    void addSphere(int index, const std::string& color)
    {
        const auto identity = [&](int kind) { return "{0000000" + std::to_string(kind) + "-0000-4000-8000-00000000090" + std::to_string(index) + "}"; };
        const auto part = identity(1), node = identity(2), component = identity(3);
        snapshot.parts[part] = { { "id", part } };
        snapshot.nodes[node] = { { "id", node }, { "partId", part }, { "x", std::to_string(3 + index) }, { "y", ".5" }, { "z", ".5" }, { "radius", ".2" } };
        snapshot.components[component] = { { "id", component }, { "name", "sphere" }, { "color", color },
            { "linkDataType", "partId" }, { "linkData", part }, { "combineMode", "Uncombined" } };
        snapshot.rootComponent["children"] += "," + component;
    }
    Bytes archive() const
    {
        std::string xml;
        dust3d::saveSnapshotToXmlString(snapshot, xml);
        dust3d::Ds3FileWriter writer;
        require(writer.add("model.xml", "model", xml.data(), xml.size()) && writer.add(assetName, "asset", model.data(), model.size()),
            "Could not write the edited fixture");
        Bytes bytes;
        writer.save(bytes);
        return bytes;
    }
};

struct Settings {
    Bytes pixels { 128, 128, 128, 128 };
    Dust3DModelBakeImage image {};
    Dust3DSourceTexturedExportOptions options {};

    Settings()
    {
        image = { modelId.data(), modelId.size(), { 1, 1, 4, pixels.size(), pixels.data() } };
        options.struct_size = sizeof(options);
        auto& bake = options.bake;
        bake.struct_size = sizeof(bake);
        bake.legacy.struct_size = sizeof(bake.legacy);
        bake.legacy.atlas_texture_size = bake.legacy.color_size = bake.legacy.material_size = bake.legacy.normal_size = 256;
        bake.model_images = &image;
        bake.model_image_count = 1;
    }
    Settings(const Settings&) = delete;
    Settings& operator=(const Settings&) = delete;
};

Glb exportGlb(const Bytes& bytes, const Settings& settings, Dust3DError& error)
{
    return Glb(dust3d_glb_export_load_source_textured(bytes.data(), bytes.size(), &settings.options, &error), dust3d_glb_export_destroy);
}
Fbx exportFbx(const Bytes& bytes, const Settings& settings, Dust3DError& error)
{
    return Fbx(dust3d_fbx_export_load_source_textured(bytes.data(), bytes.size(), &settings.options, &error), dust3d_fbx_export_destroy);
}
Bake referenceBake(const Bytes& bytes, const Settings& settings)
{
    Dust3DError error {};
    Bake result(dust3d_source_baked_mesh_load(bytes.data(), bytes.size(), &settings.options.bake, &error), dust3d_source_baked_mesh_destroy);
    require(bool(result), std::string("Reference bake failed: ") + error.message);
    return result;
}
Bytes referencePng(const Dust3DSourceBakedMesh* baked, uint32_t map)
{
    const auto view = dust3d_source_baked_mesh_texture(baked, map);
    require(view.pixels, "Reference bake has no requested map");
    return dust3d::native::encodePng({ view.width, view.height, { view.pixels, view.pixels + view.byte_count } });
}

uint32_t word(const uint8_t* bytes)
{
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}

struct Parsed {
    nlohmann::json json;
    Bytes binary;

    explicit Parsed(const Dust3DGlbExport* output)
    {
        const auto* bytes = dust3d_glb_export_bytes(output);
        const size_t length = word(bytes + 12);
        json = nlohmann::json::parse(bytes + 20, bytes + 20 + length);
        binary.assign(bytes + 28 + length, bytes + dust3d_glb_export_byte_count(output));
    }
    Bytes view(size_t index) const
    {
        const auto& record = json.at("bufferViews").at(index);
        const auto offset = record.value("byteOffset", size_t { 0 });
        return { binary.begin() + offset, binary.begin() + offset + record.at("byteLength").get<size_t>() };
    }
    Bytes accessor(size_t index) const { return view(json.at("accessors").at(index).at("bufferView").get<size_t>()); }
    Bytes image(const nlohmann::json& reference) const
    {
        const auto source = json.at("textures").at(reference.at("index").get<size_t>()).at("source").get<size_t>();
        return view(json.at("images").at(source).at("bufferView").get<size_t>());
    }
    const nlohmann::json& primitives() const { return json.at("meshes").at(0).at("primitives"); }
};

void importedModelKeepsItsSurface(const Bytes& bytes)
{
    const Settings settings;
    Dust3DError error {};
    const auto output = exportGlb(bytes, settings, error);
    require(bool(output), std::string("Imported GLB export failed: ") + error.message);
    const std::string warning = dust3d_glb_export_warning(output.get());
    require(warning.find("not yet") == std::string::npos, "A baked model must not keep the untextured notice: " + warning);

    const auto baked = referenceBake(bytes, settings);
    const Parsed file(output.get());
    require(file.primitives().size() == 1 && file.json.at("materials").size() == 1 && !file.primitives().at(0).count("indices"),
        "A model with one material needs one primitive");
    const auto& material = file.json.at("materials").at(0);
    require(material.at("alphaMode") == "MASK" && material.at("alphaCutoff") == 0.375 && material.at("doubleSided") == true,
        "The imported alpha and side settings must survive");
    require(file.json.at("samplers").size() == 1 && file.json.at("samplers").at(0).at("minFilter") == 9729, "Mipmaps would blend the packed source triangles");
    const auto& surface = material.at("pbrMetallicRoughness");
    require(file.image(surface.at("baseColorTexture")) == referencePng(baked.get(), DUST3D_TEXTURE_COLOR), "The color map must equal the source bake");
    require(file.image(material.at("emissiveTexture")) == referencePng(baked.get(), DUST3D_TEXTURE_EMISSIVE), "The emissive map must equal the source bake");
    require(surface.count("metallicRoughnessTexture") == 1, "The imported metallic and roughness factors must be written");

    const auto count = dust3d_source_baked_mesh_triangle_count(baked.get());
    const auto& attributes = file.primitives().at(0).at("attributes");
    require(!attributes.count("COLOR_0"), "Vertex colors are already in the color map");
    const auto uvs = file.accessor(attributes.at("TEXCOORD_0").get<size_t>());
    require(uvs.size() == count * 24, "Every corner needs a UV");
    for (size_t face = 0; face < count; ++face) {
        for (size_t corner = 0; corner < 3; ++corner) {
            for (size_t axis = 0; axis < 2; ++axis) {
                float value = 0;
                std::memcpy(&value, uvs.data() + (face * 6 + corner * 2 + axis) * 4, 4);
                require(value == static_cast<float>(dust3d_source_baked_mesh_triangles(baked.get())[face].uv[corner][axis]), "UVs must address the source atlas");
            }
        }
    }
    const auto asset = dust3d::native::readGlb(dust3d_glb_export_bytes(output.get()), dust3d_glb_export_byte_count(output.get()));
    require(asset.model.faces.size() == count && asset.image && asset.alphaMode == dust3d::native::GlbAlphaMode::Mask, "The file must import again with its texture");
}

void mixedDocumentSeparatesMaterials(const Bytes& bytes)
{
    Document document(bytes);
    for (auto& component : document.snapshot.components)
        component.second["combineMode"] = "Uncombined";
    document.addSphere(1, "#ff3060c0");
    document.addSphere(2, "#803060c0");
    const auto archive = document.archive();
    const Settings settings;
    Dust3DError error {};
    const auto output = exportGlb(archive, settings, error);
    require(bool(output), std::string("Mixed GLB export failed: ") + error.message);
    const Parsed file(output.get());
    require(file.primitives().size() == 3 && file.json.at("materials").size() == 3, "Masked, opaque and translucent surfaces need three materials");
    std::set<std::string> modes;
    std::set<uint32_t> corners;
    const auto total = file.json.at("accessors").at(file.primitives().at(0).at("attributes").at("POSITION").get<size_t>()).at("count").get<size_t>();
    for (const auto& primitive : file.primitives()) {
        require(primitive.at("attributes") == file.primitives().at(0).at("attributes"), "Primitives must share their corner attributes");
        const auto& material = file.json.at("materials").at(primitive.at("material").get<size_t>());
        const auto mode = material.value("alphaMode", std::string("OPAQUE"));
        modes.insert(mode);
        require(material.value("doubleSided", false) == (mode == "MASK"), "Only the imported model is double sided");
        const auto indices = file.accessor(primitive.at("indices").get<size_t>());
        require(mode != "MASK" || indices.size() == 4 * 3 * 4, "The masked material must own the four imported triangles");
        for (size_t offset = 0; offset < indices.size(); offset += 4)
            require(word(indices.data() + offset) < total && corners.insert(word(indices.data() + offset)).second, "Every corner belongs to one primitive");
    }
    require(modes == std::set<std::string> { "BLEND", "MASK", "OPAQUE" } && corners.size() == total, "Primitives must cover the whole mesh");
    const auto asset = dust3d::native::readGlb(dust3d_glb_export_bytes(output.get()), dust3d_glb_export_byte_count(output.get()));
    require(asset.model.faces.size() == total / 3, "Every primitive must import again");
}

void collapsedTriangleAddsNoMaterial(const Bytes& bytes)
{
    // One node flattens the model, so one of its four translucent triangles becomes a line.
    Document document(bytes);
    document.snapshot.edges.clear();
    document.snapshot.nodes.erase(std::prev(document.snapshot.nodes.end()));
    const auto archive = document.archive();
    const Settings settings;
    Dust3DError error {};
    const auto output = exportGlb(archive, settings, error);
    require(bool(output), std::string("Flattened GLB export failed: ") + error.message);
    require(dust3d_source_baked_mesh_triangle_count(referenceBake(archive, settings).get()) == 3, "The preview must drop the collapsed triangle");
    const Parsed file(output.get());
    const auto position = file.primitives().at(0).at("attributes").at("POSITION").get<size_t>();
    require(file.json.at("accessors").at(position).at("count") == 12, "The export keeps every original triangle");
    require(file.json.at("materials").size() == 1 && file.json.at("materials").at(0).at("alphaMode") == "MASK",
        "A collapsed triangle must share the model's material");
}

void fbxCarriesTheSameMaps(const Bytes& bytes)
{
    const Settings settings;
    Dust3DError error {};
    const auto output = exportFbx(bytes, settings, error);
    require(bool(output), std::string("Imported FBX export failed: ") + error.message);
    require(std::string(dust3d_fbx_export_warning(output.get())).find("not yet") == std::string::npos, "A baked FBX must not keep the untextured notice");
    const auto baked = referenceBake(bytes, settings);
    const Bytes file(dust3d_fbx_export_bytes(output.get()), dust3d_fbx_export_bytes(output.get()) + dust3d_fbx_export_byte_count(output.get()));
    const auto color = referencePng(baked.get(), DUST3D_TEXTURE_COLOR);
    require(std::search(file.begin(), file.end(), color.begin(), color.end()) != file.end(), "The FBX must embed the source color map");
}

void failuresKeepTheirCause(const Bytes& bytes)
{
    const auto rejects = [&](const Bytes& input, const Settings& settings, Dust3DStatus status, const std::string& message, bool isFbxAffected = true) {
        Dust3DError error {};
        require(!exportGlb(input, settings, error) && error.status == status && error.message[0], "GLB: " + message);
        error = {};
        require(!isFbxAffected || (!exportFbx(input, settings, error) && error.status == status && error.message[0]), "FBX: " + message);
    };
    Settings settings;
    settings.options.struct_size -= 1;
    rejects(bytes, settings, DUST3D_STATUS_INVALID_DOCUMENT, "Option sizes must match");
    settings.options.struct_size += 1;
    settings.options.bake.model_image_count = 0;
    rejects(bytes, settings, DUST3D_STATUS_UNSUPPORTED_ASSET, "A textured model needs its decoded image");
    settings.options.bake.model_image_count = 1;
    settings.options.maximum_png_payload_bytes = 57;
    rejects(bytes, settings, DUST3D_STATUS_LIMIT_EXCEEDED, "The PNG quota must hold");
    settings.options.maximum_png_payload_bytes = 0;
    settings.options.maximum_output_payload_bytes = 1024;
    rejects(bytes, settings, DUST3D_STATUS_LIMIT_EXCEEDED, "The output quota must hold");
    settings.options.maximum_output_payload_bytes = 0;

    Document rigged(bytes);
    rigged.snapshot.canvas["rigType"] = "Fish";
    rejects(rigged.archive(), settings, DUST3D_STATUS_UNSUPPORTED_ASSET, "A static GLB must not drop a rig silently", false);

    Dust3DError error {};
    std::unique_ptr<Dust3DCancellationToken, decltype(&dust3d_cancellation_token_destroy)> token(dust3d_cancellation_token_create(&error), dust3d_cancellation_token_destroy);
    settings.options.bake.legacy.cancellation = token.get();
    rejects(bytes, settings, DUST3D_STATUS_INVALID_DOCUMENT, "Cancellation tokens must agree");
    settings.options.cancellation = token.get();
    dust3d_cancellation_token_cancel(token.get());
    rejects(bytes, settings, DUST3D_STATUS_CANCELLED, "Cancellation must stop the export");
}

/// Small imported triangles next to a large part must stay at least a texel wide at any density.
void smallModelSurvivesHighDensity(const Bytes& archive)
{
    Document document(archive);
    document.addSphere(1, "#ffff0000");
    for (auto& [id, node] : document.snapshot.nodes)
        if (id.rfind("{00000002", 0) == 0)
            node["radius"] = "400";
    Settings settings;
    settings.options.bake.legacy.atlas_texture_size = 4096;
    const auto baked = referenceBake(document.archive(), settings);
    size_t imported = 0;
    for (size_t index = 0; index < dust3d_source_baked_mesh_triangle_count(baked.get()); ++index)
        imported += dust3d_source_baked_mesh_triangles(baked.get())[index].model_index != SIZE_MAX;
    require(imported > 0, "The imported model must keep its triangles");
}

/// Parts sit in a scaled region beside the imported charts, so they need more spacing than a plain document.
void mixedDocumentKeepsLevels(const Bytes& archive)
{
    Document document(archive);
    document.addSphere(1, "#ffff0000");
    document.addSphere(2, "#ff0000ff");
    const auto bytes = document.archive();
    Settings settings;
    Dust3DSourceBakeMipOptions options {};
    options.struct_size = sizeof(options);
    options.source = settings.options.bake;
    options.source.legacy.color_size = 512;
    options.maximum_levels = 3;
    Dust3DError error {};
    Bake baked(dust3d_source_baked_mesh_load_with_mips(bytes.data(), bytes.size(), &options, &error), dust3d_source_baked_mesh_destroy);
    require(bool(baked), error.message);
    const auto lod = dust3d_source_baked_mesh_maximum_sampling_lod(baked.get());
    require(lod >= 1, "A mixed document with several parts must keep smaller levels");
    // The smallest level still shows each part in its own color.
    const auto level = dust3d_source_baked_mesh_texture_level(baked.get(), DUST3D_TEXTURE_COLOR, static_cast<size_t>(lod));
    size_t red = 0, blue = 0;
    for (size_t index = 0; index < level.byte_count; index += 4) {
        const auto* pixel = level.pixels + index;
        red += pixel[0] == 255 && !pixel[1] && !pixel[2];
        blue += !pixel[0] && !pixel[1] && pixel[2] == 255;
        require(!(pixel[0] && pixel[2] && !pixel[1]), "Neighboring parts must not blend");
    }
    require(red && blue, "Both parts must remain at the smallest level");
}
}

int main(int argc, char** argv)
{
    try {
        require(argc == 2, "Expected the fixture directory");
        const auto bytes = read(std::string(argv[1]) + "/ImportedSurface.ds3");
        importedModelKeepsItsSurface(bytes);
        mixedDocumentSeparatesMaterials(bytes);
        collapsedTriangleAddsNoMaterial(bytes);
        fbxCarriesTheSameMaps(bytes);
        failuresKeepTheirCause(bytes);
        smallModelSurvivesHighDensity(bytes);
        mixedDocumentKeepsLevels(bytes);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
