// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_GLB_SCENE_H_
#define DUST3D_NATIVE_GLB_SCENE_H_
#include <array>
#include <cstddef>
#include <dust3d/base/vector3.h>
#include <json/json.hpp>
#include <vector>

namespace dust3d {
namespace native {
    /// An affine glTF node transform: three basis columns and a translation.
    class GlbTransform {
    public:
        GlbTransform() = default;
        GlbTransform(const std::array<Vector3, 3>& columns, const Vector3& translation)
            : m_columns(columns)
            , m_translation(translation)
        {
        }
        /// Apply child first, then this transform.
        GlbTransform operator*(const GlbTransform& child) const;
        Vector3 position(const Vector3& local) const;
        /// Transform a surface direction by the inverse transpose and normalize it.
        Vector3 normal(const Vector3& local) const;
        /// True when the transform mirrors geometry, so triangle winding must be reversed.
        bool isReflected() const;
        /// True when a basis column vanishes next to another or the columns are almost coplanar.
        /// normal() requires a transform that is not singular.
        bool isSingular() const;

    private:
        double determinant() const;
        std::array<Vector3, 3> m_columns { Vector3(1, 0, 0), Vector3(0, 1, 0), Vector3(0, 0, 1) };
        Vector3 m_translation;
    };
    struct GlbMeshInstance {
        size_t mesh = 0;
        GlbTransform transform;
    };
    /// Resolve the selected scene into mesh instances with composed global transforms, in depth-first order.
    /// @param document Parsed glTF JSON with an array of meshes.
    /// @return At least one instance. A document without nodes yields its only mesh, untransformed.
    /// @throws DocumentError for malformed trees or transforms, collapsed transforms, skins or excess nodes.
    std::vector<GlbMeshInstance> readGlbScene(const nlohmann::json& document);
}
}
#endif
