// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_GLB_RIG_H
#define DUST3D_NATIVE_GLB_RIG_H

#include "Cancellation.h"
#include "FinalRigGeneration.h"
#include "GlbSkinWeights.h"
#include <algorithm>
#include <cmath>
#include <dust3d/animation/animation_generator.h>
#include <json/json.hpp>

namespace dust3d::native {

/// Borrowed rig and clips of one grounded model. Rest transforms use the rig's joint order,
/// and the encoded Object must carry weights bound to the same joints.
struct GlbRig {
    const RigStructure& structure;
    const std::vector<RigRestTransforms>& rest;
    const std::vector<RigAnimationClip>& clips;
};

/// The skinned mesh is node 0 and the armature is node 1, so the first joint is node 2.
inline constexpr size_t glbFirstJointNode = 2;

struct GlbJointPose {
    std::array<double, 3> translation {};
    std::array<double, 4> rotation { 0, 0, 0, 1 }; // x, y, z, w
};

/// Express a rigid column-major world transform relative to its rigid parent.
inline GlbJointPose glbLocalPose(const double* world, const double* parent)
{
    double local[9];
    double offset[3] { world[12], world[13], world[14] };
    for (size_t column = 0; column < 3; ++column) {
        for (size_t row = 0; row < 3; ++row) {
            local[column * 3 + row] = 0;
            for (size_t axis = 0; axis < 3; ++axis)
                local[column * 3 + row] += (parent ? parent[row * 4 + axis] : double(row == axis)) * world[column * 4 + axis];
        }
    }
    GlbJointPose pose;
    for (size_t row = 0; row < 3; ++row) {
        for (size_t axis = 0; axis < 3; ++axis)
            pose.translation[row] += (parent ? parent[row * 4 + axis] : double(row == axis)) * (offset[axis] - (parent ? parent[12 + axis] : 0));
    }
    const auto at = [&](size_t row, size_t column) { return local[column * 3 + row]; };
    auto& q = pose.rotation;
    // Solve from the largest component, which keeps half-turn rotations accurate.
    const double trace = at(0, 0) + at(1, 1) + at(2, 2);
    if (trace > 0) {
        q = { at(2, 1) - at(1, 2), at(0, 2) - at(2, 0), at(1, 0) - at(0, 1), 1 + trace };
    } else {
        const size_t i = at(1, 1) > at(0, 0) ? (at(2, 2) > at(1, 1) ? 2 : 1) : (at(2, 2) > at(0, 0) ? 2 : 0);
        const size_t j = (i + 1) % 3;
        const size_t k = (i + 2) % 3;
        q[i] = 1 + at(i, i) - at(j, j) - at(k, k);
        q[j] = at(j, i) + at(i, j);
        q[k] = at(k, i) + at(i, k);
        q[3] = at(k, j) - at(j, k);
    }
    const double length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!std::isfinite(length) || length < 1e-6)
        throw std::invalid_argument("GLB joint rotation is invalid");
    for (auto& component : q)
        component /= length;
    return pose;
}

/// Serialize the clip record that Qt stores under animation.extras.dust3dClip.
inline nlohmann::json glbClipMetadata(const RigAnimationClip& clip, const std::string& rigType)
{
    auto events = nlohmann::json::array();
    for (const auto& event : clip.events) {
        nlohmann::json item { { "name", event.name }, { "time", event.time } };
        if (!event.bone.empty())
            item["bone"] = event.bone;
        events.push_back(std::move(item));
    }
    return { { "animationType", clip.animationType }, { "rigType", rigType }, { "durationSeconds", clip.durationSeconds },
        { "loop", clip.loop }, { "entryPose", clip.entryPose }, { "exitPose", clip.exitPose },
        { "rootYawDegrees", clip.rootYawDegrees }, { "rootMotion", clip.rootMotion }, { "events", std::move(events) },
        { "keyFrameCount", clip.frames.size() }, { "movementSpeed", clip.movementSpeed },
        { "movementDirection", nlohmann::json::array({ clip.movementDirectionX, 0.0f, clip.movementDirectionZ }) } };
}

