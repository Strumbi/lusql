#include "storage/journal.h"

#include "lusql/error.h"
#include "storage/db_dir.h"
#include "storage/fault.h"
#include "storage/pager.h"

#include <array>
#include <cerrno>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

namespace lusql {

namespace {

constexpr std::array<std::uint8_t, 8> kMagic{'L', 'U', 'S', 'Q', 'L', 'J', 'N', 'L'};
constexpr std::size_t kHeaderLen = 16;
constexpr std::size_t kRecHeaderLen = 16;
constexpr std::size_t kChecksumLen = 8;
constexpr std::uint16_t kVersion = 1;
constexpr std::uint8_t kFileSize = 1;
constexpr std::uint8_t kPage = 2;

[[noreturn]] void ioError(const char* op, const std::filesystem::path& file, int err) {
    throw errors::internal(std::string("storage: I/O error: ") + op + " " + file.string() + ": " +
                           std::strerror(err));
}

std::uint64_t fnv1a64(const std::uint8_t* p, std::size_t n) noexcept {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}

void pwriteAll(int fd, const std::uint8_t* data, std::size_t len, std::uint64_t off,
               const std::filesystem::path& path) {
    std::size_t done = 0;
    while (done < len) {
        const ssize_t n = ::pwrite(fd, data + done, len - done, static_cast<off_t>(off + done));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ioError("pwrite", path, errno);
        }
        done += static_cast<std::size_t>(n);
    }
}

void fsyncFd(int fd, const std::filesystem::path& path) {
    while (::fsync(fd) != 0) {
        if (errno != EINTR)
            ioError("fsync", path, errno);
    }
}

void unlinkIfExists(const std::filesystem::path& path) {
    if (::unlink(path.c_str()) != 0 && errno != ENOENT)
        ioError("unlink", path, errno);
}

struct Rec {
    std::uint8_t type;
    TableId table;
    std::uint32_t value;
    std::size_t payload_off;
};

} // namespace

Journal::Journal(std::filesystem::path dir) : dir_(std::move(dir)) {}

Journal::~Journal() {
    if (fd_ >= 0)
        ::close(fd_);
}

void Journal::openNew() {
    const auto path = dir_ / dbdir::kJournalFile;
    int fd = -1;
    for (;;) {
        // O_TRUNC: zaostali journal bi već bio obrađen replayem pri pokretanju.
        fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0)
            break;
        if (errno != EINTR)
            ioError("open", path, errno);
    }
    std::array<std::uint8_t, kHeaderLen> h{};
    std::memcpy(h.data(), kMagic.data(), kMagic.size());
    page::store16(h, 8, kVersion);
    page::store16(h, 10, static_cast<std::uint16_t>(page::kPageSize));
    page::store32(h, 12, 0);
    try {
        pwriteAll(fd, h.data(), h.size(), 0, path);
    } catch (...) {
        ::close(fd);
        throw;
    }
    fd_ = fd;
    offset_ = kHeaderLen;
    dirty_ = true;
    dir_dirty_ = true;
}

void Journal::append(std::uint8_t type, TableId table, std::uint32_t value,
                     const std::uint8_t* payload, std::uint32_t len) {
    if (fd_ < 0)
        openNew();
    std::vector<std::uint8_t> buf(kRecHeaderLen + len + kChecksumLen, 0);
    buf[0] = type;
    page::store32(buf, 4, table);
    page::store32(buf, 8, value);
    page::store32(buf, 12, len);
    if (len > 0)
        std::memcpy(buf.data() + kRecHeaderLen, payload, len);
    page::store64(buf, kRecHeaderLen + len, fnv1a64(buf.data(), kRecHeaderLen + len));
    pwriteAll(fd_, buf.data(), buf.size(), offset_, dir_ / dbdir::kJournalFile);
    offset_ += buf.size();
    dirty_ = true;
}

void Journal::recordFileSize(TableId table, std::uint32_t pages) {
    append(kFileSize, table, pages, nullptr, 0);
}

void Journal::recordPage(TableId table, std::uint32_t page_id, page::ConstPageBytes original) {
    append(kPage, table, page_id, original.data(), static_cast<std::uint32_t>(original.size()));
}

void Journal::syncIfDirty() {
    if (fd_ < 0)
        return;
    if (dirty_) {
        fsyncFd(fd_, dir_ / dbdir::kJournalFile);
        dirty_ = false;
    }
    if (dir_dirty_) {
        dbdir::syncDir(dir_);
        dir_dirty_ = false;
    }
}

void Journal::discard() {
    if (fd_ < 0)
        return;
    ::close(fd_);
    fd_ = -1;
    offset_ = 0;
    dirty_ = false;
    dir_dirty_ = false;
    unlinkIfExists(dir_ / dbdir::kJournalFile);
    dbdir::syncDir(dir_);
}

