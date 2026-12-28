/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/nmea_page.h"

#include "gnss_viewmodel.h"
#include "nmea_parser.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace gnssui {
namespace {

constexpr int kHeaderHeight = 14;
constexpr int kLineHeight = 13;
constexpr int kStatColumnWidth = 158;

lv_color_t talker_color(const UiContext& ui, std::string_view address) {
    const auto& c = ui.colors;
    if (address.empty() || address[0] == 'P') {
        return c.label;  // proprietary
    }
    const auto talker = address.substr(0, 2);
    if (talker == "GN") {
        return c.text;
    }
    const auto sys = model::NmeaParser::system_from_talker(talker, 0);
    return sys == model::GnssSystem::Unknown ? c.text_dim : system_color(ui, sys);
}

std::string_view address_of(std::string_view line) {
    if (line.size() < 2 || line[0] != '$') {
        return {};
    }
    const auto end = line.find_first_of(",*");
    return end == std::string_view::npos ? line.substr(1) : line.substr(1, end - 1);
}

bool is_satellite_sentence(std::string_view address) {
    if (address.size() < 5) {
        return false;
    }
    const auto type = address.substr(address.size() - 3);
    return type == "GSV" || type == "GSA";
}

std::string compact_count(uint64_t n) {
    char text[16];
    if (n < 100000) {
        std::snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(n));
    }
    else {
        std::snprintf(text, sizeof(text), "%lluk", static_cast<unsigned long long>(n / 1000));
    }
    return text;
}

}  // namespace

NmeaPage::~NmeaPage() {
    if (gnss_) {
        gnss_->set_raw_paused(false);
    }
}

void NmeaPage::build(lv_obj_t* parent, UiContext& ui) {
    gnss_ = &ui.gnss;
    header_ = make_label(parent, ui.fonts.small, ui.colors.label);
    lv_obj_set_pos(header_, 3, 1);
    lv_obj_set_width(header_, kWidth - 6);
    lv_label_set_long_mode(header_, LV_LABEL_LONG_MODE_CLIP);

    auto* sep = make_box(parent, 2, kHeaderHeight, kWidth - 4, 1);
    lv_obj_set_style_bg_color(sep, ui.colors.grid, 0);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);

    for (size_t i = 0; i < kLines; ++i) {
        lines_[i] = make_label(parent, ui.fonts.mono, ui.colors.text);
        lv_obj_set_pos(lines_[i], 3, kHeaderHeight + 2 + static_cast<int>(i) * kLineHeight);
        lv_obj_set_width(lines_[i], kWidth - 6);
        lv_label_set_long_mode(lines_[i], LV_LABEL_LONG_MODE_CLIP);
    }
    for (size_t i = 0; i < stats_.size(); ++i) {
        const int column = static_cast<int>(i / kStatRows);
        const int row = static_cast<int>(i % kStatRows);
        stats_[i] = make_label(parent, ui.fonts.mono, ui.colors.text);
        lv_obj_set_pos(stats_[i], 3 + column * (kStatColumnWidth + 2), kHeaderHeight + 4 + row * 14);
        lv_obj_set_width(stats_[i], kStatColumnWidth);
        lv_label_set_long_mode(stats_[i], LV_LABEL_LONG_MODE_CLIP);
    }
    update(ui);
}

void NmeaPage::update(UiContext& ui) {
    const bool stats = view_ == View::Stats;
    for (auto* line : lines_) {
        stats ? lv_obj_add_flag(line, LV_OBJ_FLAG_HIDDEN) : lv_obj_remove_flag(line, LV_OBJ_FLAG_HIDDEN);
    }
    for (auto* cell : stats_) {
        stats ? lv_obj_remove_flag(cell, LV_OBJ_FLAG_HIDDEN) : lv_obj_add_flag(cell, LV_OBJ_FLAG_HIDDEN);
    }
    stats ? update_stats(ui) : update_live(ui);
}

