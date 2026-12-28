/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "map_raster.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace model {

MapRaster::MapRaster(uint32_t* pixels, int width, int height, int stride)
    : pixels_(pixels), width_(width), height_(height), stride_(stride),
      area_(static_cast<size_t>(width + 2) * static_cast<size_t>(height)) {
    reset_bounds();
}

void MapRaster::reset_bounds() {
    min_x_ = width_;
    min_y_ = height_;
    max_x_ = max_y_ = -1;
}

void MapRaster::clear(uint32_t color) {
    for (int y = 0; y < height_; ++y) {
        std::fill_n(pixels_ + static_cast<size_t>(y) * stride_, width_, color);
    }
}

void MapRaster::edge(float x0, float y0, float x1, float y1) {
    if (y0 == y1) {
        return;
    }
    const float w = static_cast<float>(width_);
    const float h = static_cast<float>(height_);
    float direction = 1.0f;
    if (y0 > y1) {
        std::swap(x0, x1);
        std::swap(y0, y1);
        direction = -1.0f;
    }
    if (y1 <= 0.0f || y0 >= h) {
        return;
    }
    const float k = (x1 - x0) / (y1 - y0);
    if (y0 < 0.0f) {
        x0 -= y0 * k;
        y0 = 0.0f;
    }
    y1 = std::min(y1, h);
    // Split where the edge crosses the left or right side; the outer pieces run
    // along that side, so the area behind them still counts.
    float cut[4] = {y0, y1, y1, y1};
    int n = 1;
    if (k != 0.0f) {
        for (const float side : {0.0f, w}) {
            const float y = y0 + (side - x0) / k;
            if (y > y0 && y < y1) {
                cut[n++] = y;
            }
        }
    }
    if (n == 3 && cut[1] > cut[2]) {
        std::swap(cut[1], cut[2]);
    }
    cut[n] = y1;
    const auto x_at = [&](float y) { return std::clamp(x0 + (y - y0) * k, 0.0f, w); };
    for (int i = 0; i < n; ++i) {
        clipped_edge(x_at(cut[i]), cut[i], x_at(cut[i + 1]), cut[i + 1], direction);
    }
}

void MapRaster::clipped_edge(float x0, float y0, float x1, float y1, float direction) {
    if (!(y1 > y0)) {
        return;
    }
    const float w = static_cast<float>(width_);
    const int first = static_cast<int>(y0);
    const int last = std::min(height_ - 1, static_cast<int>(std::ceil(y1)) - 1);
    min_y_ = std::min(min_y_, first);
    max_y_ = std::max(max_y_, last);
    min_x_ = std::min(min_x_, static_cast<int>(std::min(x0, x1)));
    max_x_ = std::max(max_x_, static_cast<int>(std::max(x0, x1)) + 1);
    const float k = (x1 - x0) / (y1 - y0);
    float x = x0;
    for (int row = first; row <= last; ++row) {
        const float dy = std::min(static_cast<float>(row + 1), y1) - std::max(static_cast<float>(row), y0);
        const float next = x + k * dy;
        const float covered = direction * dy;
        const float a = std::clamp(std::min(x, next), 0.0f, w);
        const float b = std::clamp(std::max(x, next), 0.0f, w);
        float* line = &area_[static_cast<size_t>(row) * (width_ + 2)];
        const int ia = static_cast<int>(a);
        const int ib = static_cast<int>(std::ceil(b));
        if (ib <= ia + 1) {  // within one pixel
            const float m = 0.5f * (a + b) - static_cast<float>(ia);
            line[ia] += covered * (1.0f - m);
            line[ia + 1] += covered * m;
        }
        else {
            const float s = 1.0f / (b - a);
            const float af = a - static_cast<float>(ia);
            const float bf = b - static_cast<float>(ib) + 1.0f;
            const float a0 = 0.5f * s * (1.0f - af) * (1.0f - af);
            const float am = 0.5f * s * bf * bf;
            line[ia] += covered * a0;
            if (ib == ia + 2) {
                line[ia + 1] += covered * (1.0f - a0 - am);
            }
            else {
                const float a1 = s * (1.5f - af);
                line[ia + 1] += covered * (a1 - a0);
                for (int i = ia + 2; i < ib - 1; ++i) {
                    line[i] += covered * s;
                }
                const float a2 = a1 + static_cast<float>(ib - ia - 3) * s;
                line[ib - 1] += covered * (1.0f - a2 - am);
            }
            line[ib] += covered * am;
        }
        x = next;
    }
}

