// SPDX-License-Identifier: MIT
#include <Dust3DBridge.h>
#include <cmath>
#include <cstring>
#include <dust3d/base/ds3_file.h>
#include <dust3d/base/snapshot_xml.h>
#include <dust3d/uv/cloth_folds.h>
#include <iostream>
#include <json/json.hpp>
#include <native/Engine/GlbGeometry.h>
#include <native/Engine/GlbReader.h>
#include <stdexcept>

namespace {
using Export = std::unique_ptr<Dust3DGlbExport, decltype(&dust3d_glb_export_destroy)>;
using Baked = std::unique_ptr<Dust3DBakedMesh, decltype(&dust3d_baked_mesh_destroy)>;

const std::string part = "{00000000-0000-4000-8000-000000000010}";
const std::string node = "{00000000-0000-4000-8000-000000000011}";
const std::string component = "{00000000-0000-4000-8000-000000000001}";
constexpr char imageId[] = "{12345678-1234-4234-8234-123456789abc}";

void require(bool condition, const std::string& message)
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
    snapshot.components[component] = { { "id", component }, { "name", "helmet" }, { "color", "#ff3060c0" },
        { "linkDataType", "partId" }, { "linkData", part }, { "combineMode", "Normal" } };
    snapshot.rootComponent["children"] = component;
    return snapshot;
}

std::vector<uint8_t> archive(const dust3d::Snapshot& snapshot, const std::string& asset = {}, const std::string& folds = {})
{
    std::string xml;
    dust3d::saveSnapshotToXmlString(snapshot, xml);
    if (!folds.empty()) {
        // The snapshot writer leaves generated fold records out of saved documents.
        const auto attribute = xml.find("<component ");
        require(attribute != std::string::npos, "Could not locate the fixture component");
        xml.insert(attribute + sizeof("<component") - 1, " __wrapFolds=\"" + folds + "\"");
    }
    dust3d::Ds3FileWriter writer;
    require(writer.add("model.xml", "model", xml.data(), xml.size()), "Could not prepare model XML");
    const char opaque = 'x';
    if (!asset.empty())
        require(writer.add(asset, "asset", &opaque, 1), "Could not prepare archived asset");
    std::vector<uint8_t> bytes;
    writer.save(bytes);
    return bytes;
}

Dust3DTexturedGlbExportOptions options()
{
    Dust3DTexturedGlbExportOptions result {};
    result.struct_size = sizeof(result);
    result.bake.struct_size = sizeof(result.bake);
    result.bake.atlas_texture_size = result.bake.color_size = result.bake.normal_size = result.bake.material_size = 64;
    return result;
}

Export load(const std::vector<uint8_t>& bytes, const Dust3DTexturedGlbExportOptions& settings, Dust3DError& error)
{
    return Export(dust3d_glb_export_load_textured(bytes.data(), bytes.size(), &settings, &error), dust3d_glb_export_destroy);
}

uint32_t word(const uint8_t* bytes)
{
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}

struct Parsed {
    nlohmann::json json;
    std::vector<uint8_t> binary;

    explicit Parsed(const Dust3DGlbExport* output)
    {
        const auto* bytes = dust3d_glb_export_bytes(output);
        const auto count = dust3d_glb_export_byte_count(output);
        require(bytes && count >= 28 && word(bytes) == 0x46546c67 && word(bytes + 8) == count, "Invalid GLB header");
        const size_t length = word(bytes + 12);
        json = nlohmann::json::parse(bytes + 20, bytes + 20 + length);
        binary.assign(bytes + 28 + length, bytes + count);
        require(json.at("buffers").at(0).at("byteLength").get<size_t>() <= binary.size(), "Buffer exceeds the BIN chunk");
    }
    const nlohmann::json& material() const { return json.at("materials").at(0); }
    const nlohmann::json& attributes() const { return json.at("meshes").at(0).at("primitives").at(0).at("attributes"); }
    std::vector<uint8_t> view(size_t index) const
    {
        const auto& record = json.at("bufferViews").at(index);
        const auto offset = record.value("byteOffset", size_t { 0 });
        const auto length = record.at("byteLength").get<size_t>();
        require(offset % 4 == 0 && offset <= binary.size() && length <= binary.size() - offset, "Buffer view leaves the BIN chunk");
        return { binary.begin() + offset, binary.begin() + offset + length };
    }
    std::vector<uint8_t> image(const nlohmann::json& reference) const
    {
        const auto& texture = json.at("textures").at(reference.at("index").get<size_t>());
        require(texture.at("sampler") == 0, "Texture lost its sampler");
        const auto& source = json.at("images").at(texture.at("source").get<size_t>());
        require(source.at("mimeType") == "image/png", "Texture must declare PNG");
        return view(source.at("bufferView").get<size_t>());
    }
};

