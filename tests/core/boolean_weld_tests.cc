#include <cmath>
#include <dust3d/base/vector2.h>
#include <dust3d/mesh/mesh_combiner.h>
#include <dust3d/mesh/mesh_recombiner.h>
#include <dust3d/mesh/mesh_state.h>
#include <dust3d/mesh/solid_mesh_boolean_operation.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Box {
    std::vector<dust3d::Vector3> vertices;
    std::vector<std::vector<size_t>> triangles {
        { 0, 2, 1 }, { 0, 3, 2 }, { 4, 5, 6 }, { 4, 6, 7 },
        { 0, 1, 5 }, { 0, 5, 4 }, { 3, 7, 6 }, { 3, 6, 2 },
        { 0, 4, 7 }, { 0, 7, 3 }, { 1, 2, 6 }, { 1, 6, 5 }
    };
};

Box box(size_t axis, double minimum, double maximum)
{
    Box result;
    for (const auto& corner : std::vector<std::vector<int>> {
             { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 },
             { 0, 0, 1 }, { 1, 0, 1 }, { 1, 1, 1 }, { 0, 1, 1 } }) {
        double position[3] {};
        for (size_t coordinate = 0; coordinate < 3; ++coordinate)
            position[coordinate] = coordinate == axis ? (corner[coordinate] ? maximum : minimum) : corner[coordinate];
        result.vertices.emplace_back(position[0], position[1], position[2]);
    }
    return result;
}

void verifyThinSolidAcrossZero(size_t axis, double halfThickness)
{
    auto first = box(axis, -halfThickness, halfThickness);
    auto second = box(axis, 0.1, 0.2);
    dust3d::SolidMesh firstMesh;
    dust3d::SolidMesh secondMesh;
    firstMesh.setVertices(&first.vertices);
    firstMesh.setTriangles(&first.triangles);
    firstMesh.prepare();
    secondMesh.setVertices(&second.vertices);
    secondMesh.setTriangles(&second.triangles);
    secondMesh.prepare();
    dust3d::SolidMeshBooleanOperation operation(&firstMesh, &secondMesh);
    if (!operation.combine())
        throw std::runtime_error("Disjoint thin-solid union failed");
    std::vector<std::vector<size_t>> triangles;
    operation.fetchUnion(triangles);
    if (triangles.size() != 24)
        throw std::runtime_error("Welding discarded triangles from a valid thin solid");
    const auto& vertices = operation.resultVertices();
    double volume = 0;
    for (const auto& triangle : triangles) {
        const auto& a = vertices.at(triangle.at(0));
        const auto& b = vertices.at(triangle.at(1));
        const auto& c = vertices.at(triangle.at(2));
        volume += dust3d::Vector3::dotProduct(a, dust3d::Vector3::crossProduct(b, c)) / 6.0;
    }
    if (std::abs(volume - (0.1 + 2 * halfThickness)) > 0.000000000001)
        throw std::runtime_error("Thin-solid union volume changed across the zero bucket");
}

void verifyLargeIntersectingSolids(bool preserveThinWalls)
{
    auto first = box(0, 0, 1);
    auto second = first;
    const dust3d::Vector3 offset(7237.527980901291, 2467.478303146948, 7372.343874302768);
    for (auto& vertex : first.vertices)
        vertex *= 10000;
    for (auto& vertex : second.vertices)
        vertex = vertex * 10000 + offset;
    dust3d::SolidMesh firstMesh;
    dust3d::SolidMesh secondMesh;
    firstMesh.setVertices(&first.vertices);
    firstMesh.setTriangles(&first.triangles);
    firstMesh.prepare();
    secondMesh.setVertices(&second.vertices);
    secondMesh.setTriangles(&second.triangles);
    secondMesh.prepare();
    dust3d::SolidMeshBooleanOperation operation(&firstMesh, &secondMesh, preserveThinWalls);
    if (!operation.combine())
        throw std::runtime_error("Large overlapping solids must retain connected cuts");
    std::vector<std::vector<size_t>> triangles;
    operation.fetchUnion(triangles);
    if (triangles.size() != 48 || !dust3d::MeshState::isWatertight(triangles))
        throw std::runtime_error("Large overlapping solids must retain the closed union");
}