void MapRaster::stroke(float ax, float ay, float bx, float by, float half_width) {
    const float dx = bx - ax;
    const float dy = by - ay;
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length < 1e-4f || std::max(ax, bx) < -half_width || std::max(ay, by) < -half_width ||
        std::min(ax, bx) > static_cast<float>(width_) + half_width ||
        std::min(ay, by) > static_cast<float>(height_) + half_width) {
        return;
    }
    const float nx = -dy / length * half_width;
    const float ny = dx / length * half_width;
    edge(ax + nx, ay + ny, bx + nx, by + ny);
    edge(bx + nx, by + ny, bx - nx, by - ny);
    edge(bx - nx, by - ny, ax - nx, ay - ny);
    edge(ax - nx, ay - ny, ax + nx, ay + ny);
}

void MapRaster::dot(float x, float y, float radius) {
    if (x < -radius || y < -radius || x > static_cast<float>(width_) + radius ||
        y > static_cast<float>(height_) + radius) {
        return;
    }
    // sin(i * 22.5 degrees); cos is four steps ahead.
    static constexpr float kSin[20] = {0.0f, .382683f, .707107f, .923880f, 1.0f, .923880f, .707107f, .382683f,
                                       0.0f, -.382683f, -.707107f, -.923880f, -1.0f, -.923880f, -.707107f, -.382683f,
                                       0.0f, .382683f, .707107f, .923880f};
    // Turns the same way as stroke(), so that both add up. Eight corners do for thin lines.
    const int step = radius < 2.5f ? 2 : 1;
    for (int i = 0; i < 16; i += step) {
        const int next = (i + step) % 16;
        edge(x + radius * kSin[next + 4], y + radius * kSin[next], x + radius * kSin[i + 4], y + radius * kSin[i]);
    }
}

void MapRaster::paint(uint32_t color, float opacity) {
    const int red = static_cast<int>(color >> 16 & 255);
    const int green = static_cast<int>(color >> 8 & 255);
    const int blue = static_cast<int>(color & 255);
    const int from = std::max(0, min_x_);
    const int to = std::min(width_ + 1, max_x_ + 1);
    for (int y = min_y_; y <= max_y_; ++y) {
        float* line = &area_[static_cast<size_t>(y) * (width_ + 2)];
        uint32_t* out = pixels_ + static_cast<size_t>(y) * stride_;
        float sum = 0.0f;  // back at zero right of the last edge of a closed shape
        for (int x = from; x <= to; ++x) {
            sum += line[x];
            line[x] = 0.0f;
            if (x >= width_) {
                continue;
            }
            const int alpha = static_cast<int>(std::min(std::fabs(sum), 1.0f) * opacity * 256.0f + 0.5f);
            if (alpha == 0) {
                continue;
            }
            if (alpha >= 256) {
                out[x] = color;
                continue;
            }
            const uint32_t old = out[x];
            const int r = static_cast<int>(old >> 16 & 255);
            const int g = static_cast<int>(old >> 8 & 255);
            const int b = static_cast<int>(old & 255);
            out[x] = static_cast<uint32_t>(r + (red - r) * alpha / 256) << 16 |
                     static_cast<uint32_t>(g + (green - g) * alpha / 256) << 8 |
                     static_cast<uint32_t>(b + (blue - b) * alpha / 256);
        }
    }
    reset_bounds();
}

