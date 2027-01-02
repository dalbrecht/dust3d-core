// SPDX-License-Identifier: MIT
#include "TextureLevelSpacing.h"
#include <algorithm>
#include <cmath>

namespace dust3d {
namespace native {
    namespace {
        constexpr double maximumLoss = 0.15;
        /// Each side needs one texel at the smallest level. Charts packed in rows lose this much of their width.
        std::optional<float> padding(double texels, double size, size_t charts)
        {
            if (charts < 2)
                return ChartPacker::defaultPadding;
            const double fraction = (texels + 0.25) / size;
            if (fraction <= ChartPacker::defaultPadding)
                return ChartPacker::defaultPadding;
            if (2 * fraction * std::sqrt(static_cast<double>(charts)) > maximumLoss || fraction > ChartPacker::maximumPadding)
                return std::nullopt;
            return static_cast<float>(fraction);
        }
        /// A level needs a texel center inside every chart, so a tiny chart rules levels out at any spacing.
        bool coversTexel(double smallestChart, size_t smallestMap, double texels)
        {
            return smallestChart * (1 - maximumLoss) * smallestMap >= texels;
        }
        double smallestSide(const std::vector<UvMapPacker::Layout>& charts)
        {
            double result = 1;
            for (const auto& chart : charts)
                result = std::min({ result, chart.width, chart.height });
            return result;
        }
    }

    TextureLevelSpacing textureLevelSpacing(const Object& object, const UvAtlas& legacy, SourceUvAtlasOptions options,
        const SourceUvAtlas& unspaced, const std::vector<UvMapPacker::Layout>& proceduralCharts, size_t smallestMap, size_t additionalLevels)
    {
        size_t atlasCharts = unspaced.legacyChart ? 1 : 0;
        double smallestChart = 1;
        for (const auto& triangle : unspaced.triangles) {
            if (!triangle.importedChart)
                continue;
            ++atlasCharts;
            smallestChart = std::min({ smallestChart, triangle.importedChart->width, triangle.importedChart->height });
        }
        if (unspaced.legacyChart)
            smallestChart = std::min(smallestChart, smallestSide(proceduralCharts) * std::min(unspaced.legacyChart->width, unspaced.legacyChart->height));
        for (size_t level = additionalLevels; level > 0; --level) {
            const double texels = std::ldexp(1.0, static_cast<int>(level));
            const auto atlasPadding = padding(texels, static_cast<double>(smallestMap), atlasCharts);
            if (!atlasPadding || !coversTexel(smallestChart, smallestMap, texels))
                continue;
            if (!unspaced.legacyChart)
                return { *atlasPadding, ChartPacker::defaultPadding };
            // The procedural region is scaled down inside the atlas, and its charts with it.
            auto region = *unspaced.legacyChart;
            if (*atlasPadding > ChartPacker::defaultPadding) {
                options.chartPadding = *atlasPadding;
                region = *SourceUvAtlasBuilder::build(object, legacy, options).legacyChart;
            }
            const auto proceduralPadding = padding(texels, smallestMap * std::min(region.width, region.height), proceduralCharts.size());
            if (proceduralPadding)
                return { *atlasPadding, *proceduralPadding };
        }
        return {};
    }

    float textureLevelSpacing(const std::vector<UvMapPacker::Layout>& charts, size_t smallestMap, size_t additionalLevels)
    {
        for (size_t level = additionalLevels; level > 0; --level) {
            const double texels = std::ldexp(1.0, static_cast<int>(level));
            const auto result = padding(texels, static_cast<double>(smallestMap), charts.size());
            if (result && coversTexel(smallestSide(charts), smallestMap, texels))
                return *result;
        }
        return ChartPacker::defaultPadding;
    }
}
}
