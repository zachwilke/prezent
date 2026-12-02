#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace prezent::importers {

enum class WireType : uint8_t {
    Varint = 0,
    Fixed64 = 1,
    LengthDelimited = 2,
    StartGroup = 3,
    EndGroup = 4,
    Fixed32 = 5
};

struct ProtoField {
    uint32_t field_number = 0;
    WireType wire_type = WireType::Varint;
    uint64_t varint = 0;
    uint32_t fixed32 = 0;
    uint64_t fixed64 = 0;
    std::span<const uint8_t> bytes;

    std::string_view as_string() const {
        return std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }
};

// Zero-dependency, bounds-checked, schema-tolerant Protobuf wire reader.
// Safely skips unrecognized future fields so newer ProPresenter versions never crash imports.
class ProtoReader {
public:
    explicit ProtoReader(std::span<const uint8_t> data, int depth = 0)
        : data_(data), pos_(0), depth_(depth) {}

    bool eof() const { return pos_ >= data_.size(); }
    bool ok() const { return !error_; }
    int depth() const { return depth_; }

    bool next_field(ProtoField& out);
    ProtoReader sub_reader(std::span<const uint8_t> sub) const { return ProtoReader(sub, depth_ + 1); }

    static constexpr int kMaxRecursionDepth = 32;

private:
    bool read_varint(uint64_t& out);

    std::span<const uint8_t> data_;
    size_t pos_ = 0;
    int depth_ = 0;
    bool error_ = false;
};

} // namespace prezent::importers