void MapRaster::set(int x, int y, uint32_t color) {
    if (x >= 0 && y >= 0 && x < width_ && y < height_) {
        pixels_[static_cast<size_t>(y) * stride_ + x] = color;
    }
}

void MapStamp::grow() {
    halo = ink;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            uint8_t most = 0;
            for (int v = std::max(0, y - 1); v <= std::min(height - 1, y + 1); ++v) {
                for (int u = std::max(0, x - 1); u <= std::min(width - 1, x + 1); ++u) {
                    most = std::max(most, ink[static_cast<size_t>(v) * width + u]);
                }
            }
            halo[static_cast<size_t>(y) * width + x] = most;
        }
    }
}

namespace {

uint32_t blend(uint32_t old, uint32_t color, int alpha) {  // alpha 0 to 255
    const auto part = [&](int shift) {
        const int from = static_cast<int>(old >> shift & 255);
        const int to = static_cast<int>(color >> shift & 255);
        return static_cast<uint32_t>(from + (to - from) * alpha / 255) << shift;
    };
    return part(16) | part(8) | part(0);
}

}  // namespace

void MapRaster::stamp(const MapStamp& text, float x, float y, float angle, uint32_t ink, uint32_t halo) {
    if (text.width == 0) {
        return;
    }
    // Level text goes onto whole pixels and stays sharp.
    const bool level = std::fabs(angle) < 0.02f;
    const float c = level ? 1.0f : std::cos(angle);
    const float s = level ? 0.0f : std::sin(angle);
    const float half_w = static_cast<float>(text.width) / 2.0f;
    const float half_h = static_cast<float>(text.height) / 2.0f;
    if (level) {
        x = std::round(x - half_w) + half_w;
        y = std::round(y - half_h) + half_h;
    }
    const float reach_x = std::fabs(c) * half_w + std::fabs(s) * half_h + 1.0f;
    const float reach_y = std::fabs(s) * half_w + std::fabs(c) * half_h + 1.0f;
    const auto from = [](float v) { return std::max(0, static_cast<int>(std::floor(v))); };
    const auto sample = [&](const std::vector<uint8_t>& mask, float u, float v) {
        const int iu = static_cast<int>(std::floor(u));
        const int iv = static_cast<int>(std::floor(v));
        const float fu = u - static_cast<float>(iu);
        const float fv = v - static_cast<float>(iv);
        const auto at = [&](int a, int b) {
            return a < 0 || b < 0 || a >= text.width || b >= text.height
                       ? 0.0f : static_cast<float>(mask[static_cast<size_t>(b) * text.width + a]);
        };
        return static_cast<int>((at(iu, iv) * (1 - fu) + at(iu + 1, iv) * fu) * (1 - fv) +
                                (at(iu, iv + 1) * (1 - fu) + at(iu + 1, iv + 1) * fu) * fv + 0.5f);
    };
    const int last_x = std::min(width_ - 1, static_cast<int>(std::ceil(x + reach_x)));
    const int last_y = std::min(height_ - 1, static_cast<int>(std::ceil(y + reach_y)));
    for (int py = from(y - reach_y); py <= last_y; ++py) {
        for (int px = from(x - reach_x); px <= last_x; ++px) {
            const float dx = static_cast<float>(px) + 0.5f - x;
            const float dy = static_cast<float>(py) + 0.5f - y;
            const float u = dx * c + dy * s + half_w - 0.5f;
            const float v = dy * c - dx * s + half_h - 0.5f;
            if (u <= -1.0f || v <= -1.0f || u >= static_cast<float>(text.width) || v >= static_cast<float>(text.height)) {
                continue;
            }
            uint32_t& pixel = pixels_[static_cast<size_t>(py) * stride_ + px];
            if (const int a = sample(text.halo, u, v)) {
                pixel = blend(pixel, halo, a);
            }
            if (const int a = sample(text.ink, u, v)) {
                pixel = blend(pixel, ink, a);
            }
        }
    }
}

}  // namespace model