dust3d::TextureImage bakedMap(const Dust3DBakedMesh* baked, uint32_t map)
{
    const auto view = dust3d_baked_mesh_texture(baked, map);
    require(view.pixels && view.width, "Reference bake has no requested map");
    return { view.width, view.height, { view.pixels, view.pixels + view.width * view.height * 4 } };
}

Baked bake(const std::vector<uint8_t>& bytes, const Dust3DTexturedGlbExportOptions& settings)
{
    Dust3DError error {};
    Baked result(dust3d_baked_mesh_load(bytes.data(), bytes.size(), &settings.bake, &error), dust3d_baked_mesh_destroy);
    require(bool(result), std::string("Reference bake failed: ") + error.message);
    return result;
}

void everyBakedMapReachesTheFile()
{
    auto snapshot = makeSnapshot();
    snapshot.parts[part]["metallic"] = "0.75";
    snapshot.parts[part]["roughness"] = "0.25";
    snapshot.parts[part]["emissive"] = "0.5";
    snapshot.components[component]["wrap"] = "true";
    snapshot.components[component]["wrapPattern"] = "Spots";
    snapshot.components[component]["wrapWrinkles"] = "0.5";
    dust3d::ClothFolds::Fold fold;
    fold.points = { { -.2, -.1, .2 }, { -.2, .1, .2 } };
    fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
    fold.width = .2;
    fold.depth = .04;
    const auto bytes = archive(snapshot, {}, dust3d::ClothFolds::serialize({ fold }));
    const auto settings = options();
    Dust3DError error {};
    const auto exported = load(bytes, settings, error);
    require(bool(exported), std::string("Textured export failed: ") + error.message);
    require(std::strcmp(dust3d_glb_export_warning(exported.get()), "") == 0, "Textured export must drop the untextured preview notice");
    const Parsed file(exported.get());
    const auto baked = bake(bytes, settings);

    const auto& surface = file.material().at("pbrMetallicRoughness");
    require(file.image(surface.at("baseColorTexture")) == dust3d::native::encodePng(bakedMap(baked.get(), DUST3D_TEXTURE_COLOR)),
        "Color texture differs from the baked atlas");
    require(file.image(file.material().at("normalTexture")) == dust3d::native::encodePng(bakedMap(baked.get(), DUST3D_TEXTURE_NORMAL)),
        "Normal texture differs from the baked atlas");
    require(file.image(file.material().at("emissiveTexture")) == dust3d::native::encodePng(bakedMap(baked.get(), DUST3D_TEXTURE_EMISSIVE)),
        "Emissive texture differs from the baked atlas");
    require(file.material().at("emissiveFactor") == nlohmann::json::array({ 1, 1, 1 }), "A zero emissive factor would hide the glow");
    auto packed = bakedMap(baked.get(), DUST3D_TEXTURE_ROUGHNESS);
    const auto metallic = bakedMap(baked.get(), DUST3D_TEXTURE_METALLIC);
    for (size_t offset = 0; offset < packed.pixels.size(); offset += 4) {
        packed.pixels[offset] = 255;
        packed.pixels[offset + 2] = metallic.pixels[offset];
        packed.pixels[offset + 3] = 255;
    }
    require(file.image(surface.at("metallicRoughnessTexture")) == dust3d::native::encodePng(packed),
        "glTF reads roughness from green and metallic from blue");
    require(surface.at("metallicFactor") == 1 && surface.at("roughnessFactor") == 1, "Material maps must not be scaled");
    require(!file.material().count("alphaMode"), "An opaque model must not blend");
}

