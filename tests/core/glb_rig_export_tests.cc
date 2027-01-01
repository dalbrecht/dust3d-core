// SPDX-License-Identifier: MIT
#include <cstring>
#include <iostream>
#include <native/Engine/GlbGeometry.h>
#include <stdexcept>

using namespace dust3d;
using namespace dust3d::native;

namespace {
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

template <typename Failure, typename Operation>
void rejects(Operation operation, const char* message)
{
    try {
        operation();
    } catch (const Failure&) {
        return;
    }
    throw std::runtime_error(message);
}

/// Column-major turn around one axis followed by a translation.
Matrix4x4 rigid(size_t axis, double degrees, const Vector3& offset)
{
    Matrix4x4 result;
    auto* values = result.data();
    std::fill_n(values, 16, 0.0);
    const double radians = degrees * std::acos(-1.0) / 180;
    const size_t next = (axis + 1) % 3;
    const size_t last = (axis + 2) % 3;
    values[axis * 5] = values[15] = 1;
    values[next * 5] = values[last * 5] = std::cos(radians);
    values[next * 4 + last] = std::sin(radians);
    values[last * 4 + next] = -std::sin(radians);
    for (size_t row = 0; row < 3; ++row)
        values[12 + row] = offset[row];
    return result;
}

Matrix4x4 product(Matrix4x4 left, const Matrix4x4& right)
{
    left *= right;
    return left;
}

/// "Tip" comes before its parent, because joint order is the rig's own order.
struct Fixture {
    RigStructure structure;
    std::vector<RigRestTransforms> rest;
    std::vector<RigAnimationClip> clips;
    Object object;
    GlbTextures textures;

    Fixture()
    {
        structure.type = "Fish";
        structure.bones.resize(3);
        structure.bones[0].name = "Tip";
        structure.bones[0].parent = "Body";
        structure.bones[1].name = "Root";
        structure.bones[2].name = "Body";
        structure.bones[2].parent = "Root";
        for (const auto& world : { rigid(0, 90, { 0, 3, 0 }), rigid(1, 0, { 0, 1, 0 }), rigid(2, 30, { 0, 2, 0 }) }) {
            RigRestTransforms transforms;
            std::copy_n(world.constData(), 16, transforms.world.begin());
            const auto inverse = world.inverted();
            std::copy_n(inverse.constData(), 16, transforms.inverseBind.begin());
            rest.push_back(transforms);
        }
        RigAnimationClip clip;
        clip.name = "Turn";
        clip.animationType = "FishIdle";
        clip.durationSeconds = 1;
        clip.loop = true;
        clip.entryPose = clip.exitPose = "idle";
        clip.events = { { "step", .25f, "Tip" }, { "splash", .5f, "" } };
        clip.movementSpeed = 2;
        clip.movementDirectionZ = 1;
        for (size_t frame = 0; frame < 5; ++frame) {
            BoneAnimationFrame key;
            key.time = static_cast<float>(frame) * .25f;
            // A full turn passes through 180 degrees around each axis.
            const double degrees = static_cast<double>(frame) * 90;
            key.boneWorldTransforms["Root"] = rigid(1, degrees, { 0, 1, double(frame) });
            key.boneWorldTransforms["Body"] = rigid(0, degrees, { 0, 2, double(frame) });
            key.boneWorldTransforms["Tip"] = rigid(2, degrees, { 0, 3, double(frame) });
            clip.frames.push_back(key);
        }
        clips.push_back(clip);
        object.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
        object.triangles = { { 0, 1, 2 } };
        object.setTriangleVertexNormals({ { { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 } } });
        object.vertexBone1 = { { "Tip", .75f }, { "Body", 1 }, {} };
        object.vertexBone2 = { { "Root", .25f }, {}, {} };
        textures.triangleUvs.resize(1);
        textures.color = { 1, 2, 3, 4 };
    }
    GlbRig rig() const { return { structure, rest, clips }; }
    std::vector<uint8_t> encode(size_t limit = 1024 * 1024) const
    {
        const auto borrowed = rig();
        return encodeGlbGeometry(object, limit, nullptr, nullptr, &textures, &borrowed);
    }
};

uint32_t word(const uint8_t* bytes)
{
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}

struct Parsed {
    nlohmann::json json;
    std::vector<uint8_t> binary;