/// Skin, node and animation tables. Binary data goes through the shared geometry writer.
class GlbRigWriter {
public:
    using Json = nlohmann::json;

    GlbRigWriter(const GlbRig& rig, const Dust3DCancellationToken* cancellation)
        : m_rig(rig)
        , m_cancellation(cancellation)
    {
        std::vector<std::string> names;
        std::vector<std::string> parents;
        for (const auto& bone : rig.structure.bones) {
            names.push_back(bone.name);
            parents.push_back(bone.parent);
        }
        m_indices = glbJointIndices(names);
        m_parents = glbJointParents(parents, m_indices);
        if (rig.rest.size() != names.size())
            throw std::invalid_argument("GLB rest transforms must align with joints");
        m_fallback = static_cast<uint16_t>(std::find(m_parents.begin(), m_parents.end(), std::nullopt) - m_parents.begin());
    }

    /// An unbound vertex follows the first root joint. A zero-weight vertex would collapse to the origin.
    GlbSkinWeights weights(const Object& object, size_t vertex) const
    {
        const auto slots = { &object.vertexBone1, &object.vertexBone2, &object.vertexBone3, &object.vertexBone4 };
        const bool isBound = std::any_of(slots.begin(), slots.end(), [&](const auto* slot) { return !slot->empty() && slot->at(vertex).second > 0; });
        if (isBound)
            return glbSkinWeightsForVertex(object, vertex, m_indices);
        GlbSkinWeights result;
        result.joints[0] = m_fallback;
        result.weights[0] = 1;
        return result;
    }

    template <typename AppendFloat>
    void write(std::vector<uint8_t>& binary, const AppendFloat& appendFloat, Json& views, Json& accessors, Json& document) const
    {
        const auto view = [&](size_t offset) {
            views.push_back({ { "buffer", 0 }, { "byteOffset", offset }, { "byteLength", binary.size() - offset } });
            return views.size() - 1;
        };
        const auto bindOffset = binary.size();
        for (const auto& rest : m_rig.rest) {
            for (const auto value : rest.inverseBind)
                appendFloat(static_cast<float>(value));
        }
        Json joints = Json::array();
        for (size_t joint = 0; joint < m_parents.size(); ++joint)
            joints.push_back(glbFirstJointNode + joint);
        const auto bindAccessor = accessors.size();
        accessors.push_back({ { "bufferView", view(bindOffset) }, { "componentType", 5126 }, { "count", m_parents.size() }, { "type", "MAT4" } });
        document["skins"] = Json::array({ { { "inverseBindMatrices", bindAccessor }, { "joints", joints }, { "skeleton", 1 } } });
        document["nodes"] = nodes();
        document["scenes"] = Json::array({ { { "nodes", Json::array({ 0, 1 }) } } });
        Json animations = Json::array();
        for (const auto& clip : m_rig.clips)
            animations.push_back(animation(clip, binary, appendFloat, view, accessors));
        if (!animations.empty())
            document["animations"] = std::move(animations);
    }

    /// Exact bytes that write() appends.
    size_t binaryBytes() const
    {
        size_t bytes = m_parents.size() * 64;
        for (const auto& clip : m_rig.clips)
            bytes += clip.frames.size() * (4 + m_parents.size() * 28);
        return bytes;
    }

private:
    Json nodes() const
    {
        Json result = Json::array({ { { "mesh", 0 }, { "skin", 0 } }, { { "name", "Armature" }, { "children", Json::array() } } });
        for (size_t joint = 0; joint < m_parents.size(); ++joint) {
            const auto parent = m_parents[joint];
            const auto pose = glbLocalPose(m_rig.rest[joint].world.data(), parent ? m_rig.rest[*parent].world.data() : nullptr);
            result.push_back({ { "name", m_rig.structure.bones[joint].name }, { "translation", singles(pose.translation) }, { "rotation", singles(pose.rotation) } });
        }
        for (size_t joint = 0; joint < m_parents.size(); ++joint)
            result[m_parents[joint] ? glbFirstJointNode + *m_parents[joint] : 1]["children"].push_back(glbFirstJointNode + joint);
        return result;
    }

