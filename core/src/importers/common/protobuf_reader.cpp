#include "importers/common/protobuf_reader.hpp"

#include <cstring>

namespace prezent::importers {

bool ProtoReader::read_varint(uint64_t& out) {
    out = 0;
    uint32_t shift = 0;
    while (pos_ < data_.size() && shift < 64) {
        const uint8_t b = data_[pos_++];
        out |= static_cast<uint64_t>(b & 0x7Fu) << shift;
        if ((b & 0x80u) == 0) {
            return true;
        }
        shift += 7;
    }
    error_ = true;
    return false;
}

bool ProtoReader::next_field(ProtoField& out) {
    out = ProtoField{};
    if (error_ || pos_ >= data_.size() || depth_ > kMaxRecursionDepth) {
        return false;
    }

    uint64_t tag = 0;
    if (!read_varint(tag) || tag == 0) {
        error_ = true;
        return false;
    }

    out.field_number = static_cast<uint32_t>(tag >> 3);
    out.wire_type = static_cast<WireType>(tag & 0x07u);
    if (out.field_number == 0) {
        error_ = true;
        return false;
    }

    switch (out.wire_type) {
        case WireType::Varint:
            return read_varint(out.varint);

        case WireType::Fixed64:
            if (pos_ + 8 > data_.size()) {
                error_ = true;
                return false;
            }
            std::memcpy(&out.fixed64, data_.data() + pos_, 8);
            pos_ += 8;
            return true;

        case WireType::LengthDelimited: {
            uint64_t len = 0;
            if (!read_varint(len) || len > data_.size() - pos_) {
                error_ = true;
                return false;
            }
            out.bytes = data_.subspan(pos_, static_cast<size_t>(len));
            pos_ += static_cast<size_t>(len);
            return true;
        }

        case WireType::Fixed32:
            if (pos_ + 4 > data_.size()) {
                error_ = true;
                return false;
            }
            std::memcpy(&out.fixed32, data_.data() + pos_, 4);
            pos_ += 4;
            return true;

        case WireType::StartGroup:
        case WireType::EndGroup:
        default:
            error_ = true;
            return false;
    }
}

} // namespace prezent::importers
