#include "storage/table_heap.h"

#include "lusql/error.h"
#include "storage/page_format.h"

#include <algorithm>
#include <string>

namespace lusql {

namespace {

using page::Slot;
using page::SlottedPage;

std::string ridText(RID r) {
    return "(" + std::to_string(r.page) + "," + std::to_string(r.slot) + ")";
}

std::string pageWhere(TableId id, std::uint32_t page) {
    return "table " + std::to_string(id) + " page " + std::to_string(page);
}

[[noreturn]] void outOfRange(TableId id, RID rid) {
    throw errors::internal("storage: rid " + ridText(rid) + " out of range in table " +
                           std::to_string(id));
}

[[noreturn]] void isDeleted(TableId id, RID rid) {
    throw errors::internal("storage: rid " + ridText(rid) + " is deleted in table " +
                           std::to_string(id));
}

[[noreturn]] void badRecord(TableId id, RID rid) {
    throw errors::corrupt("table " + std::to_string(id) + " rid " + ridText(rid) + ": bad record");
}

// Pinira data stranicu i provjerava tip i page_id.
PageHandle fetchData(PageSource& src, TableId id, std::uint32_t page_id) {
    PageHandle h = src.fetch(page_id);
    const SlottedPage sp(h.data());
    if (sp.pageType() != page::kTypeData)
        throw errors::corrupt(pageWhere(id, page_id) + ": bad page type");
    if (sp.pageId() != page_id)
        throw errors::corrupt(pageWhere(id, page_id) + ": page_id mismatch");
    return h;
}

PageHandle fetchMeta(PageSource& src, TableId id) {
    PageHandle h = src.fetch(0);
    if (!page::metaValid(h.data(), id))
        throw errors::corrupt("table " + std::to_string(id) + ": bad header");
    return h;
}

// Čita slot uz provjeru zastavica i granica (jeftina provjera samo tog slota).
Slot readSlot(const SlottedPage& sp, TableId id, std::uint32_t page_id, std::size_t i) {
    if (i >= sp.slotCount())
        throw errors::corrupt(pageWhere(id, page_id) + ": bad slot " + std::to_string(i));
    const Slot s = sp.slot(i);
    bool ok = s.flags == page::kLive || s.flags == page::kDeleted || s.flags == page::kForwarded ||
              s.flags == page::kMoved;
    if (ok) {
        if (s.flags == page::kDeleted) {
            ok = s.length == 0;
        } else {
            const std::size_t a = page::allocSize(s.length);
            ok = s.length != 0 && (s.flags != page::kForwarded || s.length == page::kMinAlloc) &&
                 s.offset >= sp.freePtr() && std::size_t{s.offset} + a <= page::kPageSize;
        }
    }
    if (!ok)
        throw errors::corrupt(pageWhere(id, page_id) + ": bad slot " + std::to_string(i));
    return s;
}

std::vector<std::uint8_t> copyRecord(const SlottedPage& sp, std::size_t slot) {
    const auto r = sp.record(slot);
    return std::vector<std::uint8_t>(r.begin(), r.end());
}

// Pinira ciljnu stranicu forwarda iz home slota i provjerava da je cilj MOVED.
PageHandle fetchTarget(PageSource& src, TableId id, RID home, const SlottedPage& home_page,
                       std::size_t slot, std::uint16_t& target_slot) {
    const auto [tp, ts] = home_page.forwardTarget(slot);
    if (tp == 0 || tp >= src.pageCount())
        badRecord(id, home);
    PageHandle h = fetchData(src, id, tp);
    const SlottedPage sp(h.data());
    if (ts >= sp.slotCount() || sp.slot(ts).flags != page::kMoved)
        badRecord(id, home);
    (void)readSlot(sp, id, tp, ts);
    target_slot = ts;
    return h;
}

struct Home {
    PageHandle page;
    Slot slot;
};

Home locate(PageSource& src, TableId id, RID rid) {
    if (rid.page == 0 || rid.page >= src.pageCount())
        outOfRange(id, rid);
    Home h{fetchData(src, id, rid.page), {}};
    const SlottedPage sp(h.page.data());
    if (rid.slot >= sp.slotCount())
        outOfRange(id, rid);
    h.slot = readSlot(sp, id, rid.page, rid.slot);
    if (h.slot.flags == page::kDeleted || h.slot.flags == page::kMoved)
        isDeleted(id, rid);
    return h;
}

// Skup stranica za koje je već najavljen write() (najviše tri, pa linearna
// pretraga).
class Announced {
  public:
    explicit Announced(PageSource& src) : src_(src) {}
    void write(std::uint32_t page_id) {
        if (std::find(ids_.begin(), ids_.end(), page_id) != ids_.end())
            return;
        src_.write(page_id);
        ids_.push_back(page_id);
    }

