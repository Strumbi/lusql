#include "storage/pool_page_source.h"

#include "lusql/error.h"

#include <string>

namespace lusql {

PoolPageSource::PoolPageSource(BufferPool& pool, Pager& pager, TableId table)
    : pool_(pool), pager_(pager), table_(table), count_(pager.pageCount(table)) {}

// Brojač je izvor istine, a ne veličina datoteke: stranice dodane kroz append() žive samo u
// poolu (prljave) dok ih ne izbaci flush ili eviction, pa datoteka kasni za stvarnim brojem
// stranica. Čitanje veličine svaki put vratilo bi premalo i append() bi dodijelio već
// zauzet page_id. Usto je to jedan syscall manje po pozivu.
std::uint32_t PoolPageSource::pageCount() {
    return count_;
}

PageHandle PoolPageSource::fetch(std::uint32_t page_id) {
    if (page_id >= count_)
        throw errors::internal("storage: page " + std::to_string(page_id) + " is out of range (" +
                               std::to_string(count_) + " pages)");
    return pool_.fetch(PageKey{table_, page_id});
}

PageHandle PoolPageSource::append() {
    // Brojač raste tek nakon uspješnog create(), pa neuspjeh ne ostavlja rupu.
    PageHandle h = pool_.create(PageKey{table_, count_});
    ++count_;
    return h;
}

void PoolPageSource::write(std::uint32_t) {
    // TODO(11c.2): ovdje se kači rollback journal. Prije prve izmjene stranice u naredbi treba
    // spremiti njezinu staru sliku (pool_.fetch + journal.record) i tek onda pustiti izmjenu.
    // Prljavost se ne označava ovdje: to radi PageHandle::markDirty() u TableHeapu, a fetch
    // ovdje bi lažno povećao hits.
    (void)pager_;
}

} // namespace lusql