void verifyTriangleOwnership(const Box& first, const Box& second,
    const std::vector<dust3d::Vector3>& vertices,
    const std::vector<std::vector<size_t>>& triangles,
    const std::vector<dust3d::SolidMeshBooleanOperation::TriangleSource>& sources,
    bool difference)
{
    if (triangles.empty() || sources.size() != triangles.size())
        throw std::runtime_error("Boolean triangle ownership is not aligned");
    size_t firstCount = 0;
    size_t secondCount = 0;
    for (size_t index = 0; index < triangles.size(); ++index) {
        const auto& source = sources[index];
        const auto& input = source.isFirst ? first : second;
        source.isFirst ? ++firstCount : ++secondCount;
        const auto& original = input.triangles.at(source.triangleIndex);
        const auto& a = input.vertices.at(original[0]);
        const auto& b = input.vertices.at(original[1]);
        const auto& c = input.vertices.at(original[2]);
        auto normal = dust3d::Vector3::crossProduct(b - a, c - a).normalized();
        const auto& triangle = triangles[index];
        for (auto vertex : triangle) {
            if (std::abs(dust3d::Vector3::dotProduct(vertices.at(vertex) - a, normal)) > 1e-7)
                throw std::runtime_error("Boolean face was attributed to a different source plane");
            const auto firstEdge = b - a;
            const auto secondEdge = c - a;
            const auto offset = vertices.at(vertex) - a;
            const auto firstSquared = dust3d::Vector3::dotProduct(firstEdge, firstEdge);
            const auto secondSquared = dust3d::Vector3::dotProduct(secondEdge, secondEdge);
            const auto cross = dust3d::Vector3::dotProduct(firstEdge, secondEdge);
            const auto denominator = firstSquared * secondSquared - cross * cross;
            const auto firstDot = dust3d::Vector3::dotProduct(offset, firstEdge);
            const auto secondDot = dust3d::Vector3::dotProduct(offset, secondEdge);
            const auto u = (secondSquared * firstDot - cross * secondDot) / denominator;
            const auto v = (firstSquared * secondDot - cross * firstDot) / denominator;
            if (u < -1e-7 || v < -1e-7 || u + v > 1 + 1e-7)
                throw std::runtime_error("Boolean source index refers to a different coplanar triangle");
        }
        auto outputNormal = dust3d::Vector3::crossProduct(vertices.at(triangle[1]) - vertices.at(triangle[0]),
            vertices.at(triangle[2]) - vertices.at(triangle[0]))
                                .normalized();
        const bool reversed = difference && !source.isFirst;
        if (source.isReversed != reversed || dust3d::Vector3::dotProduct(normal, outputNormal) * (reversed ? -1 : 1) < 0.999)
            throw std::runtime_error("Boolean ownership lost difference winding");
    }
    if (!firstCount || !secondCount)
        throw std::runtime_error("Ownership fixture did not exercise both input meshes");
}

void verifyVolume(const std::vector<dust3d::Vector3>& vertices,
    const std::vector<std::vector<size_t>>& triangles, double expected, double tolerance = 1e-9)
{
    if (triangles.empty() || !dust3d::MeshState::isWatertight(triangles))
        throw std::runtime_error("Boolean result must be watertight");
    double volume = 0;
    for (const auto& triangle : triangles) {
        const auto& a = vertices.at(triangle.at(0));
        const auto& b = vertices.at(triangle.at(1));
        const auto& c = vertices.at(triangle.at(2));
        volume += dust3d::Vector3::dotProduct(a, dust3d::Vector3::crossProduct(b, c)) / 6;
    }
    if (std::abs(volume - expected) > tolerance)
        throw std::runtime_error("Boolean result lost or double-counted volume");
}

