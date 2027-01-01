// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_GLB_PART_METADATA_H
#define DUST3D_NATIVE_GLB_PART_METADATA_H

#include "Cancellation.h"
#include <cstdint>
#include <dust3d/base/object.h>
#include <dust3d/base/snapshot.h>
#include <dust3d/base/string.h>
#include <json/json.hpp>
#include <limits>

namespace dust3d::native {

struct GlbPartMetadata {
    struct Part {
        std::string id;
        std::string name;
    };
    std::vector<Part> parts;
    std::vector<uint32_t> triangleParts;
};

/// Build the part table in triangle order. An unknown owner gets a shared empty-ID row.
inline GlbPartMetadata buildGlbPartMetadata(const Object& object, const Dust3DCancellationToken* cancellation, const Snapshot* snapshot = nullptr)
{
    if (object.triangleComponentIds.size() != object.triangles.size()
        || object.triangles.size() > std::numeric_limits<uint32_t>::max())
        return {};

    GlbPartMetadata result;
    std::map<std::string, uint32_t> indices;
    const bool hasExactKeys = object.triangleComponentKeys.size() == object.triangles.size();
    result.triangleParts.reserve(object.triangles.size());
    for (size_t triangle = 0; triangle < object.triangles.size(); ++triangle) {
        if (triangle % 256 == 0)
            checkCancellation(cancellation);
        const auto& id = object.triangleComponentIds[triangle];
        const std::string exactKey = hasExactKeys ? object.triangleComponentKeys[triangle] : std::string();
        const auto key = exactKey.empty() && !id.isNull() ? id.toString() : exactKey;
        const auto [entry, inserted] = indices.try_emplace(key, static_cast<uint32_t>(result.parts.size()));
        if (inserted) {
            std::string label;
            if (snapshot && !key.empty()) {
                const auto component = snapshot->components.find(key);
                if (component != snapshot->components.end())
                    label = String::valueOrEmpty(component->second, "name");
            } else {
                const auto name = object.componentNames.find(id);
                if (name != object.componentNames.end())
                    label = name->second;
            }
            result.parts.push_back({ key, std::move(label) });
        }
        result.triangleParts.push_back(entry->second);
    }
    return result;
}

/// Serialize the value stored under mesh.extras.dust3dParts.
inline nlohmann::json glbPartTableJson(const GlbPartMetadata& metadata, const Dust3DCancellationToken* cancellation)
{
    auto table = nlohmann::json::array();
    for (const auto& part : metadata.parts) {
        if (table.size() % 256 == 0)
            checkCancellation(cancellation);
        table.push_back({ { "id", part.id }, { "name", part.name } });
    }
    return table;
}

}
#endif
