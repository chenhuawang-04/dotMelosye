#pragma once

#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Miir/Format.hpp"

#include <span>

namespace Melosyne::Format::Miir {

struct ValidationOptions {
    bool verify_header_crc32c{true};
    bool verify_section_crc32c{true};
    bool verify_pixel_crc32c{true};
    bool verify_complete_flag{true};
    bool allow_unknown_sections{true};
    bool strict_zero_reserved{false};
};

[[nodiscard]] Result<FileHeader> validateHeaderPrefix(
    std::span<const Byte> prefix_bytes_,
    const ValidationOptions& options_ = {}
);

[[nodiscard]] Result<FileHeader> validateContainer(
    std::span<const Byte> file_bytes_,
    const ValidationOptions& options_ = {}
);

} // namespace Melosyne::Format::Miir
