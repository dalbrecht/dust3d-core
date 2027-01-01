// SPDX-License-Identifier: MIT
// A rigged document that also holds an imported model must export both.
#include "ExperimentalAnimatedGlb.h"
#include "ExperimentalFishIdle.h"
#include "fish_idle_pcm_fixture.h"
#include <algorithm>
#include <cstring>
#include <dust3d/base/ds3_file.h>
#include <dust3d/base/snapshot_xml.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <json/json.hpp>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<uint8_t>;
using Glb = std::unique_ptr<Dust3DExperimentalAnimatedGlb, decltype(&dust3d_experimental_animated_glb_destroy)>;
using Fbx = std::unique_ptr<Dust3DExperimentalFishIdleFbx, decltype(&dust3d_experimental_fish_idle_fbx_destroy)>;
const std::string modelId = "{00000300-0000-4000-8000-000000000300}";
const std::string assetName = "models/" + modelId + ".glb";

void require(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void readSnapshot(const uint8_t* bytes, size_t size, dust3d::Snapshot& snapshot, Bytes* model)
{
    dust3d::Ds3FileReader reader(bytes, size);
    Bytes xml;
    reader.loadItem("model.xml", &xml);
    if (model)
        reader.loadItem(assetName, model);
    require(!xml.empty() && (!model || !model->empty()), "Could not read a fixture archive");
    xml.push_back(0);
    dust3d::loadSnapshotFromXmlString(&snapshot, reinterpret_cast<char*>(xml.data()));
}

/// The rigged fish with the textured fixture model as a second component.
Bytes makeArchive(const std::string& importedPath)
{
    std::ifstream file(importedPath, std::ios::binary);
    require(bool(file), "Missing fixture " + importedPath);
    const Bytes imported { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    dust3d::Snapshot fish, surface;
    Bytes model;
    readSnapshot(fishArchive, std::size(fishArchive), fish, nullptr);
    readSnapshot(imported.data(), imported.size(), surface, &model);
    fish.nodes.insert(surface.nodes.begin(), surface.nodes.end());
    fish.edges.insert(surface.edges.begin(), surface.edges.end());
    fish.parts.insert(surface.parts.begin(), surface.parts.end());
    fish.components.insert(surface.components.begin(), surface.components.end());
    fish.rootComponent["children"] += "," + surface.rootComponent["children"];
    for (auto& component : fish.components)
        component.second["combineMode"] = "Uncombined";
    std::string xml;
    dust3d::saveSnapshotToXmlString(fish, xml);
    dust3d::Ds3FileWriter writer;
    require(writer.add("model.xml", "model", xml.data(), xml.size()) && writer.add(assetName, "asset", model.data(), model.size()),
        "Could not write the combined document");
    Bytes bytes;
    writer.save(bytes);
    return bytes;
}

uint32_t word(const uint8_t* bytes)
{
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}

struct Parsed {
    nlohmann::json json;
    Bytes binary;

    explicit Parsed(const Dust3DExperimentalAnimatedGlb* output)
    {
        const auto* bytes = dust3d_experimental_animated_glb_bytes(output);
        const size_t length = word(bytes + 12);
        json = nlohmann::json::parse(bytes + 20, bytes + 20 + length);
        binary.assign(bytes + 28 + length, bytes + dust3d_experimental_animated_glb_size(output));
    }
    Bytes view(size_t index) const
    {
        const auto& record = json.at("bufferViews").at(index);
        const auto offset = record.value("byteOffset", size_t { 0 });
        return { binary.begin() + offset, binary.begin() + offset + record.at("byteLength").get<size_t>() };
    }
    Bytes accessor(size_t index) const { return view(json.at("accessors").at(index).at("bufferView").get<size_t>()); }
};

struct Exporter {
    Bytes archive;
    Bytes pixels { 128, 128, 128, 128 };
    Dust3DModelBakeImage image {};
    Dust3DSourceBakeOptions bake {};
    Dust3DGeneratedRigOptions config = dust3d_generated_rig_default_options();
    Dust3DExperimentalFishIdleFbxClipID clip { fishAnimationId, std::size(fishAnimationId) - 1 };
    Dust3DError error {};

    explicit Exporter(Bytes bytes)
        : archive(std::move(bytes))
    {
        image = { modelId.data(), modelId.size(), { 1, 1, 4, pixels.size(), pixels.data() } };
        bake.struct_size = sizeof(bake);
        bake.legacy.struct_size = sizeof(bake.legacy);
        bake.legacy.atlas_texture_size = bake.legacy.color_size = bake.legacy.material_size = bake.legacy.normal_size = 256;
        bake.model_images = &image;
        bake.model_image_count = 1;
    }
    Exporter(const Exporter&) = delete;
    Exporter& operator=(const Exporter&) = delete;

    Glb glb(size_t clips = 1, size_t png = 0, size_t bytes = 0)
    {
        return Glb(dust3d_experimental_animated_glb_create_with_models(archive.data(), archive.size(), fishBones, std::size(fishBones),
                       clips ? &clip : nullptr, clips, &config, &bake, png, bytes, &error),
            dust3d_experimental_animated_glb_destroy);
    }
    Fbx fbx(size_t bytes = 64 * 1024 * 1024)
    {
        return Fbx(dust3d_experimental_fish_idle_fbx_create_with_models(archive.data(), archive.size(), fishBones, std::size(fishBones),
                       &clip, 1, &config, &bake, bytes, &error),
            dust3d_experimental_fish_idle_fbx_destroy);
    }
    void rejects(const std::string& message, Dust3DStatus status, size_t glbBytes = 0, size_t fbxBytes = 64 * 1024 * 1024)
    {
        require(!glb(1, 0, glbBytes) && error.status == status && error.message[0], "GLB: " + message + " got " + std::to_string(error.status) + " " + error.message);
        require(!fbx(fbxBytes) && error.status == status && error.message[0], "FBX: " + message + " got " + std::to_string(error.status) + " " + error.message);
    }
};

void glbKeepsRigAndModelSurface(Exporter& exporter)
{
    const auto output = exporter.glb();
    require(bool(output), std::string("Rigged GLB with a model failed: ") + exporter.error.message);
    const Parsed file(output.get());
    const auto& skin = file.json.at("skins").at(0);
    require(skin.at("joints").size() == std::size(fishBones) && file.json.at("animations").size() == 1, "The rig and its clip must survive");
    const auto& primitives = file.json.at("meshes").at(0).at("primitives");
    require(primitives.size() == 2 && file.json.at("materials").size() == 2, "The fish and the masked model need separate materials");
    bool isModelFound = false;
    for (const auto& primitive : primitives) {
        const auto& attributes = primitive.at("attributes");
        for (const auto* name : { "POSITION", "NORMAL", "TEXCOORD_0", "JOINTS_0", "WEIGHTS_0" })
            require(attributes.count(name) == 1, std::string("Missing ") + name);
        const auto& material = file.json.at("materials").at(primitive.at("material").get<size_t>());
        require(material.at("pbrMetallicRoughness").count("baseColorTexture") == 1, "Each material reads the atlas");
        if (material.value("alphaMode", std::string("OPAQUE")) != "MASK")
            continue;
        isModelFound = true;
        const auto indices = file.accessor(primitive.at("indices").get<size_t>());
        const auto weights = file.accessor(attributes.at("WEIGHTS_0").get<size_t>());
        require(indices.size() == 4 * 3 * 4, "The model must keep its four triangles");
        for (size_t offset = 0; offset < indices.size(); offset += 4) {
            float total = 0;
            for (size_t slot = 0; slot < 4; ++slot) {
                float weight = 0;
                std::memcpy(&weight, weights.data() + (word(indices.data() + offset) * 4 + slot) * 4, 4);
                total += weight;
            }
            require(total > .99f && total < 1.01f, "Every model corner must follow the skeleton");
        }
    }
    require(isModelFound, "The model must keep its masked surface");
    require(file.json.at("samplers").at(0).at("minFilter") == 9729, "Mipmaps would blend the packed source triangles");

    const auto rest = exporter.glb(0);
    require(bool(rest) && !Parsed(rest.get()).json.count("animations"), "No clips means the rest pose");
}

void fbxEmbedsTheSameColorMap(Exporter& exporter)
{
    const auto glb = exporter.glb();
    const auto fbx = exporter.fbx();
    require(bool(glb), std::string("Reference GLB failed: ") + exporter.error.message);
    require(bool(fbx), std::string("Rigged FBX with a model failed: ") + exporter.error.message);
    const Parsed reference(glb.get());
    const auto& surface = reference.json.at("materials").at(0).at("pbrMetallicRoughness");
    const auto texture = surface.at("baseColorTexture").at("index").get<size_t>();
    const auto source = reference.json.at("textures").at(texture).at("source").get<size_t>();
    const auto png = reference.view(reference.json.at("images").at(source).at("bufferView").get<size_t>());
    const auto* bytes = dust3d_experimental_fish_idle_fbx_bytes(fbx.get());
    const auto* end = bytes + dust3d_experimental_fish_idle_fbx_size(fbx.get());
    require(std::search(bytes, end, png.begin(), png.end()) != end, "The FBX must embed the atlas that the GLB uses");
    const std::string curve = "AnimationCurveNode";
    require(std::search(bytes, end, curve.begin(), curve.end()) != end, "The FBX must keep its animation");
}

void failuresKeepTheirCause(Exporter& exporter)
{
    exporter.bake.model_image_count = 0;
    exporter.rejects("A textured model needs its decoded image", DUST3D_STATUS_UNSUPPORTED_ASSET);
    exporter.bake.model_image_count = 1;
    exporter.rejects("The file quota must hold", DUST3D_STATUS_LIMIT_EXCEEDED, 1024, 1024);
    exporter.bake.struct_size -= 1;
    exporter.rejects("Option sizes must match", DUST3D_STATUS_INVALID_DOCUMENT);
    exporter.bake.struct_size += 1;

    std::unique_ptr<Dust3DCancellationToken, decltype(&dust3d_cancellation_token_destroy)> token(
        dust3d_cancellation_token_create(&exporter.error), dust3d_cancellation_token_destroy);
    exporter.bake.legacy.cancellation = token.get();
    exporter.rejects("Cancellation tokens must agree", DUST3D_STATUS_INVALID_DOCUMENT);
    exporter.config.cancellation = token.get();
    dust3d_cancellation_token_cancel(token.get());
    exporter.rejects("Cancellation must stop the export", DUST3D_STATUS_CANCELLED);
    exporter.bake.legacy.cancellation = nullptr;
    exporter.config.cancellation = nullptr;

    // The procedural routes still refuse the model instead of dropping it.
    Dust3DBakeOptions procedural = exporter.bake.legacy;
    procedural.maximum_uv_payload_bytes = procedural.maximum_bake_payload_bytes = 16 * 1024 * 1024;
    const Glb glb(dust3d_experimental_animated_glb_create(exporter.archive.data(), exporter.archive.size(), fishBones, std::size(fishBones),
                      &exporter.clip, 1, &exporter.config, &procedural, nullptr, 0, 0, 0, &exporter.error),
        dust3d_experimental_animated_glb_destroy);
    require(!glb && exporter.error.status == DUST3D_STATUS_UNSUPPORTED_ASSET, "The procedural GLB must refuse an imported model");
}
}

int main(int argc, char** argv)
{
    try {
        require(argc == 2, "Expected the fixture directory");
        Exporter exporter(makeArchive(std::string(argv[1]) + "/ImportedSurface.ds3"));
        glbKeepsRigAndModelSurface(exporter);
        fbxEmbedsTheSameColorMap(exporter);
        failuresKeepTheirCause(exporter);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
