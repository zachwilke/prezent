#pragma once

#include "db/database.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace prezent::ecosystem {

// Writes deduplicated CCLI song usage rows to a standard CSV or JSON report file. Takes the rows,
// not the database: the destination may be a slow disk (USB stick, network share) and the caller
// must not hold the engine lock while it is written.
bool write_ccli_report(
    const std::vector<db::CcliUsageRecord>& rows,
    const std::string& dest_path,
    std::string_view format_csv_or_json);

} // namespace prezent::ecosystem