void verifyOverlappingSolids(const Box& first, const Box& second, double firstVolume, double secondVolume,
    double expectedIntersection)
{
    dust3d::SolidMesh firstMesh;
    dust3d::SolidMesh secondMesh;
    firstMesh.setVertices(&first.vertices);
    firstMesh.setTriangles(&first.triangles);
    firstMesh.prepare();
    secondMesh.setVertices(&second.vertices);
    secondMesh.setTriangles(&second.triangles);
    secondMesh.prepare();

    dust3d::SolidMeshBooleanOperation operation(&firstMesh, &secondMesh);
    if (!operation.combine())
        throw std::runtime_error("Overlapping solids must generate Boolean results");
    const auto& vertices = operation.resultVertices();
    std::vector<std::vector<size_t>> triangles;
    std::vector<dust3d::SolidMeshBooleanOperation::TriangleSource> sources;
    operation.fetchUnion(triangles, &sources);
    verifyVolume(vertices, triangles, firstVolume + secondVolume - expectedIntersection);
    verifyTriangleOwnership(first, second, vertices, triangles, sources, false);
    triangles.clear();
    sources.clear();
    operation.fetchDiff(triangles, &sources);
    verifyVolume(vertices, triangles, firstVolume - expectedIntersection);
    verifyTriangleOwnership(first, second, vertices, triangles, sources, true);
    triangles.clear();
    sources.clear();
    operation.fetchIntersect(triangles, &sources);
    verifyVolume(vertices, triangles, expectedIntersection);
    verifyTriangleOwnership(first, second, vertices, triangles, sources, false);
}

void verifyOverlappingBoxes(double secondBottom, double secondTop, double expectedIntersection)
{
    auto first = box(0, 0, 1);
    auto second = box(2, secondBottom, secondTop);
    for (auto& vertex : second.vertices)
        vertex += dust3d::Vector3(0.4, 0.3, 0);
    const double secondVolume = secondTop - secondBottom;
    verifyOverlappingSolids(first, second, 1, secondVolume, expectedIntersection);
    if (secondBottom != 0)
        return;

    auto uvAt = [](const dust3d::Vector3& point) {
        return dust3d::Vector2(point.x() * 0.5, point.y() * 0.5);
    };
    dust3d::MeshState firstState(first.vertices, first.triangles);
    dust3d::MeshState secondState(second.vertices, second.triangles);
    auto assignUvs = [&](dust3d::MeshState& state, const Box& input) {
        for (const auto& face : input.triangles) {
            state.triangleCornerUvs.push_back(std::array<dust3d::Vector2, 3> {
                uvAt(input.vertices[face[0]]), uvAt(input.vertices[face[1]]), uvAt(input.vertices[face[2]]) });
        }
    };
    assignUvs(firstState, first);
    assignUvs(secondState, second);
    auto combined = dust3d::MeshState::combine(firstState, secondState, dust3d::MeshCombiner::Method::Union, true);
    if (!combined)
        throw std::runtime_error("Coplanar union must reach the attributed mesh pipeline");
    std::vector<dust3d::Vector3> combinedVertices;
    std::vector<std::vector<size_t>> combinedFaces;
    combined->mesh->fetch(combinedVertices, combinedFaces);
    verifyVolume(combinedVertices, combinedFaces, 1 + secondVolume - expectedIntersection);
    if (combined->triangleCornerUvs.size() != combinedFaces.size())
        throw std::runtime_error("Coplanar union lost corner UV alignment");
    for (size_t face = 0; face < combinedFaces.size(); ++face) {
        const auto& uv = combined->triangleCornerUvs[face];
        if (!uv)
            throw std::runtime_error("Coplanar union lost a source triangle UV");
        for (size_t corner = 0; corner < 3; ++corner) {
            if (((*uv)[corner] - uvAt(combinedVertices[combinedFaces[face][corner]])).length() > 1e-9)
                throw std::runtime_error("Coplanar union changed interpolated corner UVs");
        }
    }
}

