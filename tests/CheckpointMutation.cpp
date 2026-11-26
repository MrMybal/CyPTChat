// Test-only access to the private embedded SQLite symbols, for damaged journal recovery cases.
#include "Vendor/PrivateSymbols.h"
#include <sqlite/sqlite3.h>
#include <filesystem>
#include <stdexcept>
#include <string>
namespace cyptchat::test {
void mutateAttachmentJournal(const std::filesystem::path& path, const std::string& sql) {
    sqlite3* db{};
    const auto name = path.u8string();
    if (sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &db, SQLITE_OPEN_READWRITE, nullptr) !=
        SQLITE_OK) {
        if (db)
            sqlite3_close(db);
        throw std::runtime_error("Cannot open test attachment journal");
    }
    const auto status = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr);
    sqlite3_close(db);
    if (status != SQLITE_OK)
        throw std::runtime_error("Cannot mutate test attachment journal");
}
} // namespace cyptchat::test
