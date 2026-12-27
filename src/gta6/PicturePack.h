// vicex\vehicle-pictures.bin: a small picture of every vehicle, for the
// spawner (tools/dev/vehicle-pictures.py packs it and says how it's laid out).
// Only the list of what's in it is kept in memory; a picture is read from the
// disk when its vehicle is picked. Nothing here depends on Windows.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace vicex::gta6 {

class PicturePack {
public:
    // False, and empty, when the file isn't there or isn't whole.
    bool Open(const std::filesystem::path& file) {
        file_ = file;
        entries_.clear();
        std::ifstream in(file, std::ios::binary | std::ios::ate);
        const std::streamoff size = in ? static_cast<std::streamoff>(in.tellg()) : 0;
        char head[16] = {};
        if (size < 16 || !in.seekg(0) || !in.read(head, sizeof(head)) || std::memcmp(head, "VXPICS01", 8) != 0) return false;
        std::uint32_t count = 0;
        std::memcpy(&count, head + 8, sizeof(count));
        if (count == 0 || count > kMost || size < 16 + static_cast<std::streamoff>(count) * 16) return false;
        std::vector<Entry> entries(count);
        if (!in.read(reinterpret_cast<char*>(entries.data()), static_cast<std::streamsize>(count * sizeof(Entry)))) return false;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const Entry& e = entries[i];
            if (e.size == 0 || e.size > kMostBytes || static_cast<std::streamoff>(e.at) + static_cast<std::streamoff>(e.size) > size ||
                (i > 0 && entries[i - 1].key >= e.key)) {
                return false;
            }
        }
        entries_ = std::move(entries);
        return true;
    }
    std::size_t Count() const { return entries_.size(); }
    bool Has(std::uint64_t key) const { return Find(key) != nullptr; }
    // The picture's JPEG; empty when there's none or it can't be read.
    std::vector<std::uint8_t> Read(std::uint64_t key) const {
        const Entry* e = Find(key);
        if (e == nullptr) return {};
        std::vector<std::uint8_t> out(e->size);
        std::ifstream in(file_, std::ios::binary);
        if (!in || !in.seekg(e->at) || !in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()))) return {};
        return out;
    }

private:
    struct Entry {
        std::uint64_t key;
        std::uint32_t at, size;
    };
    static_assert(sizeof(Entry) == 16);
    static constexpr std::uint32_t kMost = 4096, kMostBytes = 1u << 20;
    const Entry* Find(std::uint64_t key) const {
        const auto it = std::lower_bound(entries_.begin(), entries_.end(), key, [](const Entry& e, std::uint64_t k) { return e.key < k; });
        return it != entries_.end() && it->key == key ? &*it : nullptr;
    }
    std::filesystem::path file_;
    std::vector<Entry> entries_;
};

}  // namespace vicex::gta6