void Journal::abandon() noexcept {
    if (fd_ >= 0)
        ::close(fd_);
    fd_ = -1;
    offset_ = 0;
    dirty_ = false;
    dir_dirty_ = false;
}

void Journal::replay(const std::filesystem::path& dir, Pager& pager) {
    const auto jpath = dir / dbdir::kJournalFile;
    const auto bytes = dbdir::readFile(jpath);
    if (!bytes)
        return;
    const std::vector<std::uint8_t>& b = *bytes;

    // Kratak header ili bez magica: nijedan pwrite u .tbl nije prethodio fsync-u journala.
    if (b.size() < kHeaderLen || std::memcmp(b.data(), kMagic.data(), kMagic.size()) != 0) {
        unlinkIfExists(jpath);
        dbdir::syncDir(dir);
        return;
    }
    if (page::load16(b, 8) != kVersion)
        throw errors::corrupt("journal: unsupported version");
    if (page::load16(b, 10) != page::kPageSize)
        throw errors::corrupt("journal: unsupported page size");

    // Prvi skraćeni zapis ili zapis s lošim checksumom je kraj (nikad nije bio sinkroniziran,
    // pa nijedna stranica ne ovisi o njemu). To nije korupcija.
    std::vector<Rec> recs;
    std::size_t pos = kHeaderLen;
    while (pos + kRecHeaderLen <= b.size()) {
        const std::uint32_t len = page::load32(b, pos + 12);
        if (len > b.size() - pos - kRecHeaderLen)
            break;
        const std::size_t body = kRecHeaderLen + len;
        if (b.size() - pos - body < kChecksumLen)
            break;
        if (page::load64(b, pos + body) != fnv1a64(b.data() + pos, body))
            break;
        Rec r{b[pos], page::load32(b, pos + 4), page::load32(b, pos + 8), pos + kRecHeaderLen};
        const bool ok =
            (r.type == kFileSize && len == 0) || (r.type == kPage && len == page::kPageSize);
        if (!ok)
            throw errors::corrupt("journal: bad record");
        recs.push_back(r);
        pos += body + kChecksumLen;
    }

    const auto tablePath = [&](TableId t) { return dir / dbdir::tableFileName(t); };
    const auto exists = [&](TableId t) {
        std::error_code ec;
        return std::filesystem::exists(tablePath(t), ec);
    };

    // Redoslijed: PRVO sve PAGE, TEK ONDA FILE_SIZE (truncate).
    //  - Ako je naredba proširila datoteku, PAGE zapisi vraćaju samo stranice < početne veličine
    //    (nove stranice nemaju original), a truncate zatim odsijeca sve što je naredba dodala.
    //  - Obrnuti redoslijed (truncate pa PAGE) bio bi ispravan samo dok je svaki PAGE < početne
    //    veličine; PAGE-pa-truncate je ispravan i kad datoteka u međuvremenu ima rupu ili je
    //    kraća, jer pwrite preko kraja najprije vrati sadržaj, a truncate tek tada učvrsti
    //    veličinu na početnu. Konačna veličina je uvijek ona s početka naredbe.
    //  - Pager ne brani pwrite iza kraja (stvara rupu), a rupu popunjavaju ostali PAGE zapisi
    //    istog prolaza prije nego što itko čita datoteku.
    // Idempotentnost: svaki korak je "postavi na originalno stanje" (isti bajtovi na isto mjesto,
    // truncate na istu veličinu, unlink); journal se briše tek na kraju. Pad usred oporavka samo
    // ponavlja iste korake.
    std::set<TableId> touched;
    bool first_restored = false;
    for (const Rec& r : recs) {
        touched.insert(r.table);
        if (r.type != kPage || !exists(r.table))
            continue;
        page::PageBuffer buf;
        std::memcpy(buf.data(), b.data() + r.payload_off, page::kPageSize);
        pager.write(r.table, r.value, buf);
        if (!first_restored) {
            first_restored = true;
            fault::crashPoint("mid_recovery");
        }
    }
    std::set<TableId> sized; // vrijedi prvi FILE_SIZE tablice (početak naredbe)
    for (const Rec& r : recs) {
        if (r.type != kFileSize || !sized.insert(r.table).second)
            continue;
        if (r.value == 0) {
            pager.remove(r.table);
        } else if (exists(r.table)) {
            std::error_code ec;
            const auto size = std::filesystem::file_size(tablePath(r.table), ec);
            if (ec)
                throw errors::internal("storage: I/O error: stat " + tablePath(r.table).string() +
                                       ": " + ec.message());
            // Samo skraćivanje; djelomična zadnja stranica (pad usred proširenja) se odsijeca.
            if (size > static_cast<std::uint64_t>(r.value) * page::kPageSize)
                pager.truncate(r.table, r.value);
        }
    }
    for (TableId t : touched)
        pager.sync(t);
    unlinkIfExists(jpath);
    dbdir::syncDir(dir);
}

} // namespace lusql
