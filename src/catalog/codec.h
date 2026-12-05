// Interni binarni codec (little-endian, bajt po bajt) i FNV-1a-64. Izdvojen da ga mogu
// koristiti testovi i faza 11. Ovisi samo o standardnoj biblioteci.
//
// Format catalog datoteke v1:
//   magic    8 B  "LUSQLCAT"
//   version  u16  = 1
//   payload:
//     nextTableId u32
//     tableCount  u32
//     po tablici (u poretku ključa, kao listTables):
//       id u32, name str, colCount u32, {name str, type u8}...,
//       idxCount u32, {name str, column str, kind u8}...   // table se ne sprema (vlasnik)
//   checksum u64  FNV-1a-64 nad svim prethodnim bajtovima (magic + version + payload)
//   str = u32 duljina + sirovi bajtovi (bez escapiranja i terminatora)
//   tagovi tipa: 0=Integer 1=Text 2=Boolean 3=Double; kind: 0=Hash 1=BTree
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lusql::codec {

inline std::uint64_t fnv1a64(std::span<const std::uint8_t> bytes) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    for (std::uint8_t b : bytes) {
        h ^= b;
        h *= 1099511628211ULL;
    }
    return h;
}

class Writer {
  public:
    void u8(std::uint8_t v) { buf_.push_back(v); }
    void u16(std::uint16_t v) { le(v, 2); }
    void u32(std::uint32_t v) { le(v, 4); }
    void u64(std::uint64_t v) { le(v, 8); }
    void bytes(std::string_view s) {
        for (char c : s) {
            buf_.push_back(static_cast<std::uint8_t>(c));
        }
    }
    void str(std::string_view s) {
        u32(static_cast<std::uint32_t>(s.size()));
        bytes(s);
    }
    const std::vector<std::uint8_t>& data() const noexcept { return buf_; }
    std::vector<std::uint8_t> take() { return std::move(buf_); }

  private:
    void le(std::uint64_t v, int n) {
        for (int i = 0; i < n; ++i) {
            buf_.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF));
        }
    }
    std::vector<std::uint8_t> buf_;
};

// Reader nikad ne čita preko kraja: ok() postaje false i vraćaju se nule/prazan string.
class Reader {
  public:
    explicit Reader(std::span<const std::uint8_t> data) noexcept : data_(data) {}

    std::uint8_t u8() { return static_cast<std::uint8_t>(le(1)); }
    std::uint16_t u16() { return static_cast<std::uint16_t>(le(2)); }
    std::uint32_t u32() { return static_cast<std::uint32_t>(le(4)); }
    std::uint64_t u64() { return le(8); }
    // Duljina se provjerava prije alokacije.
    std::string str() {
        std::uint32_t n = u32();
        if (!ok_ || n > remaining()) {
            ok_ = false;
            return {};
        }
        std::string s(reinterpret_cast<const char*>(data_.data() + pos_), n);
        pos_ += n;
        return s;
    }
    std::size_t remaining() const noexcept { return data_.size() - pos_; }
    bool ok() const noexcept { return ok_; }

  private:
    std::uint64_t le(int n) {
        if (!ok_ || remaining() < static_cast<std::size_t>(n)) {
            ok_ = false;
            return 0;
        }
        std::uint64_t v = 0;
        for (int i = 0; i < n; ++i) {
            v |= static_cast<std::uint64_t>(data_[pos_ + i]) << (8 * i);
        }
        pos_ += static_cast<std::size_t>(n);
        return v;
    }
    std::span<const std::uint8_t> data_;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

} // namespace lusql::codec