Box lShape(double x, double y, double z)
{
    constexpr std::array<std::array<int, 2>, 6> profile {
        { { 0, 0 }, { 2, 0 }, { 2, 1 }, { 1, 1 }, { 1, 2 }, { 0, 2 } }
    };
    constexpr std::array<std::array<size_t, 3>, 4> cap {
        { { 0, 1, 2 }, { 0, 2, 3 }, { 0, 3, 5 }, { 3, 4, 5 } }
    };
    Box result;
    result.triangles.clear();
    for (double height : { z, z + 1 }) {
        for (const auto& point : profile)
            result.vertices.emplace_back(x + point[0], y + point[1], height);
    }
    const size_t count = profile.size();
    for (const auto& face : cap) {
        result.triangles.push_back({ face[0], face[2], face[1] });
        result.triangles.push_back({ face[0] + count, face[1] + count, face[2] + count });
    }
    for (size_t i = 0; i < count; ++i) {
        const size_t j = (i + 1) % count;
        result.triangles.push_back({ i, j, j + count });
        result.triangles.push_back({ i, j + count, i + count });
    }
    return result;
}

void verifyConcavePrisms(double capOffset, bool oblique)
{
    auto first = lShape(0, 0, 0);
    auto second = lShape(0.4, 0.3, capOffset);
    if (oblique) {
        for (auto* prism : { &first, &second }) {
            for (auto& p : prism->vertices)
                p = dust3d::Vector3(p.x() + p.y() / 3, p.y() + p.z() / 4, p.z());
        }
    }
    verifyOverlappingSolids(first, second, 3, 3, (43.0 / 25.0) * (1 - std::abs(capOffset)));
}

// Rotating both solids keeps their shared planes, but leaves roundoff in every coordinate.
void verifyTiltedConcavePrisms()
{
    for (int step = 1; step <= 12; ++step) {
        const double turn = step * 0.5;
        const double tilt = step * 0.3;
        auto first = lShape(0, 0, 0);
        auto second = lShape(0.4, 0.3, 0);
        for (auto* prism : { &first, &second }) {
            for (auto& p : prism->vertices) {
                const double x = p.x() * std::cos(turn) - p.y() * std::sin(turn);
                const double y = p.x() * std::sin(turn) + p.y() * std::cos(turn);
                p = dust3d::Vector3(x, y * std::cos(tilt) - p.z() * std::sin(tilt), y * std::sin(tilt) + p.z() * std::cos(tilt));
            }
        }
        verifyOverlappingSolids(first, second, 3, 3, 43.0 / 25.0);
    }
}

void verifyClosedUnionSurvivesOpenDifference()
{
    // The second box misses the first one's bottom face by less than a float step.
    const auto first = box(0, 0, 1);
    auto second = first;
    for (auto& vertex : second.vertices)
        vertex += dust3d::Vector3(0.25, 0.5, -1e-8);
    dust3d::SolidMesh firstMesh;
    dust3d::SolidMesh secondMesh;
    firstMesh.setVertices(&first.vertices);
    firstMesh.setTriangles(&first.triangles);
    firstMesh.prepare();
    secondMesh.setVertices(&second.vertices);
    secondMesh.setTriangles(&second.triangles);
    secondMesh.prepare();
    dust3d::SolidMeshBooleanOperation operation(&firstMesh, &secondMesh);
    if (!operation.combine())
        throw std::runtime_error("Nearly coplanar solids must generate Boolean results");
    if (operation.usedClippedUnion() || !operation.usedClippedDiff())
        throw std::runtime_error("Only the open difference may be rebuilt");
    std::vector<std::vector<size_t>> combined;
    std::vector<dust3d::SolidMeshBooleanOperation::TriangleSource> combinedSources;
    operation.fetchUnion(combined, &combinedSources);
    if (combined.size() != 44 || combinedSources.size() != combined.size())
        throw std::runtime_error("A closed union must keep its original faces");
    std::vector<std::vector<size_t>> difference;
    operation.fetchDiff(difference);
    // Welding may move the nearly coplanar corners by the gap between the faces.
    const double overlap = 0.75 * 0.5 * (1 - 1e-8);
    verifyVolume(operation.resultVertices(), combined, 2 - overlap, 1e-7);
    verifyVolume(operation.resultVertices(), difference, 1 - overlap, 1e-7);
}

