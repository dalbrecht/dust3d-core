// SPDX-License-Identifier: MIT
// Positive caller-owned mixed input. No fixture reader/writer, catalog or resource probes.
#include "GenerationPipeline.h"
#include "ImportedModels.h"
#include "ObjDocument.h"
#include <Dust3DBridge.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <locale>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace dust3d;
using namespace dust3d::native;
void require(bool condition, const std::string& cause)
{
    if (!condition)
        throw std::runtime_error(cause);
}
void appendWord(std::vector<uint8_t>& bytes, uint32_t value)
{
    for (unsigned int shift : { 0u, 8u, 16u, 24u })
        bytes.push_back(static_cast<uint8_t>((value >> shift) & 0xff));
}
void appendFloat(std::vector<uint8_t>& bytes, float value)
{
    static_assert(sizeof(float) == sizeof(uint32_t));
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    appendWord(bytes, bits);
}
std::vector<uint8_t> makeGlb(std::string json, const std::vector<uint8_t>& binary)
{
    while (json.size() % 4)
        json.push_back(' ');
    std::vector<uint8_t> glb;
    appendWord(glb, 0x46546c67);
    appendWord(glb, 2);
    appendWord(glb, static_cast<uint32_t>(28 + json.size() + binary.size()));
    appendWord(glb, static_cast<uint32_t>(json.size()));
    appendWord(glb, 0x4e4f534a);
    glb.insert(glb.end(), json.begin(), json.end());
    appendWord(glb, static_cast<uint32_t>(binary.size()));
    appendWord(glb, 0x004e4942);
    glb.insert(glb.end(), binary.begin(), binary.end());
    return glb;
}
std::vector<uint8_t> blueTriangleGlb(bool unusedOutlier)
{
    std::vector<uint8_t> binary;
    for (float value : { -.5f, 0.f, 0.f, .5f, 1.f, 0.f, 0.f, .5f, .5f })
        appendFloat(binary, value);
    if (unusedOutlier)
        for (float value : { 100.f, 25.f, 5.f })
            appendFloat(binary, value);
    for (float value : { 0.f, 0.f, 1.f, 0.f, .5f, 1.f })
        appendFloat(binary, value);

    std::string json;
    if (unusedOutlier) {
        appendFloat(binary, 0.f);
        appendFloat(binary, 0.f);
        binary.insert(binary.end(), { 0, 0, 1, 0, 2, 0, 0, 0 });
        json = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":88}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":32},{"buffer":0,"byteOffset":80,"byteLength":6}],"accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[-0.5,0,0],"max":[100,25,5]},{"bufferView":1,"componentType":5126,"count":4,"type":"VEC2"},{"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2,"material":0}]}],"materials":[{"pbrMetallicRoughness":{"baseColorFactor":[0,0,1,1]}}]})";
    } else {
        json = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":60}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[-0.5,0,0],"max":[0.5,1,0.5]},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"material":0}]}],"materials":[{"pbrMetallicRoughness":{"baseColorFactor":[0,0,1,1]}}]})";
    }
    const auto glb = makeGlb(std::move(json), binary);
    require(unusedOutlier ? glb.size() < 1024 : glb.size() == 580, "Synthetic GLB must remain bounded");
    return glb;
}
std::vector<uint8_t> mixedArchive(bool unusedOutlier = false)
{
    const std::string imported = "{00000100-0000-4000-8000-000000000100}";
    const std::string model = "{00000300-0000-4000-8000-000000000300}";
    const std::string procedural = "{00000101-0000-4000-8000-000000000101}";
    const std::string xml = "<canvas originX='.5' originY='.5' originZ='.5'><nodes>"
                            "<node id='{00001000-0000-4000-8000-000000001000}' partId='"
        + imported + "' x='.5' y='.2' z='.5' radius='.15'/>"
                     "<node id='{00001001-0000-4000-8000-000000001001}' partId='"
        + imported + "' x='.5' y='.8' z='.5' radius='.15'/>"
                     "<node id='{00001002-0000-4000-8000-000000001002}' partId='"
        + procedural + "' x='2' y='.2' z='.5' radius='.15'/>"
                       "<node id='{00001003-0000-4000-8000-000000001003}' partId='"
        + procedural + "' x='2' y='.8' z='.5' radius='.15'/>"
                       "</nodes><edges>"
                       "<edge id='{00002000-0000-4000-8000-000000002000}' partId='"
        + imported + "' from='{00001000-0000-4000-8000-000000001000}' to='{00001001-0000-4000-8000-000000001001}'/>"
                     "<edge id='{00002001-0000-4000-8000-000000002001}' partId='"
        + procedural + "' from='{00001002-0000-4000-8000-000000001002}' to='{00001003-0000-4000-8000-000000001003}'/>"
                       "</edges><parts><part id='"
        + imported + "' target='ImportedModel' importedModelId='" + model + "' interpolated='false'/>"
                                                                            "<part id='"
        + procedural + "' interpolated='false'/></parts><components>"
                       "<component id='{00000200-0000-4000-8000-000000000200}' linkDataType='partId' linkData='"
        + imported + "' combineMode='Uncombined'/>"
                     "<component id='{00000201-0000-4000-8000-000000000201}' linkDataType='partId' linkData='"
        + procedural + "' color='#ff0000' combineMode='Uncombined'/>"
                       "</components></canvas>";
    const auto glb = blueTriangleGlb(unusedOutlier);
    const std::string prefix = "DUST3D 1.0 xml ";
    const std::string header = "<ds3><model name='model.xml' offset='0' size='" + std::to_string(xml.size())
        + "'/><asset name='models/" + model + ".glb' offset='" + std::to_string(xml.size())
        + "' size='" + std::to_string(glb.size()) + "'/></ds3>";
    std::ostringstream text;
    text << prefix << std::setfill('0') << std::setw(10) << prefix.size() + 12 + header.size() << "\r\n"
         << header << xml;
    const auto envelope = text.str();
    std::vector<uint8_t> archive(envelope.begin(), envelope.end());
    archive.insert(archive.end(), glb.begin(), glb.end());
    require(xml.size() == 1580 && (unusedOutlier ? archive.size() < 4096 : archive.size() == 2336), "Mixed archive must remain bounded");
    return archive;
}

