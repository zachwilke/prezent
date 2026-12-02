#pragma once

#include "db/database.hpp"

#include <cstdint>

namespace prezent::ecosystem {

// Seeds Prezent's built-in 100% Public Domain classic sanctuary hymnal pack idempotently into SQLite FTS5.
// Returns the number of newly inserted hymns.
int32_t seed_public_domain_hymnal(db::Database& db);

} // namespace prezent::ecosystem