void verifyBooleanTriangleOwnership(int mode)
{
    const bool difference = mode == 1;
    auto first = box(0, 0, 1);
    auto second = box(0, 0.4, 1.4);
    for (auto& vertex : second.vertices)
        vertex = vertex + dust3d::Vector3(0, 0.2, 0.3);
    dust3d::SolidMesh firstMesh;
    dust3d::SolidMesh secondMesh;
    firstMesh.setVertices(&first.vertices);
    firstMesh.setTriangles(&first.triangles);
    firstMesh.prepare();
    secondMesh.setVertices(&second.vertices);
    secondMesh.setTriangles(&second.triangles);
    secondMesh.prepare();
    dust3d::SolidMeshBooleanOperation operation(&firstMesh, &secondMesh);
    if (!operation.combine())
        throw std::runtime_error("Intersecting ownership fixture failed");
    std::vector<std::vector<size_t>> triangles;
    std::vector<dust3d::SolidMeshBooleanOperation::TriangleSource> sources;
    if (mode == 2)
        operation.fetchIntersect(triangles, &sources);
    else if (difference)
        operation.fetchDiff(triangles, &sources);
    else
        operation.fetchUnion(triangles, &sources);
    verifyTriangleOwnership(first, second, operation.resultVertices(), triangles, sources, difference);
    if (mode == 2)
        return;
    dust3d::MeshCombiner::Mesh firstCombined(first.vertices, first.triangles);
    dust3d::MeshCombiner::Mesh secondCombined(second.vertices, second.triangles);
    std::vector<dust3d::MeshCombiner::TriangleSource> combinedSources;
    std::vector<std::pair<dust3d::MeshCombiner::Source, size_t>> vertexSources;
    std::unique_ptr<dust3d::MeshCombiner::Mesh> combined(dust3d::MeshCombiner::combine(firstCombined, secondCombined,
        difference ? dust3d::MeshCombiner::Method::Diff : dust3d::MeshCombiner::Method::Union, &vertexSources, &combinedSources));
    if (!combined || combinedSources.size() != sources.size())
        throw std::runtime_error("MeshCombiner discarded exact triangle identity");
    for (size_t index = 0; index < sources.size(); ++index) {
        const auto& actual = combinedSources[index];
        const auto& expected = sources[index];
        if ((actual.source == dust3d::MeshCombiner::Source::First) != expected.isFirst
            || actual.triangleIndex != expected.triangleIndex || actual.isReversed != expected.isReversed)
            throw std::runtime_error("MeshCombiner changed Boolean triangle identity");
    }
    std::vector<dust3d::Vector3> combinedVertices;
    std::vector<std::vector<size_t>> combinedFaces;
    combined->fetch(combinedVertices, combinedFaces);
    dust3d::MeshRecombiner recombiner;
    recombiner.setVertices(&combinedVertices, &vertexSources);
    recombiner.setFaces(&combinedFaces);
    if (!recombiner.recombine())
        throw std::runtime_error("Ownership fixture recombination failed");
    const auto& regeneratedFaces = recombiner.regeneratedFaces();
    const auto& regeneratedVertices = recombiner.regeneratedVertices();
    const auto& regeneratedSources = recombiner.regeneratedFaceSources();
    if (regeneratedSources.size() != regeneratedFaces.size())
        throw std::runtime_error("Recombiner discarded face identity alignment");
    size_t retainedCount = 0;
    for (size_t index = 0; index < regeneratedFaces.size(); ++index) {
        if (!regeneratedSources[index])
            continue;
        ++retainedCount;
        const auto& original = combinedFaces.at(*regeneratedSources[index]);
        const auto& regenerated = regeneratedFaces[index];
        if (original.size() != regenerated.size())
            throw std::runtime_error("Retained source face changed corner count");
        for (size_t corner = 0; corner < original.size(); ++corner) {
            if ((combinedVertices.at(original[corner]) - regeneratedVertices.at(regenerated[corner])).length() > 1e-9)
                throw std::runtime_error("Recombiner source refers to a different face");
        }
    }
    if (!retainedCount)
        throw std::runtime_error("Recombiner fixture exercised no retained faces");
}

