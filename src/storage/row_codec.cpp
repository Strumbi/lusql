#include "storage/row_codec.h"

#include "lusql/error.h"
#include "storage/page_format.h"

#include <bit>
#include <limits>
#include <string>

namespace lusql {

namespace {

constexpr std::size_t kMaxCols = 65535;

std::size_t bitmapSize(std::size_t cols) {
    return (cols + 7) / 8;
}

void checkRow(const Row& row, std::span<const Type> types) {
    if (row.size() > kMaxCols)
        throw errors::internal("storage: row has too many values: " + std::to_string(row.size()));
    if (row.size() > types.size()) {
        throw errors::internal("storage: row has " + std::to_string(row.size()) +
                               " values, table has " + std::to_string(types.size()) + " columns");
    }
    for (std::size_t i = 0; i < row.size(); ++i) {
        if (!isNull(row[i]) && typeOf(row[i]) != types[i])
            throw errors::internal("storage: type mismatch at column " + std::to_string(i));
    }
}

} // namespace

std::size_t encodedSize(const Row& row, std::span<const Type> types) {
    checkRow(row, types);
    std::size_t n = 2 + bitmapSize(row.size());
    for (std::size_t i = 0; i < row.size(); ++i) {
        const Value& v = row[i];
        if (isNull(v))
            continue;
        switch (types[i]) {
        case Type::Integer:
        case Type::Double:
            n += 8;
            break;
        case Type::Boolean:
            n += 1;
            break;
        case Type::Text:
            n += 4 + std::get<std::string>(v).size();
            break;
        }
    }
    return n;
}

std::vector<std::uint8_t> encodeRow(const Row& row, std::span<const Type> types) {
    const std::size_t size = encodedSize(row, types);
    std::vector<std::uint8_t> out(size, 0);
    std::span<std::uint8_t> b(out);
    page::store16(b, 0, static_cast<std::uint16_t>(row.size()));
    const std::size_t bitmap = 2;
    std::size_t pos = bitmap + bitmapSize(row.size());
    for (std::size_t i = 0; i < row.size(); ++i) {
        const Value& v = row[i];
        if (isNull(v)) {
            out[bitmap + i / 8] = static_cast<std::uint8_t>(out[bitmap + i / 8] | (1u << (i % 8)));
            continue;
        }
        switch (types[i]) {
        case Type::Integer:
            page::store64(b, pos, static_cast<std::uint64_t>(std::get<std::int64_t>(v)));
            pos += 8;
            break;
        case Type::Double:
            page::store64(b, pos, std::bit_cast<std::uint64_t>(std::get<double>(v)));
            pos += 8;
            break;
        case Type::Boolean:
            out[pos++] = std::get<bool>(v) ? 1 : 0;
            break;
        case Type::Text: {
            const std::string& s = std::get<std::string>(v);
            if (s.size() > std::numeric_limits<std::uint32_t>::max())
                throw errors::unsupported("text value too large");
            page::store32(b, pos, static_cast<std::uint32_t>(s.size()));
            pos += 4;
            for (char c : s)
                out[pos++] = static_cast<std::uint8_t>(c);
            break;
        }
        }
    }
    return out;
}

std::optional<Row> decodeRow(std::span<const std::uint8_t> bytes, std::span<const Type> types) {
    if (bytes.size() < 2)
        return std::nullopt;
    const std::size_t cols = page::load16(bytes, 0);
    if (cols > types.size())
        return std::nullopt;
    const std::size_t bitmap = 2;
    std::size_t pos = bitmap + bitmapSize(cols);
    if (pos > bytes.size())
        return std::nullopt;
    Row row;
    row.reserve(cols);
    for (std::size_t i = 0; i < cols; ++i) {
        if ((bytes[bitmap + i / 8] >> (i % 8)) & 1u) {
            row.emplace_back(kNull);
            continue;
        }
        switch (types[i]) {
        case Type::Integer:
            if (bytes.size() - pos < 8)
                return std::nullopt;
            row.emplace_back(static_cast<std::int64_t>(page::load64(bytes, pos)));
            pos += 8;
            break;
        case Type::Double:
            if (bytes.size() - pos < 8)
                return std::nullopt;
            row.emplace_back(std::bit_cast<double>(page::load64(bytes, pos)));
            pos += 8;
            break;
        case Type::Boolean:
            if (bytes.size() - pos < 1 || bytes[pos] > 1)
                return std::nullopt;
            row.emplace_back(bytes[pos] == 1);
            pos += 1;
            break;
        case Type::Text: {
            if (bytes.size() - pos < 4)
                return std::nullopt;
            const std::size_t len = page::load32(bytes, pos);
            pos += 4;
            if (bytes.size() - pos < len)
                return std::nullopt;
            row.emplace_back(std::string(reinterpret_cast<const char*>(bytes.data() + pos), len));
            pos += len;
            break;
        }
        }
    }
    if (pos != bytes.size())
        return std::nullopt;
    return row;
}

} // namespace lusql
