// lusql_bench — upit s indeksom naspram punog skeniranja (§8, faza 13.1).
// Koristi samo javni API (lusql/...). Izlazni kodovi: 0 = uspjeh, 1 = greška enginea ili provjere
// točnosti, 2 = krivi argumenti. Ubrzanje se nikad ne provjerava, samo ispisuje.

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "lusql/engine.h"
#include "lusql/error.h"
#include "lusql/result.h"
#include "lusql/value.h"
#include "lusql/version.h"

#if defined(__SANITIZE_ADDRESS__)
#define LUSQL_BENCH_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define LUSQL_BENCH_ASAN 1
#endif
#endif
#ifndef LUSQL_BENCH_ASAN
#define LUSQL_BENCH_ASAN 0
#endif

namespace {

#ifdef NDEBUG
constexpr bool kRelease = true;
#else
constexpr bool kRelease = false;
#endif
constexpr bool kAsan = LUSQL_BENCH_ASAN != 0;

volatile std::size_t gSink = 0;

using Pairs = std::vector<std::pair<std::int64_t, std::int64_t>>;

[[noreturn]] void fail(std::string_view what) {
    std::cerr << "bench error: " << what << '\n';
    std::exit(1);
}

lusql::RowSet mustRows(lusql::Engine& e, std::string_view sql) {
    lusql::Result r = e.execute(sql);
    if (auto* err = std::get_if<lusql::Error>(&r))
        fail(std::string(sql) + ": " + err->message);
    auto* rs = std::get_if<lusql::RowSet>(&r);
    if (!rs)
        fail(std::string(sql) + ": expected a row set");
    return std::move(*rs);
}

void mustExec(lusql::Engine& e, std::string_view sql, std::size_t expectAffected = 0) {
    lusql::Result r = e.execute(sql);
    if (auto* err = std::get_if<lusql::Error>(&r))
        fail(std::string(sql.substr(0, 80)) + ": " + err->message);
    if (expectAffected != 0) {
        auto* a = std::get_if<lusql::Affected>(&r);
        if (!a || static_cast<std::size_t>(a->count) != expectAffected)
            fail("unexpected affected count for: " + std::string(sql.substr(0, 80)));
    }
}

std::string mustPlan(lusql::Engine& e, std::string_view sql) {
    auto p = e.explain(sql);
    if (auto* err = std::get_if<lusql::Error>(&p))
        fail(std::string(sql) + ": explain: " + err->message);
    return std::get<std::string>(p);
}

Pairs toPairs(const lusql::RowSet& rs, std::string_view sql) {
    Pairs out;
    out.reserve(rs.rows.size());
    for (const auto& row : rs.rows) {
        if (row.size() != 2 || !std::holds_alternative<std::int64_t>(row[0]) ||
            !std::holds_alternative<std::int64_t>(row[1]))
            fail("unexpected row shape: " + std::string(sql));
        out.emplace_back(std::get<std::int64_t>(row[0]), std::get<std::int64_t>(row[1]));
    }
    std::sort(out.begin(), out.end());
    return out;
}

struct Query {
    std::string label;
    std::vector<std::string> idxSql; // nad bench_idx (rotiraju se)
    std::vector<std::string> seqSql; // nad bench_seq
    std::size_t expected;            // očekivani broj redaka po upitu (SIZE_MAX = ne provjeravaj)
    std::string idxPlan;             // podniz koji mora biti u planu
    bool equality;
};

struct Row {
    std::size_t n;
    std::string label;
    std::size_t rowsOut;
    double seqMedian, idxMedian, seqMin, idxMin;
};

double median(std::vector<double> t) {
    auto mid = t.begin() + static_cast<std::ptrdiff_t>(t.size() / 2);
    std::nth_element(t.begin(), mid, t.end());
    return *mid;
}

void check(lusql::Engine& e, const Query& q) {
    for (std::size_t i = 0; i < q.idxSql.size(); ++i) {
        const std::string plan = mustPlan(e, q.idxSql[i]);
        if (plan.find(q.idxPlan) == std::string::npos)
            fail("plan for " + q.idxSql[i] + " lacks '" + q.idxPlan + "':\n" + plan);
        const std::string splan = mustPlan(e, q.seqSql[i]);
        if (splan.find("SeqScan(bench_seq)") == std::string::npos)
            fail("plan for " + q.seqSql[i] + " lacks SeqScan(bench_seq):\n" + splan);
        lusql::RowSet a = mustRows(e, q.idxSql[i]);
        lusql::RowSet b = mustRows(e, q.seqSql[i]);
        Pairs pa = toPairs(a, q.idxSql[i]);
        Pairs pb = toPairs(b, q.seqSql[i]);
        const bool bad = a.columns != b.columns || pa != pb ||
                         (q.expected != static_cast<std::size_t>(-1) && pa.size() != q.expected);
        if (bad)
            fail(std::to_string(pa.size()) + " rows, " + q.idxSql[i] +
                 ": index=" + std::to_string(pa.size()) + " seq=" + std::to_string(pb.size()) +
                 " (expected " + std::to_string(q.expected) + ")");
    }
}

Row measure(lusql::Engine& e, const Query& q, std::size_t n, int warmup, int reps) {
    const std::size_t k = q.idxSql.size();
    for (int i = 0; i < warmup; ++i) {
        gSink += mustRows(e, q.idxSql[static_cast<std::size_t>(i) % k]).rows.size();
        gSink += mustRows(e, q.seqSql[static_cast<std::size_t>(i) % k]).rows.size();
    }
    std::vector<double> ti, ts;
    ti.reserve(static_cast<std::size_t>(reps));
    ts.reserve(static_cast<std::size_t>(reps));
    std::size_t rowsOut = 0;
    for (int i = 0; i < reps; ++i) {
        const std::size_t j = static_cast<std::size_t>(i) % k;
        auto a0 = std::chrono::steady_clock::now();
        lusql::Result ra = e.execute(q.idxSql[j]);
        auto a1 = std::chrono::steady_clock::now();
        auto b0 = std::chrono::steady_clock::now();
        lusql::Result rb = e.execute(q.seqSql[j]);
        auto b1 = std::chrono::steady_clock::now();
        auto* sa = std::get_if<lusql::RowSet>(&ra);
        auto* sb = std::get_if<lusql::RowSet>(&rb);
        if (!sa || !sb)
            fail("measured query failed: " + q.idxSql[j]);
        if (sa->rows.size() != sb->rows.size())
            fail("row count differs while measuring: " + q.idxSql[j]);
        gSink += sa->rows.size() + sb->rows.size();
        rowsOut = sa->rows.size();
        ti.push_back(std::chrono::duration<double, std::micro>(a1 - a0).count());
        ts.push_back(std::chrono::duration<double, std::micro>(b1 - b0).count());
    }
    return {n,
            q.label,
            rowsOut,
            median(ts),
            median(ti),
            *std::min_element(ts.begin(), ts.end()),
            *std::min_element(ti.begin(), ti.end())};
}

void runSize(std::size_t n, int warmup, int reps, std::vector<Row>& out) {
    lusql::Engine e = lusql::Engine::inMemory();
    mustExec(e, "CREATE TABLE bench_idx (id INTEGER, age INTEGER, name TEXT)");
    mustExec(e, "CREATE TABLE bench_seq (id INTEGER, age INTEGER, name TEXT)");

    std::mt19937_64 rng(20261212);
    Pairs data;
    data.reserve(n);
    std::size_t range2 = 0, range50 = 0;
    for (std::size_t i = 1; i <= n; ++i) {
        const auto age = static_cast<std::int64_t>(rng() % 100);
        data.emplace_back(static_cast<std::int64_t>(i), age);
        if (age >= 40 && age <= 41)
            ++range2;
        if (age <= 49)
            ++range50;
    }
    std::vector<std::int64_t> keys;
    for (int i = 0; i < 8; ++i)
        keys.push_back(static_cast<std::int64_t>(1 + rng() % n));

    auto t0 = std::chrono::steady_clock::now();
    constexpr std::size_t kBatch = 1000;
    for (std::size_t s = 0; s < n; s += kBatch) {
        const std::size_t end = std::min(n, s + kBatch);
        std::string body;
        for (std::size_t i = s; i < end; ++i) {
            if (i != s)
                body += ", ";
            body += "(" + std::to_string(data[i].first) + ", " + std::to_string(data[i].second) +
                    ", 'u" + std::to_string(data[i].first) + "')";
        }
        mustExec(e, "INSERT INTO bench_idx VALUES " + body, end - s);
        mustExec(e, "INSERT INTO bench_seq VALUES " + body, end - s);
    }
    auto t1 = std::chrono::steady_clock::now();
    mustExec(e, "CREATE INDEX bench_idx_id ON bench_idx(id) USING HASH");
    mustExec(e, "CREATE INDEX bench_idx_age ON bench_idx(age) USING BTREE");
    auto t2 = std::chrono::steady_clock::now();
    std::cout << "load: " << n << " rows x2 tables in " << std::fixed << std::setprecision(1)
              << std::chrono::duration<double, std::milli>(t1 - t0).count()
              << " ms, CREATE INDEX x2 in "
              << std::chrono::duration<double, std::milli>(t2 - t1).count() << " ms\n";

    auto build = [](const std::string& table, const std::string& pred) {
        return "SELECT id, age FROM " + table + " WHERE " + pred;
    };
    std::vector<Query> qs;
    {
        Query q{"id = K (HASH)", {}, {}, 1, "IndexScan(bench_idx, bench_idx_id", true};
        for (auto key : keys) {
            const std::string p = "id = " + std::to_string(key);
            q.idxSql.push_back(build("bench_idx", p));
            q.seqSql.push_back(build("bench_seq", p));
        }
        qs.push_back(std::move(q));
    }
    auto rangeQuery = [&](const char* label, const char* pred, std::size_t expected) {
        Query q{label,    {build("bench_idx", pred)},           {build("bench_seq", pred)},
                expected, "IndexScan(bench_idx, bench_idx_age", false};
        qs.push_back(std::move(q));
    };
    rangeQuery("age BETWEEN 40 AND 41 (BTREE)", "age BETWEEN 40 AND 41", range2);
    rangeQuery("age BETWEEN 0 AND 49 (BTREE)", "age BETWEEN 0 AND 49", range50);

    for (const auto& q : qs)
        check(e, q);
    for (const auto& q : qs)
        out.push_back(measure(e, q, n, warmup, reps));
}

void usage(std::ostream& os) {
    os << "usage: lusql_bench [--rows <n>]... [--reps <n>] [--warmup <n>]\n"
          "  --rows <n>    table size (repeatable, at least 100; default 10000 and 100000)\n"
          "  --reps <n>    measured repetitions per query (at least 1; default 31)\n"
          "  --warmup <n>  unmeasured warm-up runs (default 5)\n";
}

bool parseNum(const char* s, std::size_t& v) {
    std::string_view sv(s);
    auto [p, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), v);
    return ec == std::errc{} && p == sv.data() + sv.size();
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::size_t> sizes;
    std::size_t reps = 31, warmup = 5;
    for (int i = 1; i < argc; ++i) {
        std::string_view a = argv[i];
        if (a == "--help" || a == "-h") {
            usage(std::cout);
            return 0;
        }
        if (a != "--rows" && a != "--reps" && a != "--warmup") {
            usage(std::cerr);
            return 2;
        }
        std::size_t v = 0;
        if (i + 1 >= argc || !parseNum(argv[i + 1], v)) {
            std::cerr << "lusql_bench: " << a << " needs a non-negative integer\n";
            return 2;
        }
        ++i;
        if (a == "--rows") {
            if (v < 100) {
                std::cerr << "lusql_bench: --rows must be at least 100\n";
                return 2;
            }
            sizes.push_back(v);
        } else if (a == "--reps") {
            if (v < 1) {
                std::cerr << "lusql_bench: --reps must be at least 1\n";
                return 2;
            }
            reps = v;
        } else {
            warmup = v;
        }
    }
    if (sizes.empty())
        sizes = {10000, 100000};

