/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Reads tiles out of one local PMTiles v3 file (a whole map in a single file).
 * Only the root directory and the leaf directory used last stay in memory.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace model {

// A map file that cannot be read, or damaged data inside it.
struct MapError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Protocol buffer fields and varints with bounds checks; throws MapError.
class ProtoReader {
public:
    ProtoReader() = default;
    ProtoReader(const uint8_t* begin, const uint8_t* end) : p_(begin), end_(end) {}

    bool more() const { return p_ < end_; }
    const uint8_t* data() const { return p_; }
    size_t size() const { return static_cast<size_t>(end_ - p_); }
    uint64_t varint();
    ProtoReader sub();             // length-delimited field
    void skip(int wire_type);
    uint64_t fixed(size_t bytes);  // little endian, 4 or 8 bytes

private:
    const uint8_t* p_{nullptr};
    const uint8_t* end_{nullptr};
};

struct PmTilesHeader {
    static constexpr size_t kSize = 127;

    uint64_t root_offset{0}, root_length{0};
    uint64_t metadata_offset{0}, metadata_length{0};
    uint64_t leaf_offset{0};
    uint64_t data_offset{0};
    uint8_t directory_compression{0};  // 1 none, 2 gzip
    uint8_t tile_compression{0};
    uint8_t tile_type{0};  // 1 = vector (MVT)
    int min_zoom{0}, max_zoom{0};
    double west{0.0}, south{0.0}, east{0.0}, north{0.0};  // degrees

    static PmTilesHeader parse(const uint8_t* bytes, size_t size);  // throws MapError
};

class PmTiles {
public:
    explicit PmTiles(const std::string& path);  // throws MapError
    ~PmTiles();
    PmTiles(const PmTiles&) = delete;
    PmTiles& operator=(const PmTiles&) = delete;

    const PmTilesHeader& header() const { return header_; }

    // The map's own credit line as plain text, e.g. "© OpenStreetMap
    // contributors, © Mapterhorn"; empty when the file has none.
    std::string attribution();

    // Uncompressed tile; empty when the map has none there. Throws MapError.
    std::vector<uint8_t> tile(int zoom, uint32_t x, uint32_t y);

    static uint64_t tile_id(int zoom, uint32_t x, uint32_t y);

private:
    struct Entry {
        uint64_t id, run, length, offset;
    };

    std::vector<uint8_t> read(uint64_t offset, uint64_t length) const;
    std::vector<Entry> directory(uint64_t offset, uint64_t length) const;
    static const Entry* find(const std::vector<Entry>& entries, uint64_t id);

    int fd_{-1};
    PmTilesHeader header_;
    std::vector<Entry> root_;
    std::vector<Entry> leaf_;
    uint64_t leaf_offset_{UINT64_MAX};
};

// Value of a string in a flat JSON object, without its HTML tags.
std::string plain_json_text(const std::string& json, const std::string& key);

}  // namespace model
