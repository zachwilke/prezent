#include "ecosystem/ccli_reporter.hpp"
#include "importers/common/path_utf8.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace prezent::ecosystem {

namespace {

std::string csv_escape(std::string_view s) {
    bool needs_quotes = false;
    for (char c : s) {
        if (c == ',' || c == '"' || c == '\n' || c == '\r') {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes) return std::string(s);
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
    }
    return out;
}

} // namespace

bool write_ccli_report(
    const std::vector<db::CcliUsageRecord>& rows,
    const std::string& dest_path,
    std::string_view format_csv_or_json) {
    if (dest_path.empty()) return false;

    std::string fmt(format_csv_or_json);
    std::transform(fmt.begin(), fmt.end(), fmt.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    std::ofstream f(importers::path_from_utf8(dest_path), std::ios::binary | std::ios::trunc);
    if (!f) return false;

    if (fmt == "json") {
        f << "{\n  \"report_type\": \"prezent_ccli_usage\",\n  \"entries\": [\n";
        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& r = rows[i];
            if (i > 0) f << ",\n";
            f << "    {\"service_date\":\"" << json_escape(r.service_date)
              << "\",\"song_title\":\"" << json_escape(r.song_title)
              << "\",\"author\":\"" << json_escape(r.author)
              << "\",\"ccli_number\":\"" << json_escape(r.ccli_number)
              << "\",\"display_count\":" << r.display_count << "}";
        }
        f << "\n  ]\n}\n";
    } else {
        f << "Service Date,Song Title,Author,CCLI Number,Display Count\n";
        for (const auto& r : rows) {
            f << csv_escape(r.service_date) << ","
              << csv_escape(r.song_title) << ","
              << csv_escape(r.author) << ","
              << csv_escape(r.ccli_number) << ","
              << r.display_count << "\n";
        }
    }
    return f.good();
}

} // namespace prezent::ecosystem