    if (!kRelease)
        std::cerr << "warning: not a Release build (NDEBUG off); timings are not representative\n";
    if (kAsan)
        std::cerr << "warning: built with AddressSanitizer; timings are not representative\n";

    std::cout << "lusql_bench " << lusql::version()
              << "  build: " << (kRelease ? "Release" : "non-Release")
              << "  sanitizers: " << (kAsan ? "on" : "off") << "  warmup=" << warmup
              << " reps=" << reps << '\n';

    std::vector<Row> rows;
    for (std::size_t n : sizes)
        runSize(n, static_cast<int>(warmup), static_cast<int>(reps), rows);

    std::cout << '\n'
              << std::left << std::setw(9) << "rows" << std::setw(32) << "query" << std::right
              << std::setw(9) << "rows_out" << std::setw(15) << "seq_median_us" << std::setw(15)
              << "idx_median_us" << std::setw(10) << "speedup" << '\n';
    for (const auto& r : rows) {
        const double sp = r.idxMedian > 0 ? r.seqMedian / r.idxMedian : 0.0;
        std::cout << std::left << std::setw(9) << r.n << std::setw(32) << r.label << std::right
                  << std::setw(9) << r.rowsOut << std::setw(15) << std::fixed
                  << std::setprecision(1) << r.seqMedian << std::setw(15) << r.idxMedian
                  << std::setw(9) << sp << "x\n";
    }
    std::cout << "(min us seq/idx:";
    for (const auto& r : rows)
        std::cout << " " << r.n << "/" << r.label.substr(0, r.label.find(' ')) << ":"
                  << std::setprecision(1) << r.seqMin << "/" << r.idxMin;
    std::cout << ")\nchecksum: " << gSink << '\n';
    return 0;
}
