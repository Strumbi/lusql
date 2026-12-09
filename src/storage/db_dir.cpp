#include "storage/db_dir.h"

#include "lusql/error.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <system_error>

#include <fcntl.h>
#include <unistd.h>

namespace lusql::dbdir {

namespace {

std::string errnoText(int e) {
    return std::strerror(e);
}

// RAII za deskriptor; zatvara i na iznimku.
class Fd {
  public:
    explicit Fd(int fd) : fd_(fd) {}
    ~Fd() {
        if (fd_ >= 0)
            ::close(fd_);
    }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return fd_; }

  private:
    int fd_;
};

} // namespace

std::filesystem::path openOrCreate(const std::filesystem::path& dir) {
    std::error_code ec;
    const bool exists = std::filesystem::exists(dir, ec);
    if (ec)
        throw errors::internal("storage: cannot stat " + dir.string() + ": " + ec.message());
    if (exists) {
        if (!std::filesystem::is_directory(dir, ec))
            throw errors::internal("storage: " + dir.string() + " is not a directory");
        return dir;
    }
    std::filesystem::create_directories(dir, ec);
    if (ec)
        throw errors::internal("storage: cannot create " + dir.string() + ": " + ec.message());
    return dir;
}

std::string tableFileName(TableId id) {
    return std::to_string(id) + std::string(kTableSuffix);
}

std::optional<TableId> tableIdFromFileName(std::string_view name) {
    if (name.size() <= kTableSuffix.size() ||
        name.substr(name.size() - kTableSuffix.size()) != kTableSuffix)
        return std::nullopt;
    const std::string_view digits = name.substr(0, name.size() - kTableSuffix.size());
    if (digits.empty() || digits.front() == '0' || digits.size() > 10)
        return std::nullopt;
    std::uint64_t v = 0;
    for (char c : digits) {
        if (c < '0' || c > '9')
            return std::nullopt;
        v = v * 10 + static_cast<std::uint64_t>(c - '0');
    }
    if (v == 0 || v > 0xFFFFFFFFULL)
        return std::nullopt;
    return static_cast<TableId>(v);
}

std::vector<TableId> listTableFiles(const std::filesystem::path& dir) {
    std::vector<TableId> ids;
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, ec);
    if (ec)
        throw errors::internal("storage: cannot list " + dir.string() + ": " + ec.message());
    for (const std::filesystem::directory_iterator end; it != end; it.increment(ec)) {
        if (ec)
            throw errors::internal("storage: cannot list " + dir.string() + ": " + ec.message());
        if (auto id = tableIdFromFileName(it->path().filename().string()))
            ids.push_back(*id);
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

std::optional<std::vector<std::uint8_t>> readFile(const std::filesystem::path& path) {
    Fd fd(::open(path.c_str(), O_RDONLY));
    if (fd.get() < 0) {
        if (errno == ENOENT)
            return std::nullopt;
        throw errors::internal("storage: cannot open " + path.string() + ": " + errnoText(errno));
    }
    std::vector<std::uint8_t> out;
    std::uint8_t buf[8192];
    for (;;) {
        const ssize_t n = ::read(fd.get(), buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            throw errors::internal("storage: cannot read " + path.string() + ": " +
                                   errnoText(errno));
        }
        if (n == 0)
            break;
        out.insert(out.end(), buf, buf + n);
    }
    return out;
}

void syncDir(const std::filesystem::path& dir) {
    Fd fd(::open(dir.c_str(), O_RDONLY));
    if (fd.get() < 0)
        throw errors::internal("storage: cannot open " + dir.string() + ": " + errnoText(errno));
    if (::fsync(fd.get()) != 0)
        throw errors::internal("storage: cannot fsync " + dir.string() + ": " + errnoText(errno));
}

} // namespace lusql::dbdir