  private:
    PageSource& src_;
    std::vector<std::uint32_t> ids_;
};

PageHandle appendData(PageSource& src) {
    const std::uint32_t id = src.pageCount();
    PageHandle h = src.append();
    SlottedPage::init(h.data(), id);
    h.markDirty();
    return h;
}

// Odredište novog zapisa: zadnja data stranica ako stane, inače nova. `fresh`
// je true za novu.
PageHandle pickDest(PageSource& src, TableId id, std::size_t len, bool& fresh) {
    const std::uint32_t n = src.pageCount();
    if (n >= 2) {
        PageHandle last = fetchData(src, id, n - 1);
        if (SlottedPage(last.data()).canInsert(len)) {
            fresh = false;
            return last;
        }
    }
    fresh = true;
    return appendData(src);
}

} // namespace

void checkRecordSize(std::size_t size) {
    if (size > page::kMaxRecord) {
        throw errors::unsupported("row too large: " + std::to_string(size) +
                                  " bytes, page limit is " + std::to_string(page::kMaxRecord) +
                                  " bytes");
    }
}

// ---- insert ----

TableHeap::PreparedInsert TableHeap::prepareInsert(std::span<const std::uint8_t> rec) {
    checkRecordSize(rec.size());
    PreparedInsert p;
    p.rec.assign(rec.begin(), rec.end());
    Announced ann(*src_);

    if (src_->pageCount() == 0) {
        p.meta = src_->append();
        page::initMeta(p.meta.data(), 0, id_);
        p.meta.markDirty();
        p.page = appendData(*src_);
    } else {
        p.meta = fetchMeta(*src_, id_);
        ann.write(0);
        const std::uint32_t n = src_->pageCount();
        bool fresh = true;
        if (n >= 2) {
            p.page = fetchData(*src_, id_, n - 1);
            fresh = !SlottedPage(p.page.data()).canInsert(rec.size());
        }
        if (fresh)
            p.page = appendData(*src_);
        else
            ann.write(n - 1);
    }
    p.rid = RID{p.page.pageId(), SlottedPage(p.page.data()).slotCount()};
    return p;
}

void TableHeap::PreparedInsert::apply() noexcept {
    SlottedPage sp(page.data());
    sp.insert(rec, page::kLive);
    page::setMetaLiveRows(meta.data(), page::metaLiveRows(meta.data()) + 1);
    page.markDirty();
    meta.markDirty();
}

// ---- update ----

TableHeap::PreparedUpdate TableHeap::prepareUpdate(RID rid, std::span<const std::uint8_t> rec) {
    checkRecordSize(rec.size());
    Home home = locate(*src_, id_, rid);
    PreparedUpdate p;
    p.rid = rid;
    p.slot = rid.slot;
    p.rec.assign(rec.begin(), rec.end());
    Announced ann(*src_);
    const SlottedPage hsp(home.page.data());

    if (home.slot.flags == page::kLive) {
        ann.write(rid.page);
        if (hsp.canUpdate(rid.slot, rec.size())) {
            p.kind = PreparedUpdate::Kind::InPlace;
            p.page = std::move(home.page);
            return p;
        }
        bool fresh = true;
        p.dest = pickDest(*src_, id_, rec.size(), fresh);
        if (!fresh)
            ann.write(p.dest.pageId());
        p.kind = PreparedUpdate::Kind::MoveFromHome;
        p.page = std::move(home.page);
        return p;
    }

    // kForwarded
    std::uint16_t ts = 0;
    PageHandle target = fetchTarget(*src_, id_, rid, hsp, rid.slot, ts);
    ann.write(target.pageId());
    if (SlottedPage(target.data()).canUpdate(ts, rec.size())) {
        p.kind = PreparedUpdate::Kind::InPlace;
        p.slot = ts;
        p.page = std::move(target);
        return p;
    }
    bool fresh = true;
    p.dest = pickDest(*src_, id_, rec.size(), fresh);
    if (!fresh)
        ann.write(p.dest.pageId());
    ann.write(rid.page);
    p.kind = PreparedUpdate::Kind::Relocate;
    p.page = std::move(home.page);
    p.old_target = std::move(target);
    p.old_target_slot = ts;
    return p;
}

void TableHeap::PreparedUpdate::apply() noexcept {
    switch (kind) {
    case Kind::InPlace:
        SlottedPage(page.data()).update(slot, rec);
        page.markDirty();
        break;
    case Kind::MoveFromHome: {
        const std::uint16_t idx = SlottedPage(dest.data()).insert(rec, page::kMoved);
        SlottedPage(page.data()).setForward(slot, dest.pageId(), idx);
        page.markDirty();
        dest.markDirty();
        break;
    }
    case Kind::Relocate: {
        const std::uint16_t idx = SlottedPage(dest.data()).insert(rec, page::kMoved);
        SlottedPage(old_target.data()).markDeleted(old_target_slot);
        SlottedPage(page.data()).setForward(slot, dest.pageId(), idx);
        page.markDirty();
        dest.markDirty();
        old_target.markDirty();
        break;
    }
    }
}

// ---- remove ----

TableHeap::PreparedRemove TableHeap::prepareRemove(RID rid) {
    Home home = locate(*src_, id_, rid);
    PreparedRemove p;
    p.rid = rid;
    Announced ann(*src_);
    p.meta = fetchMeta(*src_, id_);
    ann.write(0);
    ann.write(rid.page);
    if (home.slot.flags == page::kForwarded) {
        p.target =
            fetchTarget(*src_, id_, rid, SlottedPage(home.page.data()), rid.slot, p.target_slot);
        ann.write(p.target.pageId());
    }
    p.page = std::move(home.page);
    return p;
}

void TableHeap::PreparedRemove::apply() noexcept {
    SlottedPage(page.data()).markDeleted(rid.slot);
    page.markDirty();
    if (target.valid()) {
        SlottedPage(target.data()).markDeleted(target_slot);
        target.markDirty();
    }
    const std::uint64_t live = page::metaLiveRows(meta.data());
    page::setMetaLiveRows(meta.data(), live > 0 ? live - 1 : 0);
    meta.markDirty();
}

// ---- get, liveRows ----

std::vector<std::uint8_t> TableHeap::get(RID rid) {
    Home home = locate(*src_, id_, rid);
    const SlottedPage hsp(home.page.data());
    if (home.slot.flags == page::kLive)
        return copyRecord(hsp, rid.slot);
    std::uint16_t ts = 0;
    PageHandle target = fetchTarget(*src_, id_, rid, hsp, rid.slot, ts);
    return copyRecord(SlottedPage(target.data()), ts);
}

std::uint64_t TableHeap::liveRows() {
    if (src_->pageCount() == 0)
        return 0;
    return page::metaLiveRows(fetchMeta(*src_, id_).data());
}

// ---- Cursor ----

std::optional<std::pair<RID, std::vector<std::uint8_t>>> TableHeap::Cursor::next() {
    while (!closed_) {
        if (!cur_.valid()) {
            if (page_ >= src_->pageCount())
                return std::nullopt;
            cur_ = fetchData(*src_, id_, page_);
            slot_ = 0;
        }
        const SlottedPage sp(cur_.data());
        while (slot_ < sp.slotCount()) {
            const std::uint16_t i = slot_++;
            const Slot s = readSlot(sp, id_, page_, i);
            const RID rid{page_, i};
            if (s.flags == page::kLive)
                return std::pair{rid, copyRecord(sp, i)};
            if (s.flags == page::kForwarded) {
                std::uint16_t ts = 0;
                PageHandle target = fetchTarget(*src_, id_, rid, sp, i, ts);
                return std::pair{rid, copyRecord(SlottedPage(target.data()), ts)};
            }
            // kDeleted i kMoved: preskoči (MOVED se vidi samo preko svog home slota).
        }
        cur_.release();
        ++page_;
    }
    return std::nullopt;
}

void TableHeap::Cursor::close() noexcept {
    cur_.release();
    closed_ = true;
}

} // namespace lusql
