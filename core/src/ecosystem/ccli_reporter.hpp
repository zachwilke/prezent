#pragma once

#include "db/database.hpp"

#include <string>
#include <string_view>

namespace prezent::ecosystem {

// Exports deduplicated CCLI song usage logs to standard CSV or JSON report files.
bool export_ccli_report(
    const db::Database& db,
    const std::string& dest_path,
    std::string_view format_csv_or_json);

} // namespace prezent::ecosystem
