#include <cmath>
#include <cstdint>
#include <dust3d/uv/chart_packer.h>
#include <dust3d/uv/max_rectangles.h>
#include <dust3d/uv/uv_map_packer.h>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void require(bool value, const char* message)
{
    if (!value)
        throw std::runtime_error(message);
}

void wideAreasAndScores()
{
    for (const auto method : { dust3d::uv::kMaxRectanglesBestShortSideFit, dust3d::uv::kMaxRectanglesBestLongSideFit, dust3d::uv::kMaxRectanglesBestAreaFit, dust3d::uv::kMaxRectanglesBottomLeftRule, dust3d::uv::kMaxRectanglesContactPointRule }) {
        dust3d::uv::MaxRectanglesSize rectangles[] = { { 600000, 500000 }, { 400000, 500000 } };
        dust3d::uv::MaxRectanglesPosition positions[2] {};
        float occupancy = 0;
        require(dust3d::uv::maxRectangles(1000000, 1000000, 2, rectangles, method, true, positions, &occupancy) == 0, "Large valid rectangles must pack under every heuristic");
        require(std::isfinite(occupancy) && std::abs(occupancy - 0.5f) < 0.000001f, "Occupancy must use full-width area multiplication");
        for (size_t i = 0; i < 2; ++i) {
            const int64_t width = positions[i].rotated ? rectangles[i].height : rectangles[i].width;
            const int64_t height = positions[i].rotated ? rectangles[i].width : rectangles[i].height;
            require(positions[i].left >= 0 && positions[i].top >= 0 && positions[i].left + width <= 1000000 && positions[i].top + height <= 1000000, "Large rectangle coordinates must remain inside the bin");
        }
    }
    const int maximum = std::numeric_limits<int>::max();
    dust3d::uv::MaxRectanglesSize rectangle { maximum, maximum };
    dust3d::uv::MaxRectanglesPosition position {};
    float occupancy = 0;
    require(dust3d::uv::maxRectangles(maximum, maximum, 1, &rectangle, dust3d::uv::kMaxRectanglesContactPointRule, false, &position, &occupancy) == 0, "Contact scores must represent two maximum-width boundaries");
    require(occupancy == 1 && position.left == 0 && position.top == 0, "A full bin remains exactly occupied");
}

void invalidRectangleInputs()
{
    dust3d::uv::MaxRectanglesSize rectangle { 1, 1 };
    dust3d::uv::MaxRectanglesPosition position {};
    float occupancy = 0;
    const auto method = dust3d::uv::kMaxRectanglesBestAreaFit;
    require(dust3d::uv::maxRectangles(0, 1, 1, &rectangle, method, false, &position, &occupancy) == -1, "Zero-width bins must reject before division");
    require(dust3d::uv::maxRectangles(1, -1, 1, &rectangle, method, false, &position, &occupancy) == -1, "Negative bin height must reject");
    require(dust3d::uv::maxRectangles(1, 1, -1, &rectangle, method, false, &position, &occupancy) == -1, "Negative rectangle count must reject");
    require(dust3d::uv::maxRectangles(1, 1, 1, nullptr, method, false, &position, &occupancy) == -1, "Missing rectangle buffers must reject");
    require(dust3d::uv::maxRectangles(1, 1, 1, &rectangle, method, false, nullptr, &occupancy) == -1, "Missing output buffers must reject");
    rectangle.width = 0;
    require(dust3d::uv::maxRectangles(1, 1, 1, &rectangle, method, false, &position, &occupancy) == -1, "Degenerate rectangles must reject");
    rectangle = { 1, -1 };
    require(dust3d::uv::maxRectangles(1, 1, 1, &rectangle, method, false, &position, &occupancy) == -1, "Negative rectangle height must reject");
    require(dust3d::uv::maxRectangles(1, 1, 0, nullptr, method, false, nullptr, &occupancy) == 0 && occupancy == 0, "An empty positive bin remains well-defined");
}