    explicit Parsed(const std::vector<uint8_t>& bytes)
    {
        const size_t length = word(bytes.data() + 12);
        json = nlohmann::json::parse(bytes.begin() + 20, bytes.begin() + 20 + length);
        binary.assign(bytes.begin() + 28 + length, bytes.end());
    }
    const uint8_t* start(const nlohmann::json& accessor) const
    {
        const auto& view = json.at("bufferViews").at(accessor.at("bufferView").get<size_t>());
        const auto offset = accessor.value("byteOffset", size_t { 0 });
        require(offset < view.at("byteLength").get<size_t>(), "An accessor starts outside its view");
        return binary.data() + view.value("byteOffset", size_t { 0 }) + offset;
    }
    std::vector<float> floats(size_t index, const char* type, size_t width) const
    {
        const auto& accessor = json.at("accessors").at(index);
        require(accessor.at("type") == type && accessor.at("componentType") == 5126, "Accessor has the wrong type");
        std::vector<float> result(accessor.at("count").get<size_t>() * width);
        const auto* bytes = start(accessor);
        require(bytes + result.size() * 4 <= binary.data() + binary.size(), "Accessor leaves the BIN chunk");
        for (size_t value = 0; value < result.size(); ++value) {
            const auto bits = word(bytes + value * 4);
            std::memcpy(&result[value], &bits, 4);
        }
        return result;
    }
};

Matrix4x4 compose(const float* translation, const float* q)
{
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    Matrix4x4 result;
    const double values[16] { 1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y), 0,
        2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x), 0,
        2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y), 0,
        translation[0], translation[1], translation[2], 1 };
    std::copy_n(values, 16, result.data());
    return result;
}

void requireClose(const Matrix4x4& actual, const double* expected, const char* message)
{
    for (size_t index = 0; index < 16; ++index)
        require(std::abs(actual.constData()[index] - expected[index]) < 1e-5, message);
}

/// Rebuild world transforms from a file's local transforms, as a glTF player does.
std::vector<Matrix4x4> worlds(const nlohmann::json& nodes, const std::vector<Matrix4x4>& local)
{
    std::vector<Matrix4x4> result(local.size());
    std::vector<std::pair<size_t, Matrix4x4>> pending;
    for (const auto& child : nodes.at(1).at("children"))
        pending.push_back({ child.get<size_t>(), Matrix4x4() });
    size_t visited = 0;
    while (!pending.empty()) {
        const auto [node, parent] = pending.back();
        pending.pop_back();
        ++visited;
        result.at(node - 2) = product(parent, local.at(node - 2));
        for (const auto& child : nodes.at(node).value("children", nlohmann::json::array()))
            pending.push_back({ child.get<size_t>(), result.at(node - 2) });
    }
    require(visited == local.size(), "A joint is missing from the hierarchy");
    return result;
}

void restPoseMatchesTheBindPose()
{
    const Fixture fixture;
    const Parsed file(fixture.encode());
    const auto& nodes = file.json.at("nodes");
    require(file.json.at("scenes").at(0).at("nodes") == nlohmann::json({ 0, 1 }), "Scene must hold the mesh and the armature");
    require(nodes.at(0).at("mesh") == 0 && nodes.at(0).at("skin") == 0 && nodes.at(2).at("name") == "Tip", "Mesh or joint order changed");
    const auto& skin = file.json.at("skins").at(0);
    require(skin.at("joints") == nlohmann::json({ 2, 3, 4 }), "Skin joints changed order");
    std::vector<Matrix4x4> local;
    for (size_t joint = 0; joint < 3; ++joint) {
        const auto translation = nodes.at(joint + 2).at("translation").get<std::array<float, 3>>();
        const auto rotation = nodes.at(joint + 2).at("rotation").get<std::array<float, 4>>();
        local.push_back(compose(translation.data(), rotation.data()));
    }
    const auto bind = file.floats(skin.at("inverseBindMatrices"), "MAT4", 16);
    const auto world = worlds(nodes, local);
    for (size_t joint = 0; joint < 3; ++joint) {
        requireClose(world[joint], fixture.rest[joint].world.data(), "Rest pose changed");
        Matrix4x4 inverseBind;
        std::copy_n(bind.begin() + joint * 16, 16, inverseBind.data());
        requireClose(product(world[joint], inverseBind), Matrix4x4().constData(), "Bind pose would deform the mesh");
    }
}

