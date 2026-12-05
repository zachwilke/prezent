#pragma once

#include "db/database.hpp"

#include <cstdint>

namespace prezent::ecosystem {

// Adds the built-in public-domain hymnal (the Open Hymnal Project's public-domain hymns, about 265) to the
// "Public Domain Hymnal" library, skipping titles the library already has. Returns the number added.
int32_t seed_public_domain_hymnal(db::Database& db);

} // namespace prezent::ecosystem
