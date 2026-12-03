#pragma once

#include <sqlite3.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

namespace prezent::importers {

// A third-party SQLite file (OpenLP songs.sqlite, EasyWorship Songs.db / SongWords.db / Themes.db)
// opened for import.
//
// The schema of such a file is as untrusted as its rows: a "table" we query may really be a view
// over an endless recursive CTE, columns may be computed by expensive expressions, and they may
// name collations only the original application registers. The connection is therefore read-only
// and defensive, refuses views and triggers, does not trust schema-supplied SQL functions, caps
// value sizes, and charges every step() against one time budget and every value against one byte
// budget, so no file can make an import run or allocate without bound.
class UntrustedSqlite {
public:
    static constexpr int kMaxValueBytes = 8 * 1024 * 1024;               // per column value
    static constexpr uint64_t kMaxTotalBytes = 256ULL * 1024ULL * 1024ULL; // all values read from one file
    static constexpr int64_t kMaxRows = 250000;                           // per query (enforced by callers)
    static constexpr std::chrono::seconds kTimeBudget{15};                // total time inside sqlite3_step
    // Tests only: a non-zero value replaces kTimeBudget (in milliseconds) for files opened afterwards.
    static inline std::atomic<int64_t> test_time_budget_ms{0};

    UntrustedSqlite() = default;
    UntrustedSqlite(const UntrustedSqlite&) = delete;
    UntrustedSqlite& operator=(const UntrustedSqlite&) = delete;
    ~UntrustedSqlite() { close(); }

    bool open(const std::string& path_utf8) {
        close();
        if (sqlite3_open_v2(path_utf8.c_str(), &db_, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
            close();
            return false;
        }
#ifdef SQLITE_DBCONFIG_DEFENSIVE
        sqlite3_db_config(db_, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr);
#endif
#ifdef SQLITE_DBCONFIG_TRUSTED_SCHEMA
        sqlite3_db_config(db_, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
#endif
#ifdef SQLITE_DBCONFIG_ENABLE_VIEW
        sqlite3_db_config(db_, SQLITE_DBCONFIG_ENABLE_VIEW, 0, nullptr);
#endif
        sqlite3_db_config(db_, SQLITE_DBCONFIG_ENABLE_TRIGGER, 0, nullptr);
        sqlite3_limit(db_, SQLITE_LIMIT_LENGTH, kMaxValueBytes);
        sqlite3_limit(db_, SQLITE_LIMIT_ATTACHED, 0);
        // No memory-mapped I/O (a file truncated mid-read would fault) and verify cell bounds.
        sqlite3_exec(db_, "PRAGMA mmap_size=0; PRAGMA cell_size_check=ON;", nullptr, nullptr, nullptr);
        sqlite3_progress_handler(db_, 1000, &UntrustedSqlite::on_progress, this);
        // EasyWorship declares its text columns COLLATE UTF8_U_CI, which only EasyWorship
        // registers; without a stand-in any ORDER BY / comparison on them fails to prepare.
        sqlite3_collation_needed(db_, nullptr, &UntrustedSqlite::on_collation_needed);
        const int64_t test_ms = test_time_budget_ms.load();
        remaining_ = test_ms > 0 ? Clock::duration(std::chrono::milliseconds(test_ms)) : Clock::duration(kTimeBudget);
        bytes_left_ = kMaxTotalBytes;
        return true;
    }

    void close() {
        if (db_) sqlite3_close_v2(db_);
        db_ = nullptr;
    }

    // True only when `name` is a real table: not a view and not a virtual table posing as one.
    bool is_plain_table(const char* name) {
        sqlite3_stmt* stmt = prepare(
            "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?1 COLLATE NOCASE AND sql NOT LIKE 'create virtual%'");
        if (!stmt) return false;
        sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
        const bool found = step(stmt) == SQLITE_ROW;
        sqlite3_finalize(stmt);
        return found;
    }

    // nullptr when the statement does not compile against this file's schema. Finalize with sqlite3_finalize.
    sqlite3_stmt* prepare(const char* sql) {
        sqlite3_stmt* stmt = nullptr;
        if (!db_ || sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            sqlite3_finalize(stmt);
            return nullptr;
        }
        return stmt;
    }

    // sqlite3_step charged against the time budget: returns SQLITE_INTERRUPT once it is spent.
    int step(sqlite3_stmt* stmt) {
        const auto started = Clock::now();
        deadline_ = started + remaining_;
        const int rc = sqlite3_step(stmt);
        const auto spent = Clock::now() - started;
        remaining_ = (spent >= remaining_) ? Clock::duration::zero() : remaining_ - spent;
        return rc;
    }

    // Column value as bytes / as text (text stops at the first NUL), charged against the byte
    // budget. Once the budget is spent every value reads as empty and limits_hit() turns true.
    std::string column_blob(sqlite3_stmt* stmt, int idx) {
        const void* data = sqlite3_column_blob(stmt, idx);
        const int bytes = sqlite3_column_bytes(stmt, idx);
        if (!data || bytes <= 0) return {};
        if (static_cast<uint64_t>(bytes) > bytes_left_) {
            bytes_left_ = 0;
            return {};
        }
        bytes_left_ -= static_cast<uint64_t>(bytes);
        return std::string(static_cast<const char*>(data), static_cast<size_t>(bytes));
    }
    std::string column_text(sqlite3_stmt* stmt, int idx) {
        std::string s = column_blob(stmt, idx);
        s.resize(std::strlen(s.c_str()));
        return s;
    }

    // True when an import stopped early because the file ran into the time or byte budget.
    bool limits_hit() const { return bytes_left_ == 0 || remaining_ == Clock::duration::zero(); }

private:
    using Clock = std::chrono::steady_clock;

    static int on_progress(void* self) {
        return Clock::now() >= static_cast<const UntrustedSqlite*>(self)->deadline_ ? 1 : 0;
    }
    static void on_collation_needed(void*, sqlite3* db, int, const char* name) {
        sqlite3_create_collation(db, name, SQLITE_UTF8, nullptr, &UntrustedSqlite::compare_nocase);
    }
    // Stand-in for unknown collations: ASCII case-insensitive, like the built-in NOCASE.
    static int compare_nocase(void*, int len_a, const void* a, int len_b, const void* b) {
        const int common = len_a < len_b ? len_a : len_b;
        const int c = sqlite3_strnicmp(static_cast<const char*>(a), static_cast<const char*>(b), common);
        return c != 0 ? c : len_a - len_b;
    }

    sqlite3* db_ = nullptr;
    Clock::time_point deadline_{};
    Clock::duration remaining_{};
    uint64_t bytes_left_ = 0;
};

} // namespace prezent::importers
