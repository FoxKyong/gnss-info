/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "pmtiles.h"

#include <zlib.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

namespace model {
namespace {

// Far more than any tile or directory of a sane map; stops damaged lengths.
constexpr uint64_t kMaxBlock = 16u << 20;
constexpr int kMaxDirectoryDepth = 4;

std::vector<uint8_t> gunzip(const std::vector<uint8_t>& in) {
    z_stream z{};
    if (inflateInit2(&z, 15 + 32) != Z_OK) {
        throw MapError("cannot start zlib");
    }
    std::vector<uint8_t> out;
    int rc = Z_OK;
    try {
        out.resize(std::max<size_t>(in.size() * 3, 4096));
        z.next_in = const_cast<Bytef*>(in.data());
        z.avail_in = static_cast<uInt>(in.size());
        do {
            if (z.total_out == out.size()) {
                if (out.size() > kMaxBlock) {
                    throw MapError("compressed block too large");
                }
                out.resize(out.size() * 2);
            }
            z.next_out = out.data() + z.total_out;
            z.avail_out = static_cast<uInt>(out.size() - z.total_out);
            rc = inflate(&z, Z_NO_FLUSH);
        } while (rc == Z_OK);
    }
    catch (...) {
        inflateEnd(&z);
        throw;
    }
    const size_t size = z.total_out;
    inflateEnd(&z);
    if (rc != Z_STREAM_END) {
        throw MapError("damaged compressed data");
    }
    out.resize(size);
    return out;
}

std::vector<uint8_t> unpack(std::vector<uint8_t> bytes, uint8_t compression) {
    return compression == 2 ? gunzip(bytes) : std::move(bytes);
}

void append_utf8(std::string& out, uint32_t code) {
    if (code < 0x80) {
        out += static_cast<char>(code);
    }
    else if (code < 0x800) {
        out += static_cast<char>(0xc0 | code >> 6);
        out += static_cast<char>(0x80 | (code & 63));
    }
    else {
        out += static_cast<char>(0xe0 | code >> 12);
        out += static_cast<char>(0x80 | (code >> 6 & 63));
        out += static_cast<char>(0x80 | (code & 63));
    }
}

}  // namespace

uint64_t ProtoReader::varint() {
    uint64_t value = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (p_ >= end_) {
            throw MapError("truncated map data");
        }
        const uint8_t byte = *p_++;
        value |= static_cast<uint64_t>(byte & 127) << shift;
        if (byte < 128) {
            return value;
        }
    }
    throw MapError("bad number in map data");
}

ProtoReader ProtoReader::sub() {
    const uint64_t length = varint();
    if (length > size()) {
        throw MapError("truncated map data");
    }
    ProtoReader part(p_, p_ + length);
    p_ += length;
    return part;
}

uint64_t ProtoReader::fixed(size_t bytes) {
    if (size() < bytes) {
        throw MapError("truncated map data");
    }
    uint64_t value = 0;
    for (size_t i = 0; i < bytes; ++i) {
        value |= static_cast<uint64_t>(p_[i]) << (8 * i);
    }
    p_ += bytes;
    return value;
}

void ProtoReader::skip(int wire_type) {
    switch (wire_type) {
        case 0: varint(); break;
        case 1: fixed(8); break;
        case 2: sub(); break;
        case 5: fixed(4); break;
        default: throw MapError("bad field in map data");
    }
}

PmTilesHeader PmTilesHeader::parse(const uint8_t* bytes, size_t size) {
    if (size < kSize || std::memcmp(bytes, "PMTiles", 7) != 0) {
        throw MapError("not a PMTiles file");
    }
    if (bytes[7] != 3) {
        throw MapError("PMTiles version " + std::to_string(bytes[7]) + " is not supported");
    }
    const auto u64 = [bytes](size_t at) { return ProtoReader(bytes + at, bytes + at + 8).fixed(8); };
    const auto degrees = [bytes](size_t at) {
        return static_cast<int32_t>(static_cast<uint32_t>(ProtoReader(bytes + at, bytes + at + 4).fixed(4))) / 1e7;
    };
    PmTilesHeader h;
    h.root_offset = u64(8);
    h.root_length = u64(16);
    h.metadata_offset = u64(24);
    h.metadata_length = u64(32);
    h.leaf_offset = u64(40);
    h.data_offset = u64(56);
    h.directory_compression = bytes[97];
    h.tile_compression = bytes[98];
    h.tile_type = bytes[99];
    h.min_zoom = bytes[100];
    h.max_zoom = bytes[101];
    h.west = degrees(102);
    h.south = degrees(106);
    h.east = degrees(110);
    h.north = degrees(114);
    if (h.tile_type != 1) {
        throw MapError("not a vector map");
    }
    // 0 = unknown: such files are not compressed or fail later with a clear error.
    if (h.directory_compression > 2 || h.tile_compression > 2) {
        throw MapError("compression of the map is not supported");
    }
    if (h.max_zoom > 20 || h.min_zoom > h.max_zoom) {
        throw MapError("bad zoom range in the map");
    }
    return h;
}

PmTiles::PmTiles(const std::string& path) : fd_(open(path.c_str(), O_RDONLY | O_CLOEXEC)) {
    if (fd_ < 0) {
        throw MapError(std::strerror(errno));
    }
    try {
        const auto bytes = read(0, PmTilesHeader::kSize);
        header_ = PmTilesHeader::parse(bytes.data(), bytes.size());
        root_ = directory(header_.root_offset, header_.root_length);
    }
    catch (...) {
        close(fd_);  // the destructor does not run
        throw;
    }
}