struct ParsedObj {
    std::vector<Vector3> vertices;
    std::vector<std::vector<size_t>> faces;
};
ParsedObj parse(const uint8_t* bytes, size_t count)
{
    require(bytes && count, "OBJ output must be nonempty");
    ParsedObj output;
    std::istringstream input(std::string(reinterpret_cast<const char*>(bytes), count));
    input.imbue(std::locale::classic());
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream row(line);
        row.imbue(std::locale::classic());
        std::string kind;
        require(bool(row >> kind), "Empty OBJ record");
        if (kind == "#")
            continue;
        if (kind == "v") {
            double x, y, z;
            require(bool(row >> x >> y >> z) && std::isfinite(x) && std::isfinite(y) && std::isfinite(z), "OBJ positions must be finite doubles");
            std::string extra;
            require(!(row >> extra), "Position must contain exactly three axes");
            output.vertices.emplace_back(x, y, z);
        } else if (kind == "f") {
            std::vector<size_t> face;
            std::string token;
            while (row >> token) {
                require(token.find_first_not_of("0123456789") == std::string::npos, "Original OBJ indices must contain no UV/normal references");
                const auto index = std::stoull(token);
                require(index && index <= output.vertices.size(), "OBJ index must be valid and one-based");
                face.push_back(static_cast<size_t>(index - 1));
            }
            require(face.size() == 3 || face.size() == 4, "Original triangle/quad arity must survive");
            output.faces.push_back(std::move(face));
        } else
            throw std::runtime_error("Geometry-only Qt OBJ must not gain attribute or grouping records");
    }
    return output;
}
void compare(const ParsedObj& parsed, const Object& source)
{
    require(parsed.vertices.size() == source.vertices.size(), "OBJ must retain all original positions");
    require(parsed.faces == source.triangleAndQuads, "Original face indices, arity, winding and order must match");
    for (size_t vertex = 0; vertex < parsed.vertices.size(); ++vertex)
        for (size_t axis = 0; axis < 3; ++axis)
            require(parsed.vertices[vertex][axis] == source.vertices[vertex][axis], "OBJ axes/double positions must round-trip exactly");
}
void pureOriginalPolygons()
{
    Object source;
    source.vertices = { { -1.25, 0, 0 }, { 1000000.123456789, 0, 0 }, { 2.5, 3, 0 }, { -1.25, 3, 0 }, { 0, 0, -4 } };
    source.triangleAndQuads = { { 0, 1, 2, 3 }, { 0, 3, 4 } };
    const auto output = encodeObjDocument(source);
    compare(parse(output.bytes().data(), output.bytes().size()), source);
}
std::unique_ptr<Object> referenceObject(const std::vector<uint8_t>& archive, bool generateNormals = true)
{
    std::lock_guard<std::mutex> lock(engineMutex());
    std::string warning;
    ImportedModels imports;
    auto snapshot = readDocument(archive.data(), archive.size(), warning, nullptr, &imports);
    MeshGenerator generator(snapshot.release());
    generator.setImportedModelData(imports.takeGeometry());
    generator.setGenerateNormals(generateNormals);
    generator.generate();
    require(generator.isSuccessful(), "Bounded mixed reference generation must succeed");
    std::unique_ptr<Object> object(generator.takeObject());
    require(object && !object->vertices.empty() && object->vertices.size() <= 128 && object->triangleAndQuads.size() <= 128, "Reference must remain bounded and nonempty");
    require(std::find(object->triangleModelKeys.begin(), object->triangleModelKeys.end(), "{00000300-0000-4000-8000-000000000300}") != object->triangleModelKeys.end(), "Reference must contain the actual imported source");
    require(std::find(object->triangleComponentKeys.begin(), object->triangleComponentKeys.end(), "{00000201-0000-4000-8000-000000000201}") != object->triangleComponentKeys.end(), "Reference must contain the actual procedural source");
    return object;
}
void mixedOriginalGeometry()
{
    auto archive = mixedArchive();
    Dust3DError error {};
    Dust3DObjExportOptions options {};
    options.struct_size = sizeof(options);
    options.maximum_output_payload_bytes = 1024 * 1024;
    using Owner = std::unique_ptr<Dust3DObjExport, decltype(&dust3d_obj_export_destroy)>;
    Owner output(dust3d_obj_export_load(archive.data(), archive.size(), &options, &error), dust3d_obj_export_destroy);
    require(output && error.status == DUST3D_STATUS_OK, std::string("Original mixed OBJ must support imported geometry: ") + error.message);
    const auto count = dust3d_obj_export_byte_count(output.get());
    const auto* bytes = dust3d_obj_export_bytes(output.get());
    require(bytes && count && count <= 1024 * 1024, "Bounded OBJ bytes must be independently owned");
    const std::vector<uint8_t> copy(bytes, bytes + count);
    const std::string warning = dust3d_obj_export_warning(output.get());
    require(warning == "OBJ contains geometry only. Materials, textures, and procedural surface details are omitted.",
        "OBJ must describe omitted imported materials without a preview warning");
    auto reference = referenceObject(archive);
    const auto parsed = parse(bytes, count);
    compare(parsed, *reference);
    require(std::any_of(parsed.faces.begin(), parsed.faces.end(), [](const auto& face) { return face.size() == 4; }), "Mixed source must retain procedural original quads");
    require(std::any_of(parsed.vertices.begin(), parsed.vertices.end(), [](const auto& vertex) {
        return double(float(vertex.x())) != vertex.x() || double(float(vertex.y())) != vertex.y() || double(float(vertex.z())) != vertex.z();
    }),
        "Mixed case must discriminate original doubles from float preview reconstruction");
    Owner later(dust3d_obj_export_load(archive.data(), archive.size(), &options, &error), dust3d_obj_export_destroy);
    require(later && error.status == DUST3D_STATUS_OK, "Later independent export must succeed");
    later.reset();
    reference.reset();
    std::vector<uint8_t>().swap(archive);
    require(dust3d_obj_export_byte_count(output.get()) == copy.size()
            && std::equal(copy.begin(), copy.end(), dust3d_obj_export_bytes(output.get()))
            && warning == dust3d_obj_export_warning(output.get()),
        "Archive/reference/later-owner release must not invalidate the first output");
    output.reset();
    require(!parse(copy.data(), copy.size()).faces.empty(), "Caller copy must outlive all native owners");
    std::cout << "Mixed original OBJ vertices=" << parsed.vertices.size() << " polygons=" << parsed.faces.size() << " bytes=" << copy.size() << '\n';
}
void unusedImportedVerticesDoNotAffectDeformation()
{
    const auto archive = mixedArchive(true);
    const auto preview = referenceObject(archive);
    const auto previewWithoutOutlier = referenceObject(mixedArchive());
    require(preview->vertices.size() == previewWithoutOutlier->vertices.size()
            && std::equal(preview->vertices.begin(), preview->vertices.end(), previewWithoutOutlier->vertices.begin(),
                [](const auto& first, const auto& second) {
                    return first.x() == second.x() && first.y() == second.y() && first.z() == second.z();
                }),
        "Preview ignores unused indexed positions without normals");

    const auto geometryOnly = referenceObject(archive, false);
    require(preview->triangleVertexNormals() != nullptr, "Renderable geometry still needs corner normals");
    require(geometryOnly->triangleNormals.empty() && geometryOnly->triangleVertexNormals() == nullptr,
        "Geometry-only generation must skip both face normals and smoothing");
    require(geometryOnly->triangleAndQuads == preview->triangleAndQuads,
        "Skipping normal preparation must preserve geometry");

    Dust3DObjExportOptions options {};
    options.struct_size = sizeof(options);
    Dust3DError error {};
    std::unique_ptr<Dust3DObjExport, decltype(&dust3d_obj_export_destroy)> output(
        dust3d_obj_export_load(archive.data(), archive.size(), &options, &error), dust3d_obj_export_destroy);
    require(output && error.status == DUST3D_STATUS_OK, error.message);
    compare(parse(dust3d_obj_export_bytes(output.get()), dust3d_obj_export_byte_count(output.get())), *preview);
}
void sharedSourceIndicesSurvivePrimitiveBoundaries()
{
    std::vector<uint8_t> binary;
    for (float value : { 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 1.f, 0.f })
        appendFloat(binary, value);
    binary.insert(binary.end(), { 0, 0, 1, 0, 2, 0, 0, 0, 0, 0, 2, 0, 3, 0, 0, 0 });
    const auto glb = makeGlb(
        R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":64}],"bufferViews":[{"buffer":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":6},{"buffer":0,"byteOffset":56,"byteLength":6}],"accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"},{"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1},{"attributes":{"POSITION":0},"indices":2}]}]})",
        binary);
    const auto asset = readGlb(glb.data(), glb.size(), GlbGeometryMode::originalIndexed);
    require(asset.model.vertices.size() == 4 && asset.model.faces.size() == 2,
        "Primitives sharing a position accessor must retain four source vertices");
    require(asset.model.faces[0][0] == asset.model.faces[1][0] && asset.model.faces[0][2] == asset.model.faces[1][1],
        "The two primitives must share the same edge indices");
}

