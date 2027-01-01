#include "DocumentXmlPreflight.h"
#include "EngineInternal.h"
#include "ImportedModels.h"
#include "SnapshotReferences.h"
#include <algorithm>
#include <charconv>
#include <dust3d/base/ds3_file.h>
#include <dust3d/base/snapshot_xml.h>
#include <rapidxml.hpp>
#include <set>
#include <sstream>
#include <string_view>

namespace dust3d {
namespace native {

    namespace {
        constexpr size_t maximumHeaderSize = 1024 * 1024;
        constexpr size_t maximumModelSize = 16 * 1024 * 1024;

        size_t parseSize(const std::string& text)
        {
            size_t value = 0;
            auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
            if (text.empty() || parsed.ec != std::errc() || parsed.ptr != text.data() + text.size())
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The document has an invalid archive offset or size.");
            return value;
        }

        std::string requiredAttribute(rapidxml::xml_node<>* node, const char* name)
        {
            auto* attribute = node->first_attribute(name);
            if (!attribute || !attribute->value_size())
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "An archive item is missing a required attribute.");
            return std::string(attribute->value(), attribute->value_size());
        }

        void validateXmlEnvelope(std::string_view xml)
        {
            switch (inspectDocumentXmlEnvelope(xml)) {
            case DocumentXmlError::None:
                return;
            case DocumentXmlError::EmbeddedNul:
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Embedded NUL bytes are not allowed in document XML.");
            case DocumentXmlError::UnterminatedSpecial:
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Unterminated XML declaration or comment.");
            case DocumentXmlError::UnsupportedDeclaration:
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "DTD declarations are not supported in .ds3 documents.");
            case DocumentXmlError::UnterminatedElement:
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Unterminated XML element.");
            case DocumentXmlError::Unbalanced:
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Unbalanced XML elements.");
            case DocumentXmlError::DepthLimit:
                throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "The document exceeds the XML nesting limit (128).");
            case DocumentXmlError::InvalidNumericReference:
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The document XML has an invalid numeric character reference.");
            }
        }

        struct AnimationSelection {
            std::string rigType;
            std::map<std::string_view, size_t> indexes;
            std::vector<std::map<std::string, std::string>> records;
        };

        void selectAnimationMetadata(rapidxml::xml_node<>* canvas, AnimationSelection& selection)
        {
            if (auto* rigType = canvas->first_attribute("rigType")) {
                if (rigType->next_attribute("rigType") || rigType->value_size() > 32)
                    throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Invalid authored animation rig type.");
                selection.rigType.assign(rigType->value(), rigType->value_size());
            }
            auto* section = canvas->first_node("animations");
            if (!section || section->next_sibling("animations"))
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Expected exactly one animation container.");
            std::set<std::string> ids;
            for (auto* row = section->first_node(); row; row = row->next_sibling()) {
                if (row->type() != rapidxml::node_element
                    || std::string_view(row->name(), row->name_size()) != "animation")
                    throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Invalid animation record.");
                const auto id = requiredAttribute(row, "id");
                if (id.size() > 1024 || id.find('\0') != std::string::npos || !ids.insert(id).second)
                    throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Invalid or duplicate animation identity.");
                if (ids.size() > 10000)
                    throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "The document exceeds the animation record limit.");
                const auto selected = selection.indexes.find(id);
                if (selected == selection.indexes.end())
                    continue;
                auto& fields = selection.records[selected->second];
                for (auto* field = row->first_attribute(); field; field = field->next_attribute()) {
                    if (!fields.emplace(std::string(field->name(), field->name_size()),
                                   std::string(field->value(), field->value_size()))
                             .second)
                        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Duplicate selected animation attribute.");
                }
            }
            if (std::any_of(selection.records.begin(), selection.records.end(), [](const auto& fields) { return fields.empty(); }))
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "A selected animation is missing.");
        }

        // The XML envelope has already bounded recursion depth.
        void validateUniqueAttributes(const rapidxml::xml_node<>& element)
        {
            std::set<std::string_view> names;
            for (auto* attribute = element.first_attribute(); attribute; attribute = attribute->next_attribute()) {
                if (!names.emplace(attribute->name(), attribute->name_size()).second)
                    throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The model contains duplicate attributes.");
            }
            for (auto* child = element.first_node(); child; child = child->next_sibling()) {
                if (child->type() == rapidxml::node_element)
                    validateUniqueAttributes(*child);
            }
        }

        void validateModelXml(std::vector<uint8_t>& bytes, AnimationSelection* animation, bool isStaticGlb)
        {
            validateXmlEnvelope(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
            bytes.push_back(0);
            std::vector<uint8_t> validationBytes(bytes);
            rapidxml::xml_document<> xml;
            xml.parse<rapidxml::parse_validate_closing_tags>(reinterpret_cast<char*>(validationBytes.data()));
            auto* canvas = xml.first_node("canvas");
            if (!canvas || xml.first_node() != canvas || canvas->next_sibling())
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The model must have a single canvas root element.");
            if (isStaticGlb) {
                // Snapshot conversion ignores later sections and idless authored clips.
                for (auto* animations = canvas->first_node("animations"); animations; animations = animations->next_sibling("animations")) {
                    for (auto* clip = animations->first_node(); clip; clip = clip->next_sibling()) {
                        if (clip->type() == rapidxml::node_element)
                            throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Static GLB export does not support authored animation clips.");
                    }
                }
                for (const auto* section : { "nodes", "edges", "parts", "components", "partIdList", "animations" }) {
                    const auto* first = canvas->first_node(section);
                    if (first && first->next_sibling(section))
                        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The model contains duplicate canvas sections.");
                }
                validateUniqueAttributes(*canvas);
            }
            if (animation)
                selectAnimationMetadata(canvas, *animation);
            for (const auto* section : { "nodes", "edges", "parts" }) {
                std::set<std::string> ids;
                if (auto* elements = canvas->first_node(section)) {
                    for (auto* element = elements->first_node(); element; element = element->next_sibling()) {
                        if (!ids.insert(requiredAttribute(element, "id")).second)
                            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The model contains duplicate identifiers.");
                    }
                }
            }
            std::set<std::string> componentIds;
            std::vector<rapidxml::xml_node<>*> pending;
            if (auto* components = canvas->first_node("components"))
                pending.push_back(components);
            while (!pending.empty()) {
                auto* parent = pending.back();
                pending.pop_back();
                for (auto* component = parent->first_node(); component; component = component->next_sibling()) {
                    if (!componentIds.insert(requiredAttribute(component, "id")).second)
                        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The model contains duplicate component identifiers.");
                    pending.push_back(component);
                }
            }
        }
    }

    enum class DocumentReadPurpose { preview,
        metadata,
        originalObj,
        staticGlb };

    static std::unique_ptr<Snapshot> readDocumentInternal(const uint8_t* bytes, size_t size, std::string& warning, DocumentAssetObserver* observer, ImportedModels* imports, bool canReadEmptyGeometry, DocumentReadPurpose purpose, AnimationSelection* animation = nullptr)
    {
        const bool metadataOnly = purpose == DocumentReadPurpose::metadata;
        const bool originalObj = purpose == DocumentReadPurpose::originalObj;
        const bool isStaticGlb = purpose == DocumentReadPurpose::staticGlb;
        if (!bytes || !size)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Choose a nonempty .ds3 document.");
        if (size > 256 * 1024 * 1024)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "The document exceeds the 256 MiB file limit.");
        const auto* lineEnd = std::find(bytes, bytes + std::min(size, size_t(1024)), uint8_t('\n'));
        if (lineEnd == bytes + std::min(size, size_t(1024)))
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The .ds3 header is missing or too long.");
        std::istringstream firstLine(std::string(reinterpret_cast<const char*>(bytes), lineEnd - bytes));
        std::string magic, version, format, offsetText, extra;
        if (!(firstLine >> magic >> version >> format >> offsetText) || firstLine >> extra
            || (magic != Ds3FileReader::m_magicApplicationName && magic != "DUST3D") || version != "1.0" || format != "xml")
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "This is not a supported Dust3D 1.0 document.");
        const size_t binaryOffset = parseSize(offsetText);
        const size_t firstLineSize = size_t(lineEnd - bytes) + 1;
        if (binaryOffset <= firstLineSize || binaryOffset > size)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The archive header offset is outside the document.");
        if (binaryOffset - firstLineSize > maximumHeaderSize)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "The archive header exceeds the 1 MiB limit.");

        std::string header(reinterpret_cast<const char*>(bytes + firstLineSize), binaryOffset - firstLineSize);
        validateXmlEnvelope(header);
        rapidxml::xml_document<> xml;
        xml.parse<rapidxml::parse_validate_closing_tags>(header.data());
        auto* root = xml.first_node("ds3");
        if (!root || xml.first_node() != root || root->next_sibling())
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The archive must have a single ds3 root element.");
        if (isStaticGlb)
            validateUniqueAttributes(*root);
        std::set<std::string> names;
        std::vector<ModelAssetView> modelAssets;
        size_t modelCount = 0;
        bool hasArchivedImages = false;
        std::string modelName;
        for (auto* item = root->first_node(); item; item = item->next_sibling()) {
            const auto name = String::trimmed(requiredAttribute(item, "name"));
            const auto offset = parseSize(requiredAttribute(item, "offset"));
            const auto itemSize = parseSize(requiredAttribute(item, "size"));
            const auto payloadSize = size - binaryOffset;
            if (name.empty() || offset > payloadSize || itemSize > payloadSize - offset || !names.insert(name).second)
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "An archive item is duplicated or outside the document.");
            const std::string type(item->name(), item->name_size());
            if (type == "model") {
                ++modelCount;
                modelName = name;
                if (itemSize > maximumModelSize)
                    throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "The model XML exceeds the 16 MiB limit.");
            } else if (type == "asset" && name.compare(0, 7, "models/") == 0) {
                if (!imports && !metadataOnly)
                    throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "This operation does not yet support imported GLB materials and UVs.");
                if (imports)
                    modelAssets.push_back({ name, bytes + binaryOffset + offset, itemSize });
            } else if (type == "asset" && name.compare(0, 7, "images/") == 0) {
                hasArchivedImages = true;
                if (!originalObj)
                    warning = untexturedImagePreviewWarning;
            }
            if (observer && type != "model") {
                observer->item(type, name, bytes + binaryOffset + offset, itemSize);
                for (auto* attribute = item->first_attribute(); attribute; attribute = attribute->next_attribute()) {
                    const std::string_view key(attribute->name(), attribute->name_size());
                    if (key != "name" && key != "offset" && key != "size")
                        observer->attribute(key, std::string_view(attribute->value(), attribute->value_size()));
                }
            }
        }
        if (modelCount != 1)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "The archive must contain exactly one model item.");

        // The inherited reader is only invoked after its unchecked archive arithmetic
        // and required attributes have been validated at this trust boundary.
        Ds3FileReader reader(bytes, size);
        std::vector<uint8_t> modelBytes;
        reader.loadItem(modelName, &modelBytes);
        validateModelXml(modelBytes, animation, isStaticGlb);
        auto snapshot = std::make_unique<Snapshot>();
        loadSnapshotFromXmlString(snapshot.get(), reinterpret_cast<char*>(modelBytes.data()), SnapshotXmlMode::NativeExecution);
        resolveSnapshotReferences(*snapshot);
        validateSnapshot(*snapshot, imports != nullptr || metadataOnly, canReadEmptyGeometry);
        const bool surfaceDetails = std::any_of(snapshot->components.begin(), snapshot->components.end(), [](const auto& component) {
            return !String::valueOrEmpty(component.second, "colorImageId").empty()
                || !String::valueOrEmpty(component.second, "wrapPattern").empty()
                || !String::valueOrEmpty(component.second, "wrapWrinkles").empty();
        });
        if (!originalObj && surfaceDetails)
            warning = untexturedSurfacePreviewWarning;
        if (imports)
            imports->load(*snapshot, modelAssets, warning);
        if (originalObj) {
            const bool componentColors = std::any_of(snapshot->components.begin(), snapshot->components.end(), [](const auto& component) {
                return !String::valueOrEmpty(component.second, "color").empty();
            });
            const bool partMaterials = std::any_of(snapshot->parts.begin(), snapshot->parts.end(), [](const auto& part) {
                return !String::valueOrEmpty(part.second, "color").empty()
                    || !String::valueOrEmpty(part.second, "metallic").empty()
                    || !String::valueOrEmpty(part.second, "roughness").empty()
                    || !String::valueOrEmpty(part.second, "emissive").empty();
            });
            if (hasArchivedImages || surfaceDetails || componentColors || partMaterials || (imports && imports->hasGeometry()))
                warning = "OBJ contains geometry only. Materials, textures, and procedural surface details are omitted." + (warning.empty() ? "" : " " + warning);
        }
        return snapshot;
    }

    std::unique_ptr<Snapshot> readDocument(const uint8_t* bytes, size_t size, std::string& warning, DocumentAssetObserver* observer, ImportedModels* imports, bool canReadEmptyGeometry)
    {
        return readDocumentInternal(bytes, size, warning, observer, imports, canReadEmptyGeometry, DocumentReadPurpose::preview);
    }
    std::unique_ptr<Snapshot> readDocumentForOriginalObj(const uint8_t* bytes, size_t size, std::string& warning, ImportedModels& imports)
    {
        return readDocumentInternal(bytes, size, warning, nullptr, &imports, false, DocumentReadPurpose::originalObj);
    }
    std::unique_ptr<Snapshot> readStaticGlbDocument(const uint8_t* bytes, size_t size, std::string& warning)
    {
        return readDocumentInternal(bytes, size, warning, nullptr, nullptr, false, DocumentReadPurpose::staticGlb);
    }
    std::unique_ptr<Snapshot> readDocumentMetadata(const uint8_t* bytes, size_t size, std::string& warning, DocumentAssetObserver* observer)
    {
        return readDocumentInternal(bytes, size, warning, observer, nullptr, true, DocumentReadPurpose::metadata);
    }

    std::map<std::string, std::string> readSelectedAnimationMetadata(
        const uint8_t* bytes, size_t size, std::string_view animationId, std::string* authoredRigType)
    {
        auto records = readSelectedAnimationMetadataBatch(bytes, size, { animationId }, authoredRigType);
        return std::move(records.front());
    }

    std::vector<std::map<std::string, std::string>> readSelectedAnimationMetadataBatch(
        const uint8_t* bytes, size_t size, const std::vector<std::string_view>& ids, std::string* authoredRigType)
    {
        if (ids.empty() || ids.size() > 128)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Invalid selected animation count.");
        AnimationSelection animation;
        animation.records.resize(ids.size());
        for (size_t index = 0; index < ids.size(); ++index) {
            const auto id = ids[index];
            if (id.empty() || id.size() > 1024 || id.find('\0') != std::string_view::npos
                || !animation.indexes.emplace(id, index).second)
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Invalid or duplicate selected animation identity.");
        }
        std::string warning;
        (void)readDocumentInternal(bytes, size, warning, nullptr, nullptr, true, DocumentReadPurpose::metadata, &animation);
        if (authoredRigType)
            *authoredRigType = std::move(animation.rigType);
        return std::move(animation.records);
    }

}
}