PmTiles::~PmTiles() {
    close(fd_);
}

std::vector<uint8_t> PmTiles::read(uint64_t offset, uint64_t length) const {
    if (length > kMaxBlock || offset > static_cast<uint64_t>(INT64_MAX) - kMaxBlock) {
        throw MapError("bad block in the map");
    }
    std::vector<uint8_t> bytes(length);
    size_t done = 0;
    while (done < length) {
        const ssize_t n = pread(fd_, bytes.data() + done, length - done, static_cast<off_t>(offset + done));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            throw MapError(std::strerror(errno));
        }
        if (n == 0) {
            throw MapError("the map file is incomplete");
        }
        done += static_cast<size_t>(n);
    }
    return bytes;
}

std::vector<PmTiles::Entry> PmTiles::directory(uint64_t offset, uint64_t length) const {
    const auto bytes = unpack(read(offset, length), header_.directory_compression);
    ProtoReader r(bytes.data(), bytes.data() + bytes.size());
    const uint64_t count = r.varint();
    if (count > bytes.size() / 4) {  // four numbers of at least one byte each
        throw MapError("bad directory in the map");
    }
    std::vector<Entry> entries(count);
    uint64_t id = 0;
    for (auto& e : entries) e.id = id += r.varint();
    for (auto& e : entries) e.run = r.varint();
    for (auto& e : entries) e.length = r.varint();
    for (size_t i = 0; i < entries.size(); ++i) {
        const uint64_t value = r.varint();
        if (value == 0 && i == 0) {
            throw MapError("bad directory in the map");
        }
        entries[i].offset = value == 0 ? entries[i - 1].offset + entries[i - 1].length : value - 1;
    }
    return entries;
}

const PmTiles::Entry* PmTiles::find(const std::vector<Entry>& entries, uint64_t id) {
    auto it = std::upper_bound(entries.begin(), entries.end(), id,
                               [](uint64_t value, const Entry& e) { return value < e.id; });
    return it == entries.begin() ? nullptr : &*--it;
}

std::vector<uint8_t> PmTiles::tile(int zoom, uint32_t x, uint32_t y) {
    const uint64_t id = tile_id(zoom, x, y);
    const Entry* entry = find(root_, id);
    for (int depth = 0; entry && entry->run == 0; ++depth) {
        if (depth >= kMaxDirectoryDepth) {
            throw MapError("bad directory in the map");
        }
        const uint64_t offset = entry->offset;
        if (leaf_offset_ != offset) {
            const uint64_t length = entry->length;
            leaf_offset_ = UINT64_MAX;  // stays so when reading fails
            leaf_ = directory(header_.leaf_offset + offset, length);
            leaf_offset_ = offset;
        }
        entry = find(leaf_, id);
    }
    if (!entry || id - entry->id >= entry->run) {
        return {};
    }
    return unpack(read(header_.data_offset + entry->offset, entry->length), header_.tile_compression);
}

uint64_t PmTiles::tile_id(int zoom, uint32_t x, uint32_t y) {
    uint64_t id = ((uint64_t{1} << (2 * zoom)) - 1) / 3;  // all tiles of the lower zooms
    // Then the position on the Hilbert curve.
    for (uint64_t s = (uint64_t{1} << zoom) / 2; s > 0; s /= 2) {
        const uint64_t rx = (x & s) != 0;
        const uint64_t ry = (y & s) != 0;
        id += s * s * ((3 * rx) ^ ry);
        x &= static_cast<uint32_t>(s - 1);
        y &= static_cast<uint32_t>(s - 1);
        if (!ry) {
            if (rx) {
                x = static_cast<uint32_t>(s - 1) - x;
                y = static_cast<uint32_t>(s - 1) - y;
            }
            std::swap(x, y);
        }
    }
    return id;
}

std::string PmTiles::attribution() {
    if (header_.metadata_length == 0) {
        return {};
    }
    const auto bytes = unpack(read(header_.metadata_offset, header_.metadata_length), header_.directory_compression);
    return plain_json_text(std::string(bytes.begin(), bytes.end()), "attribution");
}

std::string plain_json_text(const std::string& json, const std::string& key) {
    size_t at = json.find('"' + key + '"');
    if (at == std::string::npos) {
        return {};
    }
    at = json.find_first_not_of(" \t\r\n:", at + key.size() + 2);
    if (at == std::string::npos || json[at] != '"') {
        return {};
    }
    std::string text;
    for (++at; at < json.size() && json[at] != '"'; ++at) {
        if (json[at] != '\\') {
            text += json[at];
            continue;
        }
        if (++at >= json.size()) {
            break;
        }
        if (json[at] == 'u' && at + 4 < json.size()) {
            append_utf8(text, static_cast<uint32_t>(std::strtoul(json.substr(at + 1, 4).c_str(), nullptr, 16)));
            at += 4;
        }
        else {
            text += json[at] == 'n' || json[at] == 't' ? ' ' : json[at];
        }
    }

    std::string plain;
    bool tag = false;
    for (const char ch : text) {
        if (ch == '<') tag = true;
        else if (ch == '>' && tag) tag = false;
        else if (!tag) plain += ch;
    }
    const std::pair<const char*, const char*> entities[] = {{"&copy;", "©"}, {"&#169;", "©"}, {"&nbsp;", " "}, {"&amp;", "&"}};
    for (const auto& [entity, replacement] : entities) {
        for (size_t p = 0; (p = plain.find(entity, p)) != std::string::npos; p += std::strlen(replacement)) {
            plain.replace(p, std::strlen(entity), replacement);
        }
    }
    return plain;
}

}  // namespace model
