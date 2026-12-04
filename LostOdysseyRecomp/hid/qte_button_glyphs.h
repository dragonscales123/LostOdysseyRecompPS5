#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace hid::prompts::qte
{
    // The timed-button minigames' button sheet (the ship escape on disc 3):
    // a 512x512 BC3 texture, identified by its full RGBA fingerprint
    // (gpu/controller_atlas.h, Identity::QteButtons) before this is called.
    // Its right side holds four rows of glossy 3D buttons, A, B, X and Y, each
    // in three animation frames on an 80x72 grid. The PlayStation look keeps
    // each button's silhouette (alpha), repaints it as a black glossy button
    // and draws the symbol on its top face: A -> cross, B -> circle,
    // X -> square, Y -> triangle. The game's letters are not kept: the shading
    // comes from a wide blur of the original, which washes them out.
    inline constexpr int Width = 512, Height = 512;
    inline constexpr int CellWidth = 80, CellHeight = 72;
    inline constexpr std::array<int, 3> CellX{224, 304, 384};
    inline constexpr std::array<int, 4> CellY{0, 72, 144, 216};
    enum class Symbol { Cross, Circle, Square, Triangle };
    inline constexpr std::array<Symbol, 4> RowSymbol{Symbol::Cross, Symbol::Circle, Symbol::Square, Symbol::Triangle};
    inline constexpr std::array<std::array<float, 3>, 4> RowInk{{
        {124, 178, 232}, // cross, blue
        {255, 102, 102}, // circle, red
        {226, 140, 226}, // square, pink
        {64, 226, 160},  // triangle, green
    }};

    namespace detail
    {
        inline float SegmentDistance(float u, float v, float ax, float ay, float bx, float by)
        {
            const float dx = bx - ax, dy = by - ay;
            const float t = std::clamp(((u - ax) * dx + (v - ay) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
            return std::hypot(u - (ax + t * dx), v - (ay + t * dy));
        }

        // Distance, in symbol half-sizes, from (u, v) to the symbol's centre line.
        inline float SymbolDistance(Symbol symbol, float u, float v)
        {
            switch (symbol)
            {
            case Symbol::Circle: return std::fabs(std::hypot(u, v) - 0.78f);
            case Symbol::Square: return std::fabs(std::max(std::fabs(u), std::fabs(v)) - 0.72f);
            case Symbol::Cross:
                if (std::max(std::fabs(u), std::fabs(v)) > 0.82f) return 9.0f;
                return std::min(std::fabs(u - v), std::fabs(u + v)) / std::sqrt(2.0f);
            case Symbol::Triangle:
            {
                constexpr float p[3][2] = {{0.0f, -0.80f}, {0.86f, 0.62f}, {-0.86f, 0.62f}};
                float d = 9.0f;
                for (int i = 0; i < 3; ++i)
                    d = std::min(d, SegmentDistance(u, v, p[i][0], p[i][1], p[(i + 1) % 3][0], p[(i + 1) % 3][1]));
                return d;
            }
            }
            return 9.0f;
        }

        // Anti-aliased stroke coverage (about one pixel of soft edge).
        inline float SymbolCoverage(Symbol symbol, float x, float y, float cx, float cy, float size)
        {
            constexpr float StrokeHalfWidth = 0.17f;
            const float u = (x - cx) / size, v = (y - cy) / (size * 0.8f);
            return std::clamp((StrokeHalfWidth - SymbolDistance(symbol, u, v)) * size + 0.5f, 0.0f, 1.0f);
        }

        // Separable Gaussian blur over the cell; weights outside the mask are 0.
        inline std::vector<float> Blur(const std::vector<float>& values, float sigma)
        {
            const int radius = int(std::ceil(sigma * 3));
            std::vector<float> kernel(size_t(radius) * 2 + 1);
            for (int i = -radius; i <= radius; ++i) kernel[size_t(i + radius)] = std::exp(-0.5f * i * i / (sigma * sigma));
            std::vector<float> row(values.size()), out(values.size());
            for (int y = 0; y < CellHeight; ++y)
                for (int x = 0; x < CellWidth; ++x)
                {
                    float sum = 0;
                    for (int i = -radius; i <= radius; ++i)
                    {
                        const int sx = x + i;
                        if (sx >= 0 && sx < CellWidth) sum += kernel[size_t(i + radius)] * values[size_t(y * CellWidth + sx)];
                    }
                    row[size_t(y * CellWidth + x)] = sum;
                }
            for (int y = 0; y < CellHeight; ++y)
                for (int x = 0; x < CellWidth; ++x)
                {
                    float sum = 0;
                    for (int i = -radius; i <= radius; ++i)
                    {
                        const int sy = y + i;
                        if (sy >= 0 && sy < CellHeight) sum += kernel[size_t(i + radius)] * row[size_t(sy * CellWidth + x)];
                    }
                    out[size_t(y * CellWidth + x)] = sum;
                }
            return out;
        }

        inline void PaintCell(uint8_t* rgba, size_t stride, int x0, int y0, Symbol symbol, const std::array<float, 3>& ink)
        {
            constexpr size_t N = size_t(CellWidth) * CellHeight;
            auto at = [&](int x, int y) { return rgba + size_t(y0 + y) * stride + size_t(x0 + x) * 4; };
            std::vector<uint8_t> mask(N);
            std::vector<float> value(N), weight(N);
            int bx0 = CellWidth, bx1 = -1, by0 = CellHeight, by1 = -1;
            for (int y = 0; y < CellHeight; ++y)
                for (int x = 0; x < CellWidth; ++x)
                {
                    const uint8_t* p = at(x, y);
                    const size_t i = size_t(y * CellWidth + x);
                    if (p[3] <= 8) continue;
                    mask[i] = 1;
                    weight[i] = 1;
                    value[i] = float(std::max({p[0], p[1], p[2]}));
                    bx0 = std::min(bx0, x); bx1 = std::max(bx1, x);
                    by0 = std::min(by0, y); by1 = std::max(by1, y);
                }
            if (bx1 < bx0) return;
            const float w = float(bx1 - bx0 + 1), h = float(by1 - by0 + 1);
            const float cx = (bx0 + bx1) * 0.5f, cy = by0 + h * 0.43f, size = 0.27f * w;
            const float sigma = 0.11f * w;
            const auto num = Blur(value, sigma), den = Blur(weight, sigma);
            std::vector<float> blur(N), inside;
            for (size_t i = 0; i < N; ++i)
                if (mask[i])
                {
                    blur[i] = num[i] / std::max(den[i], 1e-3f);
                    inside.push_back(blur[i]);
                }
            std::nth_element(inside.begin(), inside.begin() + inside.size() / 2, inside.end());
            const float median = std::max(inside[inside.size() / 2], 1.0f);
            constexpr float Base[3] = {40, 40, 48};
            for (int y = 0; y < CellHeight; ++y)
                for (int x = 0; x < CellWidth; ++x)
                {
                    const size_t i = size_t(y * CellWidth + x);
                    if (!mask[i]) continue;
                    // Darker rim within 3 pixels of the silhouette's edge.
                    float edge = 3.0f;
                    for (int dy = -3; dy <= 3; ++dy)
                        for (int dx = -3; dx <= 3; ++dx)
                        {
                            const int sx = x + dx, sy = y + dy;
                            const bool outside = sx < 0 || sy < 0 || sx >= CellWidth || sy >= CellHeight ||
                                !mask[size_t(sy * CellWidth + sx)];
                            if (outside) edge = std::min(edge, std::hypot(float(dx), float(dy)));
                        }
                    const float rim = std::clamp(edge / 3.0f, 0.0f, 1.0f);
                    const float shade = blur[i] / median * (0.55f + 0.45f * rim);
                    const float fx = float(x), fy = float(y);
                    const float gu = (fx - (cx - 0.12f * w)) / (0.30f * w), gv = (fy - (by0 + 0.20f * h)) / (0.10f * h);
                    const float du = (fx - (cx + 0.22f * w)) / (0.05f * w), dv = (fy - (by0 + 0.66f * h)) / (0.04f * h);
                    const float spec = std::clamp(0.35f * std::exp(-(gu * gu + gv * gv)) + 0.9f * std::exp(-(du * du + dv * dv)), 0.0f, 1.0f);
                    const float shadow = SymbolCoverage(symbol, fx - 0.8f, fy - 1.6f, cx, cy, size);
                    const float cover = SymbolCoverage(symbol, fx, fy, cx, cy, size);
                    uint8_t* p = at(x, y);
                    for (int c = 0; c < 3; ++c)
                    {
                        float v = Base[c] * shade;
                        v = v * (1 - spec) + 255 * spec;
                        v *= 1 - 0.6f * shadow;
                        v = v * (1 - cover) + ink[size_t(c)] * cover;
                        v = v * (1 - spec * 0.7f) + 255 * spec * 0.7f;
                        p[c] = uint8_t(std::clamp(v + 0.5f, 0.0f, 255.0f));
                    }
                }
        }
    }

    // Repaints the button cells of the identified sheet in place. Other parts
    // of the sheet (the ship gauge, the arrow) are left as they are.
    inline bool PatchPlayStationQteButtons(uint8_t* rgba, size_t stride, int width, int height)
    {
        if (!rgba || width != Width || height != Height || stride < size_t(Width) * 4) return false;
        for (size_t row = 0; row < CellY.size(); ++row)
            for (int x : CellX)
                detail::PaintCell(rgba, stride, x, CellY[row], RowSymbol[row], RowInk[row]);
        return true;
    }
}
