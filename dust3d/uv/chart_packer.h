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

#ifndef DUST3D_UV_CHART_PACKER_H_
#define DUST3D_UV_CHART_PACKER_H_

#include <cstdlib>
#include <tuple>
#include <vector>

namespace dust3d {

class ChartPacker {
public:
    /// Inherited space kept free on each side of a chart, as a fraction of the atlas size.
    static constexpr float defaultPadding = 0.005f;
    static constexpr float maximumPadding = 0.125f;
    /// Keep more space around each chart, so smaller texture levels do not mix neighbors.
    /// Values outside [defaultPadding, maximumPadding], including NaN, return false and change nothing.
    /// A valid value clears earlier results. Wider spacing lowers how much of the atlas charts can use.
    bool setPadding(float fraction);
    void setCharts(const std::vector<std::pair<float, float>>& chartSizes);
    const std::vector<std::tuple<float, float, float, float, bool>>& getResult();
    float pack();
    /// Try a positive finite scale whose quantized dimensions fit int.
    /// Invalid/unrepresentable charts or packing failure return false and clear prior results.
    /// Container allocation may throw std::bad_alloc; no coordinates are published on failure.
    bool tryPack(float textureSize);

private:
    double calculateTotalArea();

    std::vector<std::pair<float, float>> m_chartSizes;
    std::vector<std::tuple<float, float, float, float, bool>> m_result;
    float m_initialAreaGuessFactor = 1.1;
    float m_textureSizeGrowFactor = 0.05;
    float m_floatToIntFactor = 10000;
    size_t m_tryNum = 0;
    float m_textureSizeFactor = 1.0;
    float m_paddingSize = defaultPadding;
    size_t m_maxTryNum = 100;
};

}

#endif
