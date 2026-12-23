#pragma once

#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Msir/Format.hpp"

#include <span>

namespace Melosyne::Format::Msir {

struct ValidationOptions {
    bool verify_metadata_crc{true};
    bool verify_samples_crc{true};
};

[[nodiscard]] Result<void> validateTrackDesc(const SfxTrackDesc& track_);

// Validates only the 256-byte FileHeader prefix (useful for fast asset scanning without reading PCM).
[[nodiscard]] Result<FileHeader> validateHeaderPrefix(std::span<const Byte> prefix_bytes_);

[[nodiscard]] Result<FileHeader> validateContainer(
    std::span<const Byte> bytes_,
    const ValidationOptions& options_ = {}
);

} // namespace Melosyne::Format::Msir
