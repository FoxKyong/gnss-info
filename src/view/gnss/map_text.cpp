/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/map_text.h"

#include <algorithm>
#include <vector>

namespace gnssui {
namespace {

constexpr size_t kMaxCached = 250;
constexpr int kMaxWidth = 400;

// Next character of a UTF-8 text; damaged bytes are skipped. 0 at the end.
uint32_t next_character(const std::string& text, size_t& at) {
    while (at < text.size()) {
        const auto lead = static_cast<uint8_t>(text[at++]);
        if (lead < 0x80) {
            return lead;
        }
        const int more = lead >= 0xf0 ? 3 : lead >= 0xe0 ? 2 : lead >= 0xc0 ? 1 : -1;
        if (more < 0 || at + static_cast<size_t>(more) > text.size()) {
            continue;
        }
        uint32_t code = lead & (0x3f >> more);
        for (int i = 0; i < more; ++i) {
            code = code << 6 | (static_cast<uint8_t>(text[at++]) & 0x3f);
        }
        return code;
    }
    return 0;
}

model::MapStamp render(const lv_font_t* font, const std::string& text) {
    std::vector<uint32_t> letters;
    for (size_t at = 0; const uint32_t letter = next_character(text, at);) {
        letters.push_back(letter);
    }
    int width = 0;
    for (size_t i = 0; i < letters.size(); ++i) {
        width += lv_font_get_glyph_width(font, letters[i], i + 1 < letters.size() ? letters[i + 1] : 0);
    }
    const int height = lv_font_get_line_height(font);
    width = std::min(width, kMaxWidth);
    if (width <= 0 || height <= 0) {
        return {};
    }
    std::vector<uint8_t> ink(static_cast<size_t>(width) * height);
    int pen = 0;
    for (size_t i = 0; i < letters.size() && pen < width; ++i) {
        lv_font_glyph_dsc_t glyph{};
        if (!lv_font_get_glyph_dsc(font, &glyph, letters[i], i + 1 < letters.size() ? letters[i + 1] : 0)) {
            continue;
        }
        if (glyph.box_w > 0 && glyph.box_h > 0) {
            auto* scratch = lv_draw_buf_create(glyph.box_w, glyph.box_h, LV_COLOR_FORMAT_A8, 0);
            const auto* bitmap = scratch ? static_cast<const lv_draw_buf_t*>(lv_font_get_glyph_bitmap(&glyph, scratch)) : nullptr;
            if (bitmap && bitmap->data) {
                const int top = height - font->base_line - glyph.box_h - glyph.ofs_y;
                for (int y = 0; y < glyph.box_h; ++y) {
                    for (int x = 0; x < glyph.box_w; ++x) {
                        const int px = pen + glyph.ofs_x + x;
                        const int py = top + y;
                        if (px >= 0 && py >= 0 && px < width && py < height) {
                            auto& out = ink[static_cast<size_t>(py) * width + px];
                            out = std::max(out, bitmap->data[static_cast<size_t>(y) * bitmap->header.stride + x]);
                        }
                    }
                }
            }
            lv_font_glyph_release_draw_data(&glyph);
            if (scratch) {
                lv_draw_buf_destroy(scratch);
            }
        }
        pen += glyph.adv_w;
    }
    return model::MapStamp(width, height, [&](int x, int y) { return ink[static_cast<size_t>(y) * width + x]; });
}

}  // namespace

const model::MapStamp& MapText::get(const lv_font_t* font, const std::string& text) {
    const std::string key = std::to_string(reinterpret_cast<uintptr_t>(font)) + ' ' + text;
    const auto known = cache_.find(key);
    if (known != cache_.end()) {
        return known->second;
    }
    if (cache_.size() >= kMaxCached) {
        cache_.clear();
    }
    return cache_.emplace(key, render(font, text)).first->second;
}

}  // namespace gnssui