void repeatedPartValidationIsCharged()
{
    constexpr size_t vertexCount = 250000;
    const auto asset = [&](size_t primitiveCount) {
        std::vector<uint8_t> binary;
        for (float value : { 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f, 0.f })
            appendFloat(binary, value);
        binary.resize(vertexCount * 16);
        binary.insert(binary.end(), { 0, 0, 1, 0, 2, 0, 0, 0 });
        const auto rows = std::to_string(vertexCount);
        const auto positionBytes = std::to_string(vertexCount * 12);
        const auto partBytes = std::to_string(vertexCount * 4);
        const auto attributeBytes = std::to_string(vertexCount * 16);
        std::string primitives;
        for (size_t i = 0; i < primitiveCount; ++i)
            primitives += std::string(i ? "," : "") + R"({"attributes":{"POSITION":0,"_PART":1},"indices":2})";
        const auto json = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":)" + std::to_string(binary.size())
            + R"(}],"bufferViews":[{"buffer":0,"byteLength":)" + positionBytes
            + R"(},{"buffer":0,"byteOffset":)" + positionBytes + R"(,"byteLength":)" + partBytes
            + R"(},{"buffer":0,"byteOffset":)" + attributeBytes
            + R"(,"byteLength":6}],"accessors":[{"bufferView":0,"componentType":5126,"count":)" + rows
            + R"(,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5126,"count":)" + rows
            + R"(,"type":"SCALAR"},{"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}],"meshes":[{"extras":{"dust3dParts":[{"id":"a","name":"A"}]},"primitives":[)"
            + primitives + "]}]}";
        const auto glb = makeGlb(json, binary);
        return readGlb(glb.data(), glb.size(), GlbGeometryMode::originalIndexed);
    };
    require(asset(8).model.faces.size() == 8, "Part validation within the budget must succeed");
    std::string message;
    try {
        asset(9);
    } catch (const std::exception& error) {
        message = error.what();
    }
    require(message.find("attribute decoding exceeds budget") != std::string::npos,
        "Repeated part validation must count against the attribute budget");
}