size_t verifyCachedMeshTriangleOwnership(bool difference, bool recombine, bool hasOwnerAliases = false)
{
    auto first = box(0, 0, 1);
    auto second = box(0, 0.4, 1.4);
    for (auto& vertex : second.vertices)
        vertex = vertex + dust3d::Vector3(0, 0.2, 0.3);
    dust3d::MeshState firstState(first.vertices, first.triangles);
    dust3d::MeshState secondState(second.vertices, second.triangles);
    const std::string firstOwner("{11111111-1111-4111-8111-111111111111}");
    const std::string secondOwner = hasOwnerAliases ? firstOwner.substr(1, 36) : "{22222222-2222-4222-8222-222222222222}";
    firstState.triangleComponentKeys.assign(first.triangles.size(), firstOwner);
    firstState.triangleModelKeys.assign(first.triangles.size(), "model-A");
    secondState.triangleModelKeys.assign(second.triangles.size(), "model-B");
    secondState.triangleComponentKeys.assign(second.triangles.size(), secondOwner);
    for (const auto& face : first.triangles) {
        std::array<dust3d::Color, 3> colors;
        for (size_t corner = 0; corner < 3; ++corner)
            colors[corner] = dust3d::Color(first.vertices[face[corner]].x(), 0, 0);
        firstState.triangleVertexColors.push_back(colors);
        std::array<dust3d::Vector2, 3> uvs;
        for (size_t corner = 0; corner < 3; ++corner) {
            const auto& position = first.vertices[face[corner]];
            uvs[corner] = dust3d::Vector2(position.x() * 2 - 1, position.z() * 3);
        }
        firstState.triangleCornerUvs.push_back(uvs);
    }
    for (const auto& face : second.triangles) {
        std::array<dust3d::Color, 3> colors;
        for (size_t corner = 0; corner < 3; ++corner)
            colors[corner] = dust3d::Color(0, second.vertices[face[corner]].x() - .4, 0);
        secondState.triangleVertexColors.push_back(colors);
        std::array<dust3d::Vector2, 3> uvs;
        for (size_t corner = 0; corner < 3; ++corner) {
            const auto& position = second.vertices[face[corner]];
            uvs[corner] = dust3d::Vector2(position.x() * 2 + 4, position.z() * 3 - 2);
        }
        secondState.triangleCornerUvs.push_back(uvs);
    }
    auto combined = dust3d::MeshState::combine(firstState, secondState,
        difference ? dust3d::MeshCombiner::Method::Diff : dust3d::MeshCombiner::Method::Union, recombine);
    if (!combined || combined->isNull())
        throw std::runtime_error("Cached mesh ownership fixture failed");
    dust3d::MeshState copy(*combined);
    std::vector<dust3d::Vector3> vertices;
    std::vector<std::vector<size_t>> faces;
    copy.fetch(vertices, faces);
    if (copy.triangleComponentKeys != combined->triangleComponentKeys || copy.triangleComponentKeys.size() != faces.size())
        throw std::runtime_error("Cached mesh copy lost triangle ownership");
    if (copy.triangleVertexColors.size() != faces.size())
        throw std::runtime_error("Cached mesh copy lost corner color alignment");
    if (copy.triangleCornerUvs != combined->triangleCornerUvs || copy.triangleCornerUvs.size() != faces.size()
        || copy.triangleModelKeys != combined->triangleModelKeys || copy.triangleModelKeys.size() != faces.size())
        throw std::runtime_error("Cached mesh copy lost corner UV alignment");
    size_t bridgeCount = 0;
    size_t firstCount = 0;
    size_t secondCount = 0;
    for (size_t index = 0; index < faces.size(); ++index) {
        const auto& owner = copy.triangleComponentKeys[index];
        if (owner.empty()) {
            ++bridgeCount;
            if (!copy.triangleModelKeys.at(index).empty())
                throw std::runtime_error("Generated bridge invented GLB model ownership");
            if (copy.triangleVertexColors[index] || copy.triangleCornerUvs[index])
                throw std::runtime_error("A generated bridge invented source corner attributes");
            continue;
        }
        if (copy.triangleModelKeys.at(index) != (owner == firstOwner ? "model-A" : "model-B"))
            throw std::runtime_error("Boolean face lost exact source model ownership");
        if (!copy.triangleVertexColors[index] || !copy.triangleCornerUvs[index])
            throw std::runtime_error("A retained Boolean face lost its corner attributes");
        for (size_t corner = 0; corner < 3; ++corner) {
            const auto& position = vertices.at(faces[index].at(corner));
            const auto& color = (*copy.triangleVertexColors[index])[corner];
            const auto& uv = (*copy.triangleCornerUvs[index])[corner];
            const double expectedU = position.x() * 2 + (owner == firstOwner ? -1 : 4);
            const double expectedV = position.z() * 3 + (owner == firstOwner ? 0 : -2);
            if (std::abs(uv.x() - expectedU) > 1e-6 || std::abs(uv.y() - expectedV) > 1e-6)
                throw std::runtime_error("Boolean clipping/cached copying changed source corner UVs");
            const double red = owner == firstOwner ? position.x() : 0;
            const double green = owner == secondOwner ? position.x() - .4 : 0;
            if (std::abs(color.r() - red) > 1e-6 || std::abs(color.g() - green) > 1e-6 || color.b() != 0)
                throw std::runtime_error("Boolean clipping/cached copying changed the source color gradient");
        }
        const auto& input = owner == firstOwner ? first : second;
        if (owner == firstOwner)
            ++firstCount;
        else if (owner == secondOwner)
            ++secondCount;
        else
            throw std::runtime_error("Cached mesh invented an owner");
        bool isSourcePlane = false;
        for (const auto& inputFace : input.triangles) {
            const auto& a = input.vertices[inputFace[0]];
            auto normal = dust3d::Vector3::crossProduct(input.vertices[inputFace[1]] - a, input.vertices[inputFace[2]] - a).normalized();
            bool matches = true;
            for (auto vertex : faces[index])
                matches = matches && std::abs(dust3d::Vector3::dotProduct(vertices[vertex] - a, normal)) < 1e-7;
            isSourcePlane = isSourcePlane || matches;
        }
        if (!isSourcePlane)
            throw std::runtime_error("Cached output face inherited an unrelated owner");
    }
    if (!firstCount || !secondCount)
        throw std::runtime_error("Cached mesh ownership fixture lost an input");
    return bridgeCount;
}

