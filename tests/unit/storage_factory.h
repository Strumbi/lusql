#pragma once

// Tvornica storagea za parametrizirane testove (korak 11c.6): isti testovi se pokreću nad
// InMemoryStorage i nad PersistentStorage. StorageEngine je ugovor, a ne opis jedne izvedbe.
//
// - Persistent uvijek koristi mali pool (kTestPoolPages = 16), da se evikcija stvarno događa i
//   u testovima s malo podataka. Nema zastavice koja gasi fsync: testovi idu istim putem
//   trajnosti kao produkcija.
// - Svaki test dobiva vlastiti jedinstveni privremeni direktorij (mkdtemp) koji RAII briše.
// - RID-ovi NISU isti: InMemoryStorage počinje od (0,0), PersistentStorage od (1,0) (stranica 0
//   je meta). Testovi zato nikad ne hardkodiraju RID, nego provjeravaju redoslijed i jednakost.
// - Redoslijed članova u fixtureu: TempDir ide PRIJE storagea/Enginea (uništava se zadnji), jer
//   PersistentStorage drži flock i otvorene datoteke u tom direktoriju.

#include "lusql/engine.h"
#include "storage/in_memory_storage.h"
#include "storage/persistent_storage.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace lusql::testutil {

enum class StorageKind { Memory, Persistent };

inline constexpr std::size_t kTestPoolPages = 16;

inline const char* kindName(StorageKind k) {
    return k == StorageKind::Memory ? "Memory" : "Persistent";
}

inline const std::vector<StorageKind>& allStorageKinds() {
    static const std::vector<StorageKind> kinds{StorageKind::Memory, StorageKind::Persistent};
    return kinds;
}

// Za INSTANTIATE_TEST_SUITE_P: imena Suite/Memory.Test, Suite/Persistent.Test.
struct StorageKindName {
    std::string operator()(const ::testing::TestParamInfo<StorageKind>& i) const {
        return kindName(i.param);
    }
};

// Jedinstveni privremeni direktorij koji se briše pri uništenju (i ako test padne).
class TempDir {
  public:
    TempDir() {
        std::error_code ec;
        std::string tmpl =
            (std::filesystem::temp_directory_path(ec) / "lusql_param_XXXXXX").string();
        std::vector<char> buf(tmpl.begin(), tmpl.end());
        buf.push_back('\0');
        const char* made = ::mkdtemp(buf.data());
        if (made == nullptr) {
            throw std::runtime_error("TempDir: mkdtemp failed");
        }
        path_ = made;
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::permissions(path_, std::filesystem::perms::owner_all,
                                     std::filesystem::perm_options::add, ec);
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const { return path_; }

  private:
    std::filesystem::path path_;
};

// Čisti storage zadane vrste. Persistent: PersistentStorage::open(dir, 16) (flock, bez
// catalog.bin).
inline std::unique_ptr<StorageEngine> makeStorage(StorageKind kind, const TempDir& dir,
                                                  std::size_t poolPages = kTestPoolPages) {
    if (kind == StorageKind::Memory) {
        return std::make_unique<InMemoryStorage>();
    }
    return PersistentStorage::open(dir.path(), poolPages);
}

// Engine nad storageom zadane vrste (cijeli pipeline). Persistent: Engine::persistent(dir, pool
// 16).
inline Engine makeEngine(StorageKind kind, const TempDir& dir,
                         std::size_t poolPages = kTestPoolPages) {
    if (kind == StorageKind::Memory) {
        return Engine::inMemory();
    }
    PersistentOptions opts;
    opts.poolPages = poolPages;
    return Engine::persistent(dir.path().string(), opts);
}

} // namespace lusql::testutil