void unusedArchiveImagesRetainAnExportWarning()
{
    const std::string partId = "{10000000-0000-4000-8000-000000000001}";
    const auto xml = "<canvas originX='0' originY='0' originZ='0'><nodes><node id='{10000000-0000-4000-8000-000000000002}' partId='" + partId
        + "' x='.5' y='.5' z='.5' radius='.2'/></nodes><edges/><parts><part id='" + partId
        + "'/></parts><components><component id='{10000000-0000-4000-8000-000000000003}' linkDataType='partId' linkData='"
        + partId + "' combineMode='Uncombined'/></components></canvas>";
    const std::string prefix = "DUST3D 1.0 xml ";
    const auto header = "<ds3><model name='model.xml' offset='0' size='" + std::to_string(xml.size())
        + "'/><asset name='images/unused.png' offset='" + std::to_string(xml.size()) + "' size='1'/></ds3>";
    std::ostringstream text;
    text << prefix << std::setfill('0') << std::setw(10) << prefix.size() + 12 + header.size() << "\r\n"
         << header << xml << 'x';
    const auto archive = text.str();
    Dust3DObjExportOptions options {};
    options.struct_size = sizeof(options);
    Dust3DError error {};
    std::unique_ptr<Dust3DObjExport, decltype(&dust3d_obj_export_destroy)> output(
        dust3d_obj_export_load(reinterpret_cast<const uint8_t*>(archive.data()), archive.size(), &options, &error),
        dust3d_obj_export_destroy);
    require(output && error.status == DUST3D_STATUS_OK, error.message);
    require(std::string(dust3d_obj_export_warning(output.get())).find("Materials, textures") != std::string::npos,
        "OBJ must report omitted archived images without a preview diagnostic");
}
void indexedImportedGeometry(const char* filename)
{
    std::ifstream input(filename, std::ios::binary);
    require(bool(input), "The checked-in ImportedSurface fixture must be readable");
    const std::vector<uint8_t> archive(std::istreambuf_iterator<char>(input), {});
    require(archive.size() == 2389, "The positive ImportedSurface fixture must remain bounded");
    {
        std::lock_guard<std::mutex> lock(engineMutex());
        std::string warning;
        ImportedModels preview;
        const auto snapshot = readDocument(archive.data(), archive.size(), warning, nullptr, &preview);
        require(warning.find("Imported geometry preview:") != std::string::npos,
            "Preview must retain its existing imported material diagnostic");
        const auto geometry = preview.takeGeometry();
        require(geometry.size() == 1, "Preview must contain one imported mesh");
        const auto& model = geometry.begin()->second;
        require(model.vertices.size() == 12 && model.vertexNormals.size() == 12,
            "Preview must retain its flat-normal corner expansion");
    }
    Dust3DObjExportOptions options {};
    options.struct_size = sizeof(options);
    options.maximum_output_payload_bytes = 1024 * 1024;
    Dust3DError error {};
    std::unique_ptr<Dust3DObjExport, decltype(&dust3d_obj_export_destroy)> output(
        dust3d_obj_export_load(archive.data(), archive.size(), &options, &error), dust3d_obj_export_destroy);
    require(output && error.status == DUST3D_STATUS_OK, error.message);
    const auto parsed = parse(dust3d_obj_export_bytes(output.get()), dust3d_obj_export_byte_count(output.get()));
    require(parsed.vertices.size() == 4 && parsed.faces.size() == 4,
        "Geometry-only OBJ must retain four shared indexed vertices and four faces");
    std::map<std::pair<size_t, size_t>, size_t> incidences;
    for (const auto& face : parsed.faces) {
        require(face.size() == 3, "ImportedSurface must contain only triangles");
        for (size_t i = 0; i < face.size(); ++i) {
            const auto edge = std::minmax(face[i], face[(i + 1) % face.size()]);
            ++incidences[{ edge.first, edge.second }];
        }
    }
    require(incidences.size() == 6 && std::all_of(incidences.begin(), incidences.end(), [](const auto& edge) { return edge.second == 2; }), "ImportedSurface must retain its closed indexed topology");
}
}
int main(int argc, char** argv)
{
    try {
        require(argc == 2 || argc == 3, "Choose an audited OBJ scenario");
        const std::string scenario = argv[1];
        if (scenario == "pure")
            pureOriginalPolygons();
        else if (scenario == "mixed")
            mixedOriginalGeometry();
        else if (scenario == "unused") {
            unusedImportedVerticesDoNotAffectDeformation();
            sharedSourceIndicesSurvivePrimitiveBoundaries();
            repeatedPartValidationIsCharged();
            unusedArchiveImagesRetainAnExportWarning();
        } else if (scenario == "indexed" && argc == 3)
            indexedImportedGeometry(argv[2]);
        else
            throw std::runtime_error("Unknown OBJ scenario");
    } catch (const std::exception& cause) {
        std::cerr << cause.what() << '\n';
        return 1;
    }
}