void verifyUvOnlyAndMixedProceduralFaces()
{
    const auto first = box(0, 0, 1);
    const auto second = box(0, 2, 3);
    dust3d::MeshState firstState(first.vertices, first.triangles);
    dust3d::MeshState secondState(second.vertices, second.triangles);
    for (const auto& face : first.triangles) {
        std::array<dust3d::Vector2, 3> uvs;
        for (size_t corner = 0; corner < 3; ++corner) {
            const auto& position = first.vertices[face[corner]];
            uvs[corner] = dust3d::Vector2(position.x() * 2 - 1, position.z() * 3);
        }
        firstState.triangleCornerUvs.push_back(uvs);
    }
    auto output = dust3d::MeshState::combine(firstState, secondState, dust3d::MeshCombiner::Method::Union, false);
    if (!output || output->isNull())
        throw std::runtime_error("UV-only mixed fixture failed");
    dust3d::MeshState copy(*output);
    std::vector<dust3d::Vector3> vertices;
    std::vector<std::vector<size_t>> faces;
    copy.fetch(vertices, faces);
    if (!copy.triangleComponentKeys.empty() || !copy.triangleVertexColors.empty()
        || copy.triangleCornerUvs.size() != faces.size())
        throw std::runtime_error("UV-only propagation requires neither colors nor owner labels");
    size_t mapped = 0, unmapped = 0;
    for (size_t index = 0; index < faces.size(); ++index) {
        const bool hasImportedUv = vertices.at(faces[index][0]).x() < 1.5;
        if (copy.triangleCornerUvs[index].has_value() != hasImportedUv)
            throw std::runtime_error("Procedural faces inherited imported UVs or imported faces lost them");
        if (!hasImportedUv) {
            ++unmapped;
            continue;
        }
        ++mapped;
        for (size_t corner = 0; corner < 3; ++corner) {
            const auto& position = vertices.at(faces[index][corner]);
            const auto& uv = (*copy.triangleCornerUvs[index])[corner];
            if (std::abs(uv.x() - (position.x() * 2 - 1)) > 1e-9 || std::abs(uv.y() - position.z() * 3) > 1e-9)
                throw std::runtime_error("UV-only copy changed source coordinates");
        }
    }
    if (mapped != first.triangles.size() || unmapped != second.triangles.size())
        throw std::runtime_error("UV-only fixture failed to exercise both mapped and unmapped triangles");
}

}

