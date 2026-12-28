/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Anti-aliased filling of shapes into a 32-bit picture. Shapes are added edge
 * by edge into a buffer of signed areas and painted together in one colour, so
 * overlapping pieces of one line do not show.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace model {

// Coverage of a line of text, with one spare pixel around for the halo.
struct MapStamp {
    int width{0}, height{0};
    std::vector<uint8_t> ink, halo;  // 0 to 255, halo is the ink grown by one pixel

    MapStamp() = default;
    // coverage(x, y) of width x height pixels.
    template <typename Coverage>
    MapStamp(int w, int h, Coverage coverage) : width(w + 2), height(h + 2) {
        ink.resize(static_cast<size_t>(width) * height);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) ink[static_cast<size_t>(y + 1) * width + x + 1] = coverage(x, y);
        }
        grow();
    }

private:
    void grow();
};

class MapRaster {
public:
    // stride in pixels; the pixels (0x00RRGGBB) stay owned by the caller.
    MapRaster(uint32_t* pixels, int width, int height, int stride);

    int width() const { return width_; }
    int height() const { return height_; }
    uint32_t pixel(int x, int y) const { return pixels_[static_cast<size_t>(y) * stride_ + x]; }

    void clear(uint32_t color);

    // Add to the current shape.
    void edge(float x0, float y0, float x1, float y1);
    void stroke(float ax, float ay, float bx, float by, float half_width);  // one straight piece of a line
    void dot(float x, float y, float radius);

    void set(int x, int y, uint32_t color);  // one pixel, ignored outside

    // Text centred on (x, y), turned clockwise by the angle in radians.
    void stamp(const MapStamp& text, float x, float y, float angle, uint32_t ink, uint32_t halo);

    void paint(uint32_t color, float opacity = 1.0f);  // fill the current shape and start a new one

private:
    void clipped_edge(float x0, float y0, float x1, float y1, float direction);
    void reset_bounds();

    uint32_t* pixels_;
    int width_, height_, stride_;
    std::vector<float> area_;  // width + 2 per row
    int min_x_{0}, max_x_{0}, min_y_{0}, max_y_{0};
};

}  // namespace model
