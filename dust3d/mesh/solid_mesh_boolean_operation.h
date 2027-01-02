/*
 *  Copyright (c) 2016-2021 Jeremy HU <jeremy-at-dust3d dot org>. All rights reserved. 
 *
 *  Permission is hereby granted, free of charge, to any person obtaining a copy
 *  of this software and associated documentation files (the "Software"), to deal
 *  in the Software without restriction, including without limitation the rights
 *  to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 *  copies of the Software, and to permit persons to whom the Software is
 *  furnished to do so, subject to the following conditions:

 *  The above copyright notice and this permission notice shall be included in all
 *  copies or substantial portions of the Software.

 *  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 *  IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 *  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 *  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 *  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 *  OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 *  SOFTWARE.
 */

#ifndef DUST3D_MESH_SOLID_MESH_BOOLEAN_OPERATION_H_
#define DUST3D_MESH_SOLID_MESH_BOOLEAN_OPERATION_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <dust3d/base/position_key.h>
#include <dust3d/base/vector3.h>
#include <dust3d/mesh/solid_mesh.h>
#include <map>
#include <set>

namespace dust3d {

class SolidMeshBooleanOperation {
public:
    SolidMeshBooleanOperation(const SolidMesh* firstMesh,
        const SolidMesh* secondMesh, bool preserveThinWalls = false);
    ~SolidMeshBooleanOperation();
    bool combine();
    /// Exact input triangle identity, retained through cutting and output selection.
    struct TriangleSource {
        bool isFirst;
        size_t triangleIndex;
        bool isReversed = false;
    };
    /// Append triangles and optional exact source records in matching order.
    void fetchUnion(std::vector<std::vector<size_t>>& resultTriangles,
        std::vector<TriangleSource>* sources = nullptr);
    /// Append triangles and optional exact source records in matching order.
    void fetchDiff(std::vector<std::vector<size_t>>& resultTriangles,
        std::vector<TriangleSource>* sources = nullptr);
    /// Append triangles and optional exact source records in matching order.
    void fetchIntersect(std::vector<std::vector<size_t>>& resultTriangles,
        std::vector<TriangleSource>* sources = nullptr);

    const std::vector<Vector3>& resultVertices();
    /// True when the union or difference was rebuilt from clipped faces, which already share every seam vertex.
    bool usedClippedUnion() const { return m_usesCaps[0]; }
    bool usedClippedDiff() const { return m_usesCaps[1]; }

private:
    const SolidMesh* m_firstMesh = nullptr;
    const SolidMesh* m_secondMesh = nullptr;
    bool m_preserveThinWalls = false;
    bool m_hasCoplanarContact = false;
    // Union, difference and intersection, in this order.
    std::array<bool, 3> m_closedModes {};
    std::array<bool, 3> m_usesCaps {};
    std::array<std::vector<std::vector<size_t>>, 3> m_capTriangles;
    std::array<std::vector<TriangleSource>, 3> m_capSources;
    bool combineClippedFaces(bool convex, double boundaryTolerance);
    std::vector<std::pair<size_t, size_t>> m_potentialIntersectedPairs;
    std::vector<Vector3> m_newVertices;
    std::vector<std::vector<size_t>> m_newTriangles;
    std::vector<TriangleSource> m_newTriangleSources;
    std::map<PositionKey, std::vector<size_t>> m_newPositionMap;
    std::vector<std::vector<size_t>> m_firstTriangleGroups;
    std::vector<std::vector<size_t>> m_secondTriangleGroups;
    std::vector<bool> m_firstGroupSides;
    std::vector<bool> m_secondGroupSides;
    std::set<size_t> m_firstIntersectedFaces;
    std::set<size_t> m_secondIntersectedFaces;
    std::map<size_t, std::vector<size_t>> m_firstFacesAroundVertexMap;
    std::map<size_t, std::vector<size_t>> m_secondFacesAroundVertexMap;

    static inline std::uint64_t makeHalfEdgeKey(size_t first, size_t second)
    {
        return ((std::uint64_t)first << 32) | second;
    }

    void addTriagleToAxisAlignedBoundingBox(const SolidMesh& mesh, const std::vector<size_t>& triangle, AxisAlignedBoudingBox* box)
    {
        for (size_t i = 0; i < 3; ++i)
            box->update((*mesh.vertices())[triangle[i]]);
    }

    void searchPotentialIntersectedPairs();
    bool intersectTwoFaces(size_t firstIndex, size_t secondIndex, std::pair<Vector3, Vector3>& newEdge);
    bool buildPolygonsFromEdges(const std::map<size_t, std::set<size_t>>& edges,
        std::vector<std::vector<size_t>>& polygons);
    bool isPointInMesh(const Vector3& testPosition,
        const SolidMesh* targetMesh,
        const AxisAlignedBoudingBoxTree* meshBoxTree,
        size_t rayAxis);
    void buildFaceGroups(const std::vector<std::vector<size_t>>& intersections,
        const std::map<std::uint64_t, size_t>& halfEdges,
        const std::vector<std::vector<size_t>>& triangles,
        size_t remainingStartTriangleIndex,
        size_t remainingTriangleCount,
        std::vector<std::vector<size_t>>& triangleGroups);
    size_t addNewPoint(const Vector3& position, bool weldNearby = true);
    bool addUnintersectedTriangles(const SolidMesh* mesh,
        bool isFirst,
        const std::set<size_t>& usedFaces,
        std::vector<size_t>& vertexIndices,
        std::map<std::uint64_t, size_t>* halfEdges);
    void decideGroupSide(const std::vector<std::vector<size_t>>& groups,
        const SolidMesh* mesh,
        const AxisAlignedBoudingBoxTree* tree,
        std::vector<bool>& groupSides);
};

}

#endif
