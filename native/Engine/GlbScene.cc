// SPDX-License-Identifier: MIT
#include "GlbScene.h"
#include "EngineInternal.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>

namespace dust3d {
namespace native {
    namespace {
        using Json = nlohmann::json;
        constexpr size_t maximumNodes = 10000;
        constexpr double maximumTransformValue = 1000000;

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
        size_t reference(const Json& value, size_t count, const char* message)
        {
            if (!value.is_number_integer() || (!value.is_number_unsigned() && value.get<int64_t>() < 0))
                invalid(message);
            const auto index = value.get<uint64_t>();
            if (index >= count)
                invalid(message);
            return static_cast<size_t>(index);
        }
        std::vector<double> numbers(const Json& node, const char* key, std::vector<double> fallback)
        {
            if (!node.count(key))
                return fallback;
            const auto& values = node.at(key);
            if (!values.is_array() || values.size() != fallback.size())
                invalid("invalid node transform");
            for (size_t index = 0; index < values.size(); ++index) {
                if (!values.at(index).is_number())
                    invalid("invalid node transform");
                fallback[index] = values.at(index).get<double>();
                if (!std::isfinite(fallback[index]) || std::abs(fallback[index]) > maximumTransformValue)
                    invalid("nonfinite or out-of-range node transform");
            }
            return fallback;
        }
        GlbTransform matrixTransform(const Json& node)
        {
            if (node.count("translation") || node.count("rotation") || node.count("scale"))
                invalid("a node cannot combine a matrix with translation, rotation or scale");
            const auto values = numbers(node, "matrix", std::vector<double>(16, 0));
            if (values[3] != 0 || values[7] != 0 || values[11] != 0 || values[15] != 1)
                invalid("node matrix is not affine");
            std::array<Vector3, 3> columns;
            for (size_t column = 0; column < 3; ++column)
                columns[column] = Vector3(values[column * 4], values[column * 4 + 1], values[column * 4 + 2]);
            // glTF requires a local matrix to decompose into T * R * S, so its columns are perpendicular.
            constexpr double tolerance = 1e-3;
            for (size_t column = 0; column < 3; ++column) {
                const auto& first = columns[column];
                const auto& second = columns[(column + 1) % 3];
                if (std::abs(Vector3::dotProduct(first, second)) > tolerance * first.length() * second.length())
                    invalid("node matrix has shear");
            }
            return { columns, Vector3(values[12], values[13], values[14]) };
        }
        GlbTransform localTransform(const Json& node)
        {
            if (node.count("matrix"))
                return matrixTransform(node);
            const auto translation = numbers(node, "translation", { 0, 0, 0 });
            const auto rotation = numbers(node, "rotation", { 0, 0, 0, 1 });
            const auto scale = numbers(node, "scale", { 1, 1, 1 });
            const double length = std::sqrt(rotation[0] * rotation[0] + rotation[1] * rotation[1] + rotation[2] * rotation[2] + rotation[3] * rotation[3]);
            if (std::abs(length - 1) > 1e-3)
                invalid("node rotation is not a unit quaternion");
            const double x = rotation[0] / length, y = rotation[1] / length, z = rotation[2] / length, w = rotation[3] / length;
            return { { Vector3(1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)) * scale[0],
                         Vector3(2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)) * scale[1],
                         Vector3(2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)) * scale[2] },
                Vector3(translation[0], translation[1], translation[2]) };
        }
        std::vector<size_t> references(const Json& owner, const char* key, size_t count, const char* message)
        {
            std::vector<size_t> result;
            if (!owner.count(key))
                return result;
            if (!owner.at(key).is_array())
                invalid(message);
            for (const auto& value : owner.at(key))
                result.push_back(reference(value, count, message));
            return result;
        }
        /// Strict trees: every node has at most one parent and is reachable from a root.
        struct Hierarchy {
            std::vector<std::vector<size_t>> children;
            std::vector<size_t> roots;
        };
        Hierarchy readHierarchy(const Json& nodes)
        {
            Hierarchy result;
            result.children.reserve(nodes.size());
            std::vector<bool> hasParent(nodes.size());
            for (const auto& node : nodes) {
                if (!node.is_object())
                    invalid("expected a node object");
                result.children.push_back(references(node, "children", nodes.size(), "node references a missing child"));
                for (const size_t child : result.children.back()) {
                    if (hasParent[child])
                        invalid("a node has more than one parent");
                    hasParent[child] = true;
                }
            }
            for (size_t index = 0; index < nodes.size(); ++index) {
                if (!hasParent[index])
                    result.roots.push_back(index);
            }
            size_t reached = 0;
            std::vector<size_t> pending = result.roots;
            while (!pending.empty()) {
                const size_t index = pending.back();
                pending.pop_back();
                ++reached;
                pending.insert(pending.end(), result.children[index].begin(), result.children[index].end());
            }
            if (reached != nodes.size())
                invalid("scene nodes form a cycle");
            return result;
        }
        std::vector<size_t> selectedRoots(const Json& document, const Hierarchy& hierarchy, size_t nodeCount)
        {
            if (!document.count("scenes")) {
                if (document.count("scene"))
                    invalid("default scene references missing scenes");
                return hierarchy.roots;
            }
            const auto& scenes = document.at("scenes");
            if (!scenes.is_array() || scenes.empty())
                invalid("default scene reference is out of range");
            const size_t selected = document.count("scene") ? reference(document.at("scene"), scenes.size(), "default scene reference is out of range") : 0;
            if (!scenes.at(selected).is_object())
                invalid("expected a scene object");
            auto roots = references(scenes.at(selected), "nodes", nodeCount, "scene references a missing node");
            std::vector<bool> isRoot(nodeCount);
            for (const size_t index : hierarchy.roots)
                isRoot[index] = true;
            for (const size_t index : roots) {
                if (!isRoot[index])
                    invalid("a scene root is repeated or has a parent");
                isRoot[index] = false;
            }
            return roots;
        }
    }
    GlbTransform GlbTransform::operator*(const GlbTransform& child) const
    {
        const auto direction = [&](const Vector3& value) {
            return m_columns[0] * value.x() + m_columns[1] * value.y() + m_columns[2] * value.z();
        };
        return { { direction(child.m_columns[0]), direction(child.m_columns[1]), direction(child.m_columns[2]) },
            position(child.m_translation) };
    }
    Vector3 GlbTransform::position(const Vector3& local) const
    {
        return m_columns[0] * local.x() + m_columns[1] * local.y() + m_columns[2] * local.z() + m_translation;
    }
    Vector3 GlbTransform::normal(const Vector3& local) const
    {
        // Cofactors equal the inverse transpose times the determinant, without dividing by a small value.
        // Dividing by the column lengths keeps tiny or huge scales within range.
        const double x = m_columns[0].length(), y = m_columns[1].length(), z = m_columns[2].length();
        const auto a = m_columns[0] / x, b = m_columns[1] / y, c = m_columns[2] / z;
        const double largest = std::max({ 1 / x, 1 / y, 1 / z });
        const auto result = Vector3::crossProduct(b, c) * (local.x() / x / largest)
            + Vector3::crossProduct(c, a) * (local.y() / y / largest) + Vector3::crossProduct(a, b) * (local.z() / z / largest);
        return result * ((isReflected() ? -1.0 : 1.0) / result.length());
    }
    double GlbTransform::determinant() const
    {
        return Vector3::dotProduct(m_columns[0], Vector3::crossProduct(m_columns[1], m_columns[2]));
    }
    bool GlbTransform::isReflected() const { return determinant() < 0; }
    bool GlbTransform::isSingular() const
    {
        const double x = m_columns[0].length(), y = m_columns[1].length(), z = m_columns[2].length();
        const double volume = x * y * z;
        if (!std::isfinite(volume) || volume < std::numeric_limits<double>::min())
            return true;
        // Bounding how uneven the columns are also keeps normal() at least 1e-9 / sqrt(3) long before it normalizes.
        return std::min({ x, y, z }) < 1e-9 * std::max({ x, y, z }) || std::abs(determinant()) < 1e-9 * volume;
    }
    std::vector<GlbMeshInstance> readGlbScene(const Json& document)
    {
        const auto& meshes = document.at("meshes");
        if (!meshes.is_array() || meshes.empty())
            unsupported("at least one mesh is required");
        const bool hasNodes = document.count("nodes") && !(document.at("nodes").is_array() && document.at("nodes").empty());
        if (!hasNodes) {
            if (document.count("scenes") || document.count("scene"))
                invalid("scene references missing nodes");
            if (meshes.size() != 1)
                unsupported("several meshes without scene nodes are not supported");
            return { GlbMeshInstance() };
        }
        const auto& nodes = document.at("nodes");
        if (!nodes.is_array())
            invalid("nodes must be an array");
        if (nodes.size() > maximumNodes)
            limit("node count exceeds budget");
        const auto hierarchy = readHierarchy(nodes);
        struct Visit {
            size_t node;
            GlbTransform parent;
        };
        std::vector<Visit> pending;
        const auto schedule = [&](const std::vector<size_t>& indices, const GlbTransform& parent) {
            for (auto index = indices.rbegin(); index != indices.rend(); ++index)
                pending.push_back({ *index, parent });
        };
        schedule(selectedRoots(document, hierarchy, nodes.size()), GlbTransform());
        std::vector<GlbMeshInstance> result;
        while (!pending.empty()) {
            const auto visit = pending.back();
            pending.pop_back();
            const auto& node = nodes.at(visit.node);
            const auto transform = visit.parent * localTransform(node);
            if (node.count("mesh")) {
                const size_t mesh = reference(node.at("mesh"), meshes.size(), "node references a missing mesh");
                // glTF ignores a skinned node's own transform, because its joints place the mesh.
                const bool isSkinned = node.count("skin") > 0;
                if (isSkinned)
                    reference(node.at("skin"), document.count("skins") && document.at("skins").is_array() ? document.at("skins").size() : 0, "node references a missing skin");
                if (!isSkinned && transform.isSingular())
                    unsupported("a node transform flattens its mesh");
                result.push_back({ mesh, isSkinned ? GlbTransform() : transform });
            }
            schedule(hierarchy.children[visit.node], transform);
        }
        if (result.empty())
            invalid("the selected scene contains no mesh");
        return result;
    }
}
}