int main()
{
    try {
        verifyUvOnlyAndMixedProceduralFaces();
        for (size_t axis = 0; axis < 3; ++axis) {
            verifyThinSolidAcrossZero(axis, 0.000009);
            verifyThinSolidAcrossZero(axis, 0.000001);
        }
        verifyLargeIntersectingSolids(false);
        verifyLargeIntersectingSolids(true);
        verifyBooleanTriangleOwnership(0);
        verifyBooleanTriangleOwnership(1);
        verifyBooleanTriangleOwnership(2);
        size_t generatedBridges = 0;
        for (bool difference : { false, true }) {
            for (bool recombine : { false, true }) {
                generatedBridges += verifyCachedMeshTriangleOwnership(difference, recombine);
                generatedBridges += verifyCachedMeshTriangleOwnership(difference, recombine, true);
            }
        }
        if (!generatedBridges)
            throw std::runtime_error("UV propagation fixtures exercised no generated bridges");
        struct CapCase {
            const char* description;
            double bottom;
            double top;
            double intersection;
        };
        const CapCase capCases[] = {
            { "Displaced caps", 0.2, 1.2, 0.336 },
            { "One coplanar cap", 0.0, 1.2, 0.42 },
            { "Two coplanar caps", 0.0, 1.0, 0.42 },
        };
        bool failed = false;
        for (const auto& fixture : capCases) {
            try {
                verifyOverlappingBoxes(fixture.bottom, fixture.top, fixture.intersection);
                std::cout << fixture.description << ": passed\n";
            } catch (const std::exception& error) {
                std::cerr << fixture.description << ": " << error.what() << '\n';
                failed = true;
            }
        }
        for (bool oblique : { false, true }) {
            for (double offset : { 0.2, 0.0, -0.9 })
                verifyConcavePrisms(offset, oblique);
        }
        verifyTiltedConcavePrisms();
        verifyClosedUnionSurvivesOpenDifference();
        return failed ? 1 : 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