void everyKeyKeepsItsPose()
{
    const Fixture fixture;
    const Parsed file(fixture.encode());
    const auto& animation = file.json.at("animations").at(0);
    const auto& channels = animation.at("channels");
    const auto& samplers = animation.at("samplers");
    require(file.json.at("animations").size() == 1 && animation.at("name") == "Turn" && channels.size() == 6, "Clip channels are incomplete");
    const auto times = file.floats(samplers.at(0).at("input"), "SCALAR", 1);
    require(times == std::vector<float>({ 0, .25f, .5f, .75f, 1 }), "Key times changed");
    std::array<std::array<std::vector<float>, 2>, 3> values;
    for (const auto& channel : channels) {
        const auto& sampler = samplers.at(channel.at("sampler").get<size_t>());
        const auto joint = channel.at("target").at("node").get<size_t>() - 2;
        const bool rotates = channel.at("target").at("path") == "rotation";
        values.at(joint)[rotates] = file.floats(sampler.at("output"), rotates ? "VEC4" : "VEC3", rotates ? 4 : 3);
    }
    for (size_t frame = 0; frame < times.size(); ++frame) {
        std::vector<Matrix4x4> local;
        for (const auto& joint : values) {
            local.push_back(compose(joint[0].data() + frame * 3, joint[1].data() + frame * 4));
            if (!frame)
                continue;
            float dot = 0;
            for (size_t axis = 0; axis < 4; ++axis)
                dot += joint[1][frame * 4 + axis] * joint[1][frame * 4 - 4 + axis];
            require(dot >= 0, "Neighboring keys would rotate the long way around");
        }
        const auto world = worlds(file.json.at("nodes"), local);
        for (size_t joint = 0; joint < 3; ++joint)
            requireClose(world[joint], fixture.clips[0].frames[frame].boneWorldTransforms.at(fixture.structure.bones[joint].name).constData(), "Key pose changed");
    }
    const auto& clip = animation.at("extras").at("dust3dClip");
    require(clip.at("rigType") == "Fish" && clip.at("loop") == true && clip.at("keyFrameCount") == 5 && clip.at("movementSpeed") == 2
            && clip.at("movementDirection") == nlohmann::json({ 0, 0, 1 }),
        "Clip metadata changed");
    require(clip.at("events").at(0).at("bone") == "Tip" && !clip.at("events").at(1).count("bone"), "Clip events changed");
}

void everyVertexFollowsAJoint()
{
    const Fixture fixture;
    const Parsed file(fixture.encode());
    const auto& attributes = file.json.at("meshes").at(0).at("primitives").at(0).at("attributes");
    const auto weights = file.floats(attributes.at("WEIGHTS_0"), "VEC4", 4);
    const auto& accessor = file.json.at("accessors").at(attributes.at("JOINTS_0").get<size_t>());
    require(accessor.at("componentType") == 5123 && accessor.at("count") == 3, "Joint indices must be 16-bit");
    const auto* joints = file.start(accessor);
    const auto joint = [&](size_t vertex, size_t slot) { return joints[(vertex * 4 + slot) * 2] | (joints[(vertex * 4 + slot) * 2 + 1] << 8); };
    require(joint(0, 0) == 0 && joint(0, 1) == 1 && weights[0] == .75f && weights[1] == .25f, "Blended weights changed");
    require(joint(1, 0) == 2 && weights[4] == 1, "Single weight changed");
    require(joint(2, 0) == 1 && weights[8] == 1, "An unbound vertex must follow the root joint");
}

void rigWithoutClipsHasNoAnimations()
{
    Fixture fixture;
    fixture.clips.clear();
    const Parsed file(fixture.encode());
    require(file.json.count("skins") && !file.json.count("animations"), "An empty animation list is invalid glTF");
}

void invalidRigsAreRejected()
{
    const Fixture valid;
    const auto size = valid.encode().size();
    require(valid.encode(size).size() == size, "An exact output quota was refused");
    rejects<std::length_error>([&] { (void)valid.encode(size - 4); }, "Animation ignored the output quota");
    auto fixture = valid;
    fixture.rest.pop_back();
    rejects<std::invalid_argument>([&] { (void)fixture.encode(); }, "Missing rest transform accepted");
    fixture = valid;
    fixture.clips[0].frames[2].time = .25f;
    rejects<std::invalid_argument>([&] { (void)fixture.encode(); }, "Repeated key time accepted");
    fixture = valid;
    fixture.clips[0].frames.clear();
    rejects<std::invalid_argument>([&] { (void)fixture.encode(); }, "Clip without keys accepted");
    fixture = valid;
    fixture.clips[0].frames[1].boneWorldTransforms.erase("Body");
    rejects<std::out_of_range>([&] { (void)fixture.encode(); }, "Missing joint pose accepted");
    fixture = valid;
    fixture.object.vertexBone1[1].first = "Fin";
    rejects<std::invalid_argument>([&] { (void)fixture.encode(); }, "Unknown joint accepted");
    rejects<std::invalid_argument>([&] { (void)encodeGlbGeometry(valid.object, 65536, nullptr, nullptr, &valid.textures); }, "Bound geometry lost its rig silently");
}
}

int main()
{
    const std::pair<const char*, void (*)()> tests[] {
        { "rest pose matches the bind pose", restPoseMatchesTheBindPose },
        { "every key keeps its pose", everyKeyKeepsItsPose },
        { "every vertex follows a joint", everyVertexFollowsAJoint },
        { "a rig without clips has no animations", rigWithoutClipsHasNoAnimations },
        { "invalid rigs are rejected", invalidRigsAreRejected },
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& cause) {
            std::cerr << name << ": " << cause.what() << '\n';
            ++failures;
        }
    }
    return failures ? 1 : 0;
}
