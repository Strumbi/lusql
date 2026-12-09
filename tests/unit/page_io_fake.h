// Lažni PageIO za testove BufferPoola (korak 11b.2): stranice u memoriji, brojači read/write
// poziva po ključu, redoslijed zapisa i mogućnost bacanja na zahtjev.
#pragma once

#include "lusql/error.h"
#include "storage/page_io.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace lusql::testing {

struct PageKeyLess {
    bool operator()(const PageKey& a, const PageKey& b) const {
        return a.table != b.table ? a.table < b.table : a.page < b.page;
    }
};

class FakePageIO final : public PageIO {
  public:
    std::uint32_t pageCount(TableId table) override {
        std::uint32_t n = 0;
        for (const auto& [k, v] : disk_)
            if (k.table == table && k.page + 1 > n)
                n = k.page + 1;
        return n;
    }

    void read(TableId table, std::uint32_t page_id, page::PageBytes out) override {
        const PageKey key{table, page_id};
        ++reads_[key];
        ++total_reads;
        if (fail_read.count(key))
            throw errors::internal("fake: read failed");
        auto it = disk_.find(key);
        if (it == disk_.end())
            throw errors::corrupt("fake: no such page");
        std::copy(it->second.begin(), it->second.end(), out.begin());
    }

    void write(TableId table, std::uint32_t page_id, page::PageBytes data) override {
        const PageKey key{table, page_id};
        ++writes_[key];
        ++total_writes;
        if (fail_write.count(key))
            throw errors::internal("fake: write failed");
        page::PageBuffer copy{};
        std::copy(data.begin(), data.end(), copy.begin());
        disk_[key] = copy;
        write_order.push_back(key);
    }

    // Postavlja "stanje na disku" bez brojanja poziva.
    void seed(PageKey key, std::uint8_t fill) {
        page::PageBuffer p{};
        p.fill(fill);
        disk_[key] = p;
    }

    bool onDisk(PageKey key) const { return disk_.count(key) != 0; }
    const page::PageBuffer& diskPage(PageKey key) const { return disk_.at(key); }

    int reads(PageKey key) const {
        auto it = reads_.find(key);
        return it == reads_.end() ? 0 : it->second;
    }
    int writes(PageKey key) const {
        auto it = writes_.find(key);
        return it == writes_.end() ? 0 : it->second;
    }

    int total_reads = 0;
    int total_writes = 0;
    std::vector<PageKey> write_order;
    std::set<PageKey, PageKeyLess> fail_read;
    std::set<PageKey, PageKeyLess> fail_write;

  private:
    std::map<PageKey, page::PageBuffer, PageKeyLess> disk_;
    std::map<PageKey, int, PageKeyLess> reads_;
    std::map<PageKey, int, PageKeyLess> writes_;
};

} // namespace lusql::testing
