// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_GLB_PART_METADATA_H
#define DUST3D_NATIVE_GLB_PART_METADATA_H

#include "Cancellation.h"
#include <cstdint>
#include <dust3d/base/object.h>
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
inline GlbPartMetadata buildGlbPartMetadata(const Object& object, const Dust3DCancellationToken* cancellation)
{
    if (object.triangleComponentIds.size() != object.triangles.size()
        || object.triangles.size() > std::numeric_limits<uint32_t>::max())
        return {};

    GlbPartMetadata result;
    std::map<Uuid, uint32_t> indices;
    result.triangleParts.reserve(object.triangles.size());
    for (const auto& id : object.triangleComponentIds) {
        if (result.triangleParts.size() % 256 == 0)
            checkCancellation(cancellation);
        const auto [entry, inserted] = indices.try_emplace(id, static_cast<uint32_t>(result.parts.size()));
        if (inserted) {
            const auto name = object.componentNames.find(id);
            result.parts.push_back({ id.isNull() ? std::string() : id.toString(),
                name == object.componentNames.end() ? std::string() : name->second });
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
