#pragma once

#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Mair/Format.hpp"

#include <span>

namespace Melosyne::Format::Mair {

struct ValidationOptions {
    bool verify_section_crc{true};
    bool verify_block_crc{false};
    bool allow_unknown_sections{true};
    bool validate_known_section_payloads{true};
};

[[nodiscard]] Result<void> validateTrackDesc(const TrackDesc& track_);

[[nodiscard]] Result<void> validateHeader(
    std::span<const Byte> bytes_,
    const FileHeader& header_
);

[[nodiscard]] Result<void> validateBlockTableSection(
    std::span<const Byte> block_table_bytes_,
    std::span<const Byte> sample_bytes_,
    const TrackDesc& track_,
    bool verify_block_crc_
);

[[nodiscard]] Result<void> validateMetadataSection(
    std::span<const Byte> section_bytes_,
    const TrackDesc& track_
);

[[nodiscard]] Result<void> validateLoudnessSection(
    std::span<const Byte> section_bytes_,
    const TrackDesc& track_
);

[[nodiscard]] Result<void> validateWaveformSection(
    std::span<const Byte> section_bytes_,
    const TrackDesc& track_
);

[[nodiscard]] Result<void> validateSilenceSection(
    std::span<const Byte> section_bytes_,
    const TrackDesc& track_
);

[[nodiscard]] Result<void> validateBeatGridSection(
    std::span<const Byte> section_bytes_,
    const TrackDesc& track_
);

[[nodiscard]] Result<FileHeader> validateContainer(
    std::span<const Byte> bytes_,
    const ValidationOptions& options_ = {}
);

} // namespace Melosyne::Format::Mair
