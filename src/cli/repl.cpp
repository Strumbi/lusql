#include "cli/repl.h"

#include <exception>
#include <istream>
#include <ostream>
#include <string>
#include <variant>

#include "cli/format.h"
#include "lusql/version.h"

namespace lusql::cli {
namespace {

// Izvršava jednu naredbu; try/catch je pojas i naramenice povrh Engineovog ugovora (korak 10.4).
bool runOne(Engine& engine, const StatementText& st, std::ostream& out) {
    try {
        Result r = engine.execute(st.text, st.start);
        out << formatResult(r);
        return !std::holds_alternative<Error>(r);
    } catch (const std::exception& e) {
        out << "error: internal error: " << e.what() << '\n';
    } catch (...) {
        out << "error: internal error: unknown exception\n";
    }
    return false;
}

std::string trim(std::string_view s) {
    const char* ws = " \t\r\n";
    auto b = s.find_first_not_of(ws);
    if (b == std::string_view::npos) {
        return {};
    }
    auto e = s.find_last_not_of(ws);
    return std::string(s.substr(b, e - b + 1));
}

void metaPlan(Engine& engine, const std::string& arg, std::ostream& out) {
    auto stmts = splitStatements(arg);
    if (stmts.empty()) {
        out << "error: usage: .plan <sql>\n";
        return;
    }
    if (stmts.size() > 1) {
        out << "error: .plan takes a single statement\n";
        return;
    }
    auto r = engine.explain(stmts[0].text, stmts[0].start);
    if (const auto* e = std::get_if<Error>(&r)) {
        out << formatError(*e);
    } else {
        out << std::get<std::string>(r); // explain() već završava s '\n'
    }
}

void metaStats(const Engine& engine, std::ostream& out) {
    StorageStats s = engine.storageStats();
    if (!s.pool) {
        out << "stats: in-memory storage (no buffer pool)\n";
        return;
    }
    const PoolStatsView& p = *s.pool;
    out << "buffer pool: " << p.capacity << " pages, resident " << p.resident << ", max resident "
        << p.maxResident << '\n'
        << "hits: " << p.hits << '\n'
        << "misses: " << p.misses << '\n'
        << "evictions: " << p.evictions << '\n';
}

// Vraća true ako treba izaći.
bool runMeta(Engine& engine, const std::string& line, std::ostream& out) {
    std::string body = trim(line);
    auto sp = body.find_first_of(" \t");
    std::string cmd = body.substr(0, sp);
    std::string arg = sp == std::string::npos ? std::string() : trim(body.substr(sp));

    if (cmd == ".exit") {
        return true;
    }
    if (cmd == ".help") {
        out << helpText();
    } else if (cmd == ".tables") {
        out << formatTableList(engine.tables());
    } else if (cmd == ".schema") {
        if (arg.empty() || arg.find_first_of(" \t") != std::string::npos) {
            out << "error: usage: .schema <table>\n";
        } else {
            auto r = engine.describe(arg);
            if (const auto* e = std::get_if<Error>(&r)) {
                out << formatError(*e);
            } else {
                out << formatTableInfo(std::get<TableInfo>(r));
            }
        }
    } else if (cmd == ".plan") {
        metaPlan(engine, arg, out);
    } else if (cmd == ".stats") {
        if (!arg.empty()) {
            out << "error: usage: .stats\n";
        } else {
            metaStats(engine, out);
        }
    } else {
        out << "error: unknown command: " << cmd << " (try .help)\n";
    }
    return false;
}

} // namespace

std::string bannerText() {
    return "lusql " + std::string(version()) +
           " - SQL engine\nType .help for help, .exit to quit. Statements end with ';'.\n";
}

std::string helpText() {
    return "Commands:\n"
           "  .help             show this help\n"
           "  .tables           list tables\n"
           "  .schema <table>   show columns, types and indexes of a table\n"
           "  .plan <sql>       show the execution plan of a statement\n"
           "  .stats            show buffer pool statistics\n"
           "  .exit             quit\n"
           "SQL statements end with ';' and may span several lines.\n";
}

int runScript(Engine& engine, std::string_view sql, std::ostream& out) {
    int failed = 0;
    for (const StatementText& st : splitStatements(sql)) {
        if (!runOne(engine, st, out)) {
            ++failed;
        }
    }
    return failed;
}

void runRepl(Engine& engine, std::istream& in, std::ostream& out, bool prompts) {
    out << bannerText();
    std::string buffer; // neterminirani ostatak naredbe
    std::string line;
    for (;;) {
        if (prompts) {
            out << (buffer.empty() ? "lusql> " : "   ...> ") << std::flush;
        }
        if (!std::getline(in, line)) {
            break;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (buffer.empty() && !trim(line).empty() && trim(line)[0] == '.') {
            if (runMeta(engine, line, out)) {
                return;
            }
            continue;
        }
        buffer += line;
        buffer += '\n';
        auto stmts = splitStatements(buffer);
        if (stmts.empty()) { // prazno ili samo komentar
            buffer.clear();
            continue;
        }
        std::string rest;
        for (const StatementText& st : stmts) {
            if (st.terminated) {
                runOne(engine, st, out);
            } else {
                rest = st.text + "\n";
            }
        }
        buffer = std::move(rest);
    }
    if (!buffer.empty()) { // EOF usred naredbe: izvrši je kao script mode
        runScript(engine, buffer, out);
    }
    if (prompts) {
        out << '\n';
    }
}

} // namespace lusql::cli