void packedCornersStayInsideTheirIsland()
{
    dust3d::UvMapPacker packer;
    dust3d::UvMapPacker::Part part;
    part.width = 2;
    part.height = 1;
    part.indexedLocalUv[0] = { dust3d::Vector2(0, 0), dust3d::Vector2(1, 0), dust3d::Vector2(1, 1) };
    packer.addPart(part);
    packer.pack();
    require(packer.packedLayouts().size() == 1, "The test island must pack");
    const auto& island = packer.packedLayouts().front();
    for (const auto& uv : island.indexedGlobalUv.at(0)) {
        require(uv.x() >= island.left && uv.x() <= island.left + island.width,
            "Packed corner must stay inside the island horizontally");
        require(uv.y() >= island.top && uv.y() <= island.top + island.height,
            "Packed corner must stay inside the island vertically");
    }
}

void checkedChartConversions()
{
    dust3d::ChartPacker packer;
    packer.setCharts({ { 4096, 4096 } });
    const auto textureSize = packer.pack();
    require(std::isfinite(textureSize) && textureSize > 4096 && packer.getResult().size() == 1, "The ordinary automatic atlas workflow must remain finite and complete");
    require(!packer.tryPack(1) && packer.getResult().empty(), "A valid chart that cannot fit must fail without stale layouts");
    require(packer.tryPack(8192), "Ordinary texture-sized charts must remain supported");
    require(packer.getResult().size() == 1, "A successful chart stays addressable");
    for (float invalid : { 0.0f, -1.0f, 1e-30f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), std::numeric_limits<float>::max(), std::ldexp(1.0f, std::numeric_limits<int>::digits) / 10000.0f }) {
        require(!packer.tryPack(invalid), "Unrepresentable texture sizes must reject before integer conversion");
        require(packer.getResult().empty(), "Rejected packing must not publish a previous layout");
    }
    packer.setCharts({ { 0.0001f, 1 } });
    require(!packer.tryPack(200000), "Padding precision must not erase a positive chart and publish zero width");
    for (float invalid : { 0.0f, -1.0f, 1e-30f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), std::numeric_limits<float>::max() }) {
        packer.setCharts({ { invalid, 1 } });
        require(!packer.tryPack(8192), "Invalid chart width must reject before rectangle packing");
        packer.setCharts({ { 1, invalid } });
        require(!packer.tryPack(8192), "Invalid chart height must reject before rectangle packing");
    }
}

void chartSpacingIsAdjustable()
{
    dust3d::ChartPacker packer;
    const std::vector<std::pair<float, float>> sizes(4, { 100, 100 });
    // Smallest distance between two of the packed charts along the axis that separates them.
    const auto distance = [](const auto& charts) {
        double smallest = 1;
        for (size_t first = 0; first < charts.size(); ++first)
            for (size_t second = first + 1; second < charts.size(); ++second) {
                const auto gap = [](double start, double length, double otherStart, double otherLength) {
                    return std::max(start, otherStart) - std::min(start + length, otherStart + otherLength);
                };
                const auto& [x, y, width, height, flipped] = charts[first];
                const auto& [otherX, otherY, otherWidth, otherHeight, otherFlipped] = charts[second];
                (void)flipped, (void)otherFlipped;
                smallest = std::min(smallest, std::max(gap(x, width, otherX, otherWidth), gap(y, height, otherY, otherHeight)));
            }
        return smallest;
    };
    packer.setCharts(sizes);
    packer.pack();
    require(packer.getResult().size() == sizes.size() && distance(packer.getResult()) < 0.03, "Default spacing stays narrow");
    require(packer.setPadding(0.03f) && packer.getResult().empty(), "New spacing must clear the old layout");
    for (float invalid : { 0.0f, -1.0f, 0.004f, 0.126f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
        require(!packer.setPadding(invalid), "Spacing outside the supported range must be refused");
    packer.pack();
    require(packer.getResult().size() == sizes.size() && distance(packer.getResult()) >= 0.0599, "Refused spacing must leave the valid one in use on both sides of every gap");

    dust3d::UvMapPacker maps;
    require(!maps.setChartPadding(0.5f) && maps.setChartPadding(0.03f), "The map packer shares the supported range");
    dust3d::UvMapPacker::Part part;
    part.width = part.height = 100;
    maps.addPart(part);
    maps.pack();
    require(maps.packedLayouts().front().left >= 0.0299, "The map packer must use its spacing");
}
}

int main()
{
    try {
        wideAreasAndScores();
        checkedChartConversions();
        packedCornersStayInsideTheirIsland();
        chartSpacingIsAdjustable();
        invalidRectangleInputs();
        std::cout << "UV packer numeric contracts passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