void atlasUvsReplaceVertexColors()
{
    const auto bytes = archive(makeSnapshot());
    const auto settings = options();
    Dust3DError error {};
    const auto exported = load(bytes, settings, error);
    require(bool(exported), std::string("Plain colored export failed: ") + error.message);
    const Parsed file(exported.get());
    require(!file.attributes().count("COLOR_0"), "Vertex colors would darken the baked atlas");
    require(file.attributes().count("_PART") && file.attributes().count("NORMAL"), "Corner attributes are missing");
    require(file.json.at("meshes").at(0).at("extras").at("dust3dParts").at(0).at("name") == "helmet", "Component name changed");
    const auto& material = file.material();
    require(!material.count("normalTexture") && !material.count("emissiveTexture")
            && !material.at("pbrMetallicRoughness").count("metallicRoughnessTexture")
            && material.at("pbrMetallicRoughness").at("metallicFactor") == 0,
        "Absent maps must not be written");

    const auto baked = bake(bytes, settings);
    const auto* uvs = dust3d_baked_mesh_uvs(baked.get());
    const auto* triangles = dust3d_uv_mesh_triangles(uvs);
    const auto count = dust3d_uv_mesh_triangle_count(uvs);
    const auto& accessor = file.json.at("accessors").at(file.attributes().at("TEXCOORD_0").get<size_t>());
    const auto stored = file.view(accessor.at("bufferView").get<size_t>());
    require(count && accessor.at("count") == count * 3 && stored.size() == count * 24, "Every corner needs a UV");
    for (size_t corner = 0; corner < count * 3; ++corner) {
        for (size_t axis = 0; axis < 2; ++axis) {
            float value = 0;
            std::memcpy(&value, stored.data() + (corner * 2 + axis) * 4, 4);
            require(value == static_cast<float>(triangles[corner / 3].uv[corner % 3][axis]), "Exported UV differs from the atlas");
        }
    }
    const auto reimported = dust3d::native::readGlb(dust3d_glb_export_bytes(exported.get()), dust3d_glb_export_byte_count(exported.get()));
    require(reimported.image && reimported.model.faces.size() == count, "The reader must recover the textured model");
}

void translucentColorsBlend()
{
    auto snapshot = makeSnapshot();
    snapshot.components[component]["color"] = "#803060c0";
    Dust3DError error {};
    const auto exported = load(archive(snapshot), options(), error);
    require(bool(exported), std::string("Translucent export failed: ") + error.message);
    require(Parsed(exported.get()).material().at("alphaMode") == "BLEND", "A translucent color must stay translucent");
}

void colorImagesAndHollowPartsExport()
{
    auto snapshot = makeSnapshot();
    snapshot.components[component]["colorImageId"] = imageId;
    snapshot.parts[part]["hollowThickness"] = "0.5";
    // These only affect rigged output, so they cannot block a model without a rig.
    snapshot.components[component]["wrapBindTo"] = component;
    snapshot.canvas["headHasEyelids"] = "true";
    const auto bytes = archive(snapshot, std::string("images/") + imageId + ".png");
    const uint8_t pixel[] { 200, 10, 20, 255 };
    Dust3DBakeImage image {};
    std::memcpy(image.image_id, imageId, sizeof(imageId));
    image.width = image.height = 1;
    image.row_stride = image.byte_count = sizeof(pixel);
    image.pixels = pixel;
    auto settings = options();
    Dust3DError error {};
    require(!load(bytes, settings, error) && error.status != DUST3D_STATUS_OK && *error.message,
        "A missing color image must fail with its cause");
    settings.bake.images = &image;
    settings.bake.image_count = 1;
    const auto exported = load(bytes, settings, error);
    require(bool(exported), std::string("Image export failed: ") + error.message);
    const auto baked = bake(bytes, settings);
    require(Parsed(exported.get()).image(Parsed(exported.get()).material().at("pbrMetallicRoughness").at("baseColorTexture"))
            == dust3d::native::encodePng(bakedMap(baked.get(), DUST3D_TEXTURE_COLOR)),
        "Image color did not reach the atlas");
    const size_t outOfRange = 1;
    settings.premultiplied_indices = &outOfRange;
    settings.premultiplied_count = 1;
    require(!load(bytes, settings, error) && error.status == DUST3D_STATUS_INVALID_DOCUMENT, "Invalid premultiplied index accepted");
}

