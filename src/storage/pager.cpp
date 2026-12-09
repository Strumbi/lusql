#include "storage/pager.h"

#include "lusql/error.h"
#include "storage/db_dir.h"

#include <cerrno>
#include <cstring>
#include <string>
#include <utility>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace lusql {

namespace {

[[noreturn]] void ioError(const char* op, const std::filesystem::path& file, int err) {
    throw errors::internal(std::string("storage: I/O error: ") + op + " " + file.string() + ": " +
                           std::strerror(err));
}

std::string tablePrefix(TableId table, std::uint32_t page) {
    return "table " + std::to_string(table) + " page " + std::to_string(page) + ": ";
}

off_t pageOffset(std::uint32_t page_id) {
    return static_cast<off_t>(page_id) * static_cast<off_t>(page::kPageSize);
}

} // namespace

Pager::File::~File() {
    if (fd_ >= 0)
        ::close(fd_);
}

Pager::File::File(File&& o) noexcept : fd_(std::exchange(o.fd_, -1)) {}

Pager::File& Pager::File::operator=(File&& o) noexcept {
    if (this != &o) {
        if (fd_ >= 0)
            ::close(fd_);
        fd_ = std::exchange(o.fd_, -1);
    }
    return *this;
}

Pager::Pager(std::filesystem::path dir) : dir_(std::move(dir)) {}

Pager::~Pager() = default;

std::filesystem::path Pager::pathOf(TableId table) const {
    return dir_ / dbdir::tableFileName(table);
}

int Pager::openFile(TableId table, bool create) {
    auto it = files_.find(table);
    if (it != files_.end())
        return it->second.fd();
    const auto path = pathOf(table);
    int fd = -1;
    bool created = false;
    for (;;) {
        fd = ::open(path.c_str(), O_RDWR);
        if (fd >= 0)
            break;
        if (errno == EINTR)
            continue;
        if (errno != ENOENT)
            ioError("open", path, errno);
        if (!create)
            return -1;
        fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_EXCL, 0644);
        if (fd >= 0) {
            created = true;
            break;
        }
        if (errno == EINTR || errno == EEXIST)
            continue;
        ioError("open", path, errno);
    }
    if (created)
        dir_dirty_ = true;
    files_.emplace(table, File(fd));
    return fd;
}

std::uint32_t Pager::pageCount(TableId table) {
    const int fd = openFile(table, false);
    if (fd < 0)
        return 0;
    struct stat st{};
    if (::fstat(fd, &st) != 0)
        ioError("fstat", pathOf(table), errno);
    const auto size = static_cast<std::uint64_t>(st.st_size);
    if (size % page::kPageSize != 0)
        throw errors::corrupt("table " + std::to_string(table) +
                              ": file size not a multiple of page size");
    return static_cast<std::uint32_t>(size / page::kPageSize);
}

void Pager::read(TableId table, std::uint32_t page_id, page::PageBytes out) {
    const int fd = openFile(table, false);
    if (fd < 0)
        throw errors::corrupt(tablePrefix(table, page_id) + "page beyond end of file");
    std::size_t done = 0;
    while (done < page::kPageSize) {
        const ssize_t n = ::pread(fd, out.data() + done, page::kPageSize - done,
                                  pageOffset(page_id) + static_cast<off_t>(done));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ioError("pread", pathOf(table), errno);
        }
        if (n == 0)
            throw errors::corrupt(tablePrefix(table, page_id) + "page beyond end of file");
        done += static_cast<std::size_t>(n);
    }
    if (!page::verifyChecksum(out))
        throw errors::corrupt(tablePrefix(table, page_id) + "bad checksum");
    if (page::load32(out, 0) != page_id)
        throw errors::corrupt(tablePrefix(table, page_id) + "page_id mismatch");
}

void Pager::write(TableId table, std::uint32_t page_id, page::PageBytes data) {
    const int fd = openFile(table, true);
    page::stampChecksum(data);
    std::size_t done = 0;
    while (done < page::kPageSize) {
        const ssize_t n = ::pwrite(fd, data.data() + done, page::kPageSize - done,
                                   pageOffset(page_id) + static_cast<off_t>(done));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ioError("pwrite", pathOf(table), errno);
        }
        done += static_cast<std::size_t>(n);
    }
}

void Pager::sync(TableId table) {
    auto it = files_.find(table);
    if (it != files_.end()) {
        while (::fsync(it->second.fd()) != 0) {
            if (errno != EINTR)
                ioError("fsync", pathOf(table), errno);
        }
    }
    if (dir_dirty_) {
        dbdir::syncDir(dir_);
        dir_dirty_ = false;
    }
}

void Pager::truncate(TableId table, std::uint32_t pages) {
    if (pages == 0) {
        remove(table);
        return;
    }
    const int fd = openFile(table, false);
    if (fd < 0)
        return;
    const off_t len = pageOffset(pages);
    while (::ftruncate(fd, len) != 0) {
        if (errno != EINTR)
            ioError("ftruncate", pathOf(table), errno);
    }
}

void Pager::remove(TableId table) {
    files_.erase(table);
    const auto path = pathOf(table);
    if (::unlink(path.c_str()) != 0) {
        if (errno != ENOENT)
            ioError("unlink", path, errno);
    } else {
        dir_dirty_ = true;
    }
}

} // namespace lusql
