#pragma once

#include "MelosyneFormat/Core/Types.hpp"

#include <expected>
#include <string>
#include <string_view>
#include <utility>

namespace Melosyne::Format {

enum class FormatErrorCode : U16 {
    Ok = 0,
    BufferTooSmall,
    InvalidMagic,
    UnsupportedVersion,
    IncompleteFile,
    ChecksumMismatch,
    InvalidHeader,
    InvalidAlignment,
    InvalidSectionTable,
    OverlappingSections,
    DuplicateSection,
    MissingRequiredSection,
    UnexpectedSection,
    CorruptedSection,
    FormatMismatch,
    OutOfRange,
    InvalidArgument,
    IntegerOverflow,
};

struct FormatError {
    FormatErrorCode code{FormatErrorCode::InvalidArgument};
    std::string     message{};

    [[nodiscard]] bool operator==(const FormatError& other_) const noexcept = default;
};

template <typename ValueT>
using Result = std::expected<ValueT, FormatError>;

[[nodiscard]] inline std::unexpected<FormatError> makeError(
    FormatErrorCode code_,
    std::string_view message_
) {
    return std::unexpected<FormatError>(FormatError{code_, std::string(message_)});
}

} // namespace Melosyne::Format
