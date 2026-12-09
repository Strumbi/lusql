#include "cli/format.h"

#include <algorithm>
#include <variant>

#include "lusql/value.h"

namespace lusql::cli {
namespace {

std::string escapeCell(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out += c;
        }
    }
    return out;
}

// Broj UTF-8 znakova (preskače continuation bajtove).
std::size_t displayWidth(const std::string& s) {
    std::size_t n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) {
            ++n;
        }
    }
    return n;
}

bool rightAligned(Type t) {
    return t == Type::Integer || t == Type::Double;
}

std::string pad(const std::string& s, std::size_t width, bool right) {
    std::size_t w = displayWidth(s);
    std::string fill(width > w ? width - w : 0, ' ');
    return right ? fill + s : s + fill;
}

void rtrim(std::string& s) {
    while (!s.empty() && s.back() == ' ') {
        s.pop_back();
    }
}

std::string plural(std::size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

} // namespace

std::string formatRowSet(const RowSet& rs) {
    const std::size_t ncol = rs.columns.size();
    std::vector<std::string> headers;
    std::vector<std::size_t> widths(ncol, 0);
    for (std::size_t c = 0; c < ncol; ++c) {
        headers.push_back(escapeCell(rs.columns[c].name));
        widths[c] = displayWidth(headers[c]);
    }
    std::vector<std::vector<std::string>> cells;
    for (const Row& row : rs.rows) {
        std::vector<std::string> line;
        for (std::size_t c = 0; c < ncol; ++c) {
            line.push_back(c < row.size() ? escapeCell(toString(row[c])) : "NULL");
            widths[c] = std::max(widths[c], displayWidth(line[c]));
        }
        cells.push_back(std::move(line));
    }

    auto emit = [&](const std::vector<std::string>& line) {
        std::string out;
        for (std::size_t c = 0; c < ncol; ++c) {
            if (c > 0) {
                out += " | ";
            }
            out += pad(line[c], widths[c], rightAligned(rs.columns[c].type));
        }
        rtrim(out);
        return out + "\n";
    };

    std::string out = emit(headers);
    std::string sep;
    for (std::size_t c = 0; c < ncol; ++c) {
        if (c > 0) {
            sep += "-+-";
        }
        sep += std::string(widths[c], '-');
    }
    out += sep + "\n";
    for (const auto& line : cells) {
        out += emit(line);
    }
    out += "(" + plural(rs.rows.size(), "row", "rows") + ")\n";
    return out;
}

std::string formatError(const Error& e) {
    return "error: " + e.message + "\n";
}

std::string formatResult(const Result& r) {
    if (const auto* rs = std::get_if<RowSet>(&r)) {
        return formatRowSet(*rs);
    }
    if (const auto* a = std::get_if<Affected>(&r)) {
        return plural(a->count, "row", "rows") + " affected\n";
    }
    if (std::holds_alternative<Ok>(r)) {
        return "OK\n";
    }
    return formatError(std::get<Error>(r));
}

std::string formatTableInfo(const TableInfo& info) {
    std::string out = "TABLE " + info.name + "\n";
    for (const ColumnInfo& c : info.columns) {
        out += "  " + c.name + " " + std::string(typeName(c.type)) + "\n";
    }
    for (const IndexInfo& i : info.indexes) {
        out += "INDEX " + i.name + " " + i.kind + " ON " + info.name + " (" + i.column + ")\n";
    }
    return out;
}

std::string formatTableList(const std::vector<std::string>& names) {
    if (names.empty()) {
        return "(no tables)\n";
    }
    std::string out;
    for (const auto& n : names) {
        out += n + "\n";
    }
    return out;
}

} // namespace lusql::cli
