#pragma once

#include <string>
#include <string_view>

namespace prezent::importers {

// Hardened, bounds-checked RTF -> UTF-8 plain text converter shared by
// ProPresenter (.pro rtf_data) and EasyWorship (SongWords.db RTF blobs).
std::string rtf_to_plain_text(std::string_view rtf);

} // namespace prezent::importers