    template <size_t Count>
    static std::array<float, Count> singles(const std::array<double, Count>& values)
    {
        std::array<float, Count> result;
        std::transform(values.begin(), values.end(), result.begin(), [](double value) { return static_cast<float>(value); });
        return result;
    }

    template <typename AppendFloat, typename View>
    Json animation(const RigAnimationClip& clip, std::vector<uint8_t>& binary, const AppendFloat& appendFloat, const View& view, Json& accessors) const
    {
        const auto frames = clip.frames.size();
        if (!frames)
            throw std::invalid_argument("GLB animation requires key frames");
        const auto jointCount = m_parents.size();
        std::vector<GlbJointPose> poses(frames * jointCount);
        const auto offset = binary.size();
        for (size_t frame = 0; frame < frames; ++frame) {
            checkCancellation(m_cancellation);
            const auto& source = clip.frames[frame];
            if (!std::isfinite(source.time) || source.time < 0 || (frame && source.time <= clip.frames[frame - 1].time))
                throw std::invalid_argument("GLB animation keys must have increasing times");
            appendFloat(source.time);
            std::vector<const double*> world;
            for (const auto& bone : m_rig.structure.bones)
                world.push_back(source.boneWorldTransforms.at(bone.name).constData());
            for (size_t joint = 0; joint < jointCount; ++joint) {
                auto& pose = poses[joint * frames + frame];
                pose = glbLocalPose(world[joint], m_parents[joint] ? world[*m_parents[joint]] : nullptr);
                // q and -q are the same rotation. Keep neighbors on one side so every player takes the short arc.
                if (frame) {
                    const auto& previous = poses[joint * frames + frame - 1].rotation;
                    double dot = 0;
                    for (size_t axis = 0; axis < 4; ++axis)
                        dot += previous[axis] * pose.rotation[axis];
                    if (dot < 0) {
                        for (auto& component : pose.rotation)
                            component = -component;
                    }
                }
            }
        }
        for (size_t joint = 0; joint < jointCount; ++joint) {
            checkCancellation(m_cancellation);
            const auto* first = poses.data() + joint * frames;
            for (size_t frame = 0; frame < frames; ++frame) {
                for (const auto value : singles(first[frame].translation))
                    appendFloat(value);
            }
            for (size_t frame = 0; frame < frames; ++frame) {
                for (const auto value : singles(first[frame].rotation))
                    appendFloat(value);
            }
        }
        // One view per clip keeps the JSON small. Each accessor selects its own range.
        const auto clipView = view(offset);
        const auto times = accessors.size();
        accessors.push_back({ { "bufferView", clipView }, { "componentType", 5126 }, { "count", frames }, { "type", "SCALAR" },
            { "min", Json::array({ clip.frames.front().time }) }, { "max", Json::array({ clip.frames.back().time }) } });
        Json samplers = Json::array();
        Json channels = Json::array();
        size_t position = frames * 4;
        for (size_t joint = 0; joint < jointCount; ++joint) {
            for (const bool rotates : { false, true }) {
                channels.push_back({ { "sampler", samplers.size() },
                    { "target", { { "node", glbFirstJointNode + joint }, { "path", rotates ? "rotation" : "translation" } } } });
                samplers.push_back({ { "input", times }, { "output", accessors.size() } });
                accessors.push_back({ { "bufferView", clipView }, { "byteOffset", position }, { "componentType", 5126 }, { "count", frames }, { "type", rotates ? "VEC4" : "VEC3" } });
                position += frames * (rotates ? 16 : 12);
            }
        }
        return { { "name", clip.name }, { "samplers", std::move(samplers) }, { "channels", std::move(channels) },
            { "extras", { { "dust3dClip", glbClipMetadata(clip, m_rig.structure.type) } } } };
    }

    const GlbRig& m_rig;
    const Dust3DCancellationToken* m_cancellation;
    std::map<std::string, uint16_t> m_indices;
    std::vector<std::optional<uint16_t>> m_parents;
    uint16_t m_fallback = 0;
};

}
#endif