void unsupportedInputAndLimitsReject()
{
    const auto bytes = archive(makeSnapshot());
    Dust3DError error {};
    const auto rejects = [&](const std::vector<uint8_t>& source, const Dust3DTexturedGlbExportOptions& settings, Dust3DStatus status, const char* cause) {
        require(!load(source, settings, error) && error.status == status && *error.message, cause);
    };
    auto rigged = makeSnapshot();
    rigged.canvas["rigType"] = "Biped";
    rejects(archive(rigged), options(), DUST3D_STATUS_UNSUPPORTED_ASSET, "A rig must not be dropped silently");
    rejects(archive(makeSnapshot(), "models/synthetic.glb"), options(), DUST3D_STATUS_UNSUPPORTED_ASSET, "An imported model must not be dropped silently");
    auto settings = options();
    settings.maximum_png_payload_bytes = 57;
    rejects(bytes, settings, DUST3D_STATUS_LIMIT_EXCEEDED, "PNG quota ignored");
    settings = options();
    settings.maximum_output_payload_bytes = 1024;
    rejects(bytes, settings, DUST3D_STATUS_LIMIT_EXCEEDED, "Output quota ignored");
    settings = options();
    settings.struct_size = 1;
    rejects(bytes, settings, DUST3D_STATUS_INVALID_DOCUMENT, "Options size ignored");
    const std::unique_ptr<Dust3DCancellationToken, decltype(&dust3d_cancellation_token_destroy)> token(
        dust3d_cancellation_token_create(&error), dust3d_cancellation_token_destroy);
    settings = options();
    settings.bake.cancellation = token.get();
    rejects(bytes, settings, DUST3D_STATUS_INVALID_DOCUMENT, "Mismatched cancellation tokens accepted");
    dust3d_cancellation_token_cancel(token.get());
    settings.cancellation = token.get();
    rejects(bytes, settings, DUST3D_STATUS_CANCELLED, "Cancellation ignored");

    // The output quota includes every byte the owner retains.
    settings = options();
    const auto exact = load(bytes, settings, error);
    require(bool(exact), "Default quotas must accept the fixture");
    settings.maximum_output_payload_bytes = dust3d_glb_export_payload_bytes(exact.get());
    require(bool(load(bytes, settings, error)), "The exact output quota must be enough");
    --settings.maximum_output_payload_bytes;
    rejects(bytes, settings, DUST3D_STATUS_LIMIT_EXCEEDED, "A short output quota was accepted");
}

void sliversKeepTheirTextureRow()
{
    dust3d::Object object;
    object.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
    object.triangles = { { 0, 1, 2 }, { 0, 0, 1 } };
    object.setTriangleVertexNormals({ { { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 } }, { {}, {}, {} } });
    dust3d::native::GlbTextures textures;
    textures.triangleUvs.resize(2);
    textures.color = { 1, 2, 3, 4, 5 };
    const auto bytes = dust3d::native::encodeGlbGeometry(object, 65536, nullptr, nullptr, &textures);
    const auto json = nlohmann::json::parse(bytes.begin() + 20, bytes.begin() + 20 + word(bytes.data() + 12));
    require(json.at("accessors").at(0).at("count") == 6, "A collapsed triangle must not fail or misalign a textured export");
    try {
        (void)dust3d::native::encodeGlbGeometry(object, 512, nullptr, nullptr, &textures);
    } catch (const std::length_error&) {
        return;
    }
    throw std::runtime_error("Texture bytes ignored the output quota");
}

void unpackedSliversBorrowANeighborTexel()
{
    dust3d::Object object;
    object.vertices.resize(7);
    object.triangles = { { 0, 1, 2 }, { 2, 3, 4 }, { 4, 5, 6 } };
    dust3d::UvAtlas atlas;
    atlas.triangleUvs = { { { { 0, 0 }, { .3, 0 }, { 0, .3 } } }, {}, {} };
    atlas.triangleUvKnown = { 1, 0, 0 };
    const auto uvs = dust3d::native::completeAtlasUvs(object, atlas, nullptr);
    require(uvs[0][1].x() == .3, "Packed UVs must not change");
    for (size_t face = 1; face < 3; ++face) {
        for (const auto& uv : uvs[face])
            require(std::abs(uv.x() - .1) < 1e-12 && std::abs(uv.y() - .1) < 1e-12, "A sliver must use one texel inside a packed triangle");
    }
    atlas.triangleUvKnown = { 0, 0, 0 };
    try {
        (void)dust3d::native::completeAtlasUvs(object, atlas, nullptr);
    } catch (const dust3d::native::DocumentError&) {
        return;
    }
    throw std::runtime_error("A model without any packed UV was accepted");
}
}

int main()
{
    const std::pair<const char*, void (*)()> tests[] {
        { "every baked map reaches the file", everyBakedMapReachesTheFile },
        { "atlas UVs replace vertex colors", atlasUvsReplaceVertexColors },
        { "translucent colors blend", translucentColorsBlend },
        { "color images and hollow parts export", colorImagesAndHollowPartsExport },
        { "unsupported input and limits reject", unsupportedInputAndLimitsReject },
        { "unpacked slivers borrow a neighbor texel", unpackedSliversBorrowANeighborTexel },
        { "slivers keep their texture row", sliversKeepTheirTextureRow },
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& error) {
            std::cerr << name << ": " << error.what() << '\n';
            ++failures;
        }
    }
    return failures ? 1 : 0;
}