void NmeaPage::update_live(UiContext& ui) {
    const auto& st = ui.gnss.state().stats;
    const char* mode = view_ == View::All ? "ALL" : (view_ == View::Wrap ? "ALL, WRAPPED" : "NO GSV/GSA");
    char header[128];
    std::snprintf(header, sizeof(header), "%s  ok %s  crc %llu  bad %llu  other %llu  %.1f/s",
                  ui.gnss.raw_paused() ? "PAUSED" : mode, compact_count(st.sentences_ok).c_str(),
                  static_cast<unsigned long long>(st.checksum_errors),
                  static_cast<unsigned long long>(st.malformed), static_cast<unsigned long long>(st.unsupported),
                  ui.gnss.sentence_rate());
    set_text(header_, header);
    set_text_color(header_, ui.gnss.raw_paused() ? ui.colors.warn : ui.colors.label);

    const bool wrap = view_ != View::All;
    const int glyph = std::max<int>(1, lv_font_get_glyph_width(ui.fonts.mono, '0', 0));
    const size_t columns = static_cast<size_t>((kWidth - 6) / glyph);

    // Build display rows from the newest sentence backwards, newest at the
    // bottom; a wrapped sentence is shown whole or not at all.
    struct Row {
        std::string text;
        lv_color_t color;
    };
    std::vector<Row> rows;
    const auto& raw = ui.gnss.raw_lines();
    for (auto it = raw.rbegin(); it != raw.rend() && rows.size() < kLines; ++it) {
        const auto& line = *it;
        if (view_ == View::Position && is_satellite_sentence(address_of(line.text))) {
            continue;
        }
        const bool ok = line.result == model::NmeaParser::Result::Ok ||
                        line.result == model::NmeaParser::Result::Unsupported;
        std::string_view text = line.text;
        if (ok) {
            // Drop "$" and a valid "*hh" checksum to fit more of the sentence.
            const auto star = text.rfind('*');
            if (star != std::string_view::npos && star + 3 == text.size()) {
                text = text.substr(0, star);
            }
            if (!text.empty() && text[0] == '$') {
                text = text.substr(1);
            }
        }
        lv_color_t color = talker_color(ui, address_of(line.text));
        if (line.result == model::NmeaParser::Result::ChecksumError ||
            line.result == model::NmeaParser::Result::Malformed) {
            color = ui.colors.bad;
        }
        else if (line.result == model::NmeaParser::Result::Unsupported) {
            color = ui.colors.text_dim;
        }

        std::vector<std::string> pieces;
        if (!wrap || text.size() <= columns) {
            pieces.emplace_back(text);
        }
        else {
            // Continuation rows are indented by two; break after a comma when
            // one is in the second half of the row.
            constexpr size_t kIndent = 2;
            bool first = true;
            while (!text.empty()) {
                const size_t room = first ? columns : columns - kIndent;
                size_t take = std::min(room, text.size());
                if (take < text.size()) {
                    const auto comma = text.substr(0, take).rfind(',');
                    if (comma != std::string_view::npos && comma + 1 > room / 2) {
                        take = comma + 1;
                    }
                }
                pieces.push_back((first ? std::string() : std::string(kIndent, ' ')) + std::string(text.substr(0, take)));
                text.remove_prefix(take);
                first = false;
            }
        }
        if (rows.size() + pieces.size() > kLines) {
            if (rows.empty()) {
                pieces.resize(kLines);  // a single sentence taller than the screen
            }
            else {
                break;
            }
        }
        for (auto p = pieces.rbegin(); p != pieces.rend(); ++p) {
            rows.push_back(Row{std::move(*p), color});
        }
    }
    std::reverse(rows.begin(), rows.end());

    // Bottom-aligned: empty rows on top when whole sentences do not fill the screen.
    const size_t blank = kLines - rows.size();
    for (size_t i = 0; i < kLines; ++i) {
        if (i < blank) {
            set_text(lines_[i], "");
            continue;
        }
        const auto& row = rows[i - blank];
        set_text(lines_[i], row.text);
        set_text_color(lines_[i], row.color);
    }
}

void NmeaPage::update_stats(UiContext& ui) {
    const auto& st = ui.gnss.state().stats;
    const uint64_t now = ui.gnss.now_ms();
    char header[128];
    const double first = st.first_sentence_ms ? static_cast<double>(st.first_sentence_ms - ui.gnss.start_ms()) / 1000.0
                                              : -1.0;
    char first_text[24] = "none yet";
    if (first >= 0) {
        std::snprintf(first_text, sizeof(first_text), "%.1f s", first);
    }
    std::snprintf(header, sizeof(header), "TYPES %zu  bytes %s  first data %s  last %s",
                  ui.gnss.sentence_counters().size(), compact_count(ui.gnss.source_status().bytes).c_str(),
                  first_text, st.last_sentence.empty() ? "--" : st.last_sentence.c_str());
    set_text(header_, header);
    set_text_color(header_, ui.colors.label);

    // Most frequent first; rate = average since the type first appeared.
    std::vector<const viewmodel::SentenceCounter*> sorted;
    for (const auto& counter : ui.gnss.sentence_counters()) {
        sorted.push_back(&counter);
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](auto* a, auto* b) { return a->count > b->count; });

    const double elapsed = std::max(1.0, static_cast<double>(now - std::max<uint64_t>(st.first_sentence_ms, ui.gnss.start_ms())) / 1000.0);
    for (size_t i = 0; i < stats_.size(); ++i) {
        if (i >= sorted.size()) {
            set_text(stats_[i], i == 0 ? "no sentences yet" : "");
            set_text_color(stats_[i], ui.colors.text_dim);
            continue;
        }
        const auto& counter = *sorted[i];
        const double age = static_cast<double>(now - counter.last_ms) / 1000.0;
        char text[64];
        if (i == stats_.size() - 1 && sorted.size() > stats_.size()) {
            std::snprintf(text, sizeof(text), "+%zu more types", sorted.size() - stats_.size() + 1);
            set_text(stats_[i], text);
            set_text_color(stats_[i], ui.colors.text_dim);
            continue;
        }
        if (age < 3.0) {
            std::snprintf(text, sizeof(text), "%-7s%6s %5.1f/s", counter.address.c_str(),
                          compact_count(counter.count).c_str(), static_cast<double>(counter.count) / elapsed);
        }
        else {
            std::snprintf(text, sizeof(text), "%-7s%6s %4.0fs ago", counter.address.c_str(),
                          compact_count(counter.count).c_str(), age);
        }
        set_text(stats_[i], text);
        set_text_color(stats_[i], age < 3.0 ? talker_color(ui, counter.address) : ui.colors.text_dim);
    }
}

const char* NmeaPage::key6_label() const {
    if (view_ == View::Stats) {
        return nullptr;  // pausing only affects the live list
    }
    return gnss_ && gnss_->raw_paused() ? "Resume" : "Pause";
}

const char* NmeaPage::key7_label() const {
    switch (view_) {
        case View::All: return "All";
        case View::Wrap: return "Wrap";
        case View::Position: return "No sats";
        case View::Stats: return "Stats";
        case View::Count: break;
    }
    return "?";
}

bool NmeaPage::on_key(uint32_t key, UiContext& ui) {
    if (key == '6' && view_ != View::Stats) {
        ui.gnss.set_raw_paused(!ui.gnss.raw_paused());
    }
    else if (key == '7') {
        view_ = static_cast<View>((static_cast<int>(view_) + 1) % static_cast<int>(View::Count));
    }
    else {
        return false;
    }
    update(ui);
    return true;
}

}  // namespace gnssui
