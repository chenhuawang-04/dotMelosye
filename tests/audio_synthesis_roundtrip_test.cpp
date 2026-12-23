#include "MelosyneFormat/Mair/Mair.hpp"
#include "MelosyneFormat/Msir/Msir.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace Melosyne::Format;

int failed_checks = 0;

void expectTrue(bool condition_, std::string_view expr_, int line_) {
    if (!condition_) {
        std::cerr << "[FAIL] line " << line_ << ": " << expr_ << '\n';
        ++failed_checks;
    }
}

#define MELOSYNE_EXPECT(...) expectTrue(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__, __LINE__)

constexpr F64 kTwoPi = 2.0 * std::numbers::pi_v<F64>;

[[nodiscard]] F64 midiToHz(F64 midi_note_) noexcept {
    return 440.0 * std::pow(2.0, (midi_note_ - 69.0) / 12.0);
}

[[nodiscard]] F32 linearToDb(F32 linear_) noexcept {
    if (linear_ <= 1e-7f) {
        return -140.0f;
    }
    return 20.0f * std::log10(linear_);
}

[[nodiscard]] Hash256 computePseudoHash256(std::span<const Byte> bytes_) noexcept {
    Hash256 hash{};
    for (U32 lane = 0u; lane < 8u; ++lane) {
        const U32 crc = computeCrc32c(bytes_, 0x9E3779B9u * (lane + 1u));
        std::memcpy(hash.data() + static_cast<USize>(lane * 4u), &crc, sizeof(U32));
    }
    return hash;
}

bool writeBinaryFile(const std::filesystem::path& path_, std::span<const Byte> data_) {
    std::ofstream out(path_, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(reinterpret_cast<const char*>(data_.data()), static_cast<std::streamsize>(data_.size()));
    return out.good();
}

std::vector<Byte> readBinaryFile(const std::filesystem::path& path_) {
    std::ifstream in(path_, std::ios::binary | std::ios::ate);
    if (!in) {
        return {};
    }
    const auto size = in.tellg();
    if (size <= 0) {
        return {};
    }
    std::vector<Byte> data(static_cast<USize>(size));
    in.seekg(0, std::ios::beg);
    in.read(reinterpret_cast<char*>(data.data()), size);
    return data;
}

// Minimal PCM16 WAV writer purely so synthesized test audio can also be auditioned directly.
bool writeWavInt16(
    const std::filesystem::path& path_,
    U32 sample_rate_,
    U16 channels_,
    std::span<const F32> interleaved_float_
) {
    std::vector<I16> pcm16(interleaved_float_.size());
    for (USize index = 0u; index < interleaved_float_.size(); ++index) {
        const F32 clamped = std::clamp(interleaved_float_[index], -1.0f, 1.0f);
        pcm16[index] = static_cast<I16>(std::lround(clamped * 32767.0f));
    }

    const U32 data_bytes = static_cast<U32>(pcm16.size() * sizeof(I16));
    const U32 riff_size = 36u + data_bytes;
    const U32 fmt_chunk_size = 16u;
    const U16 audio_format = 1u;
    const U32 byte_rate = sample_rate_ * channels_ * sizeof(I16);
    const U16 block_align = static_cast<U16>(channels_ * sizeof(I16));
    const U16 bits_per_sample = 16u;

    std::vector<Byte> wav;
    wav.reserve(44u + data_bytes);
    auto append_raw = [&](const void* ptr_, USize len_) {
        const USize old = wav.size();
        wav.resize(old + len_);
        std::memcpy(wav.data() + old, ptr_, len_);
    };

    append_raw("RIFF", 4u);
    append_raw(&riff_size, 4u);
    append_raw("WAVE", 4u);
    append_raw("fmt ", 4u);
    append_raw(&fmt_chunk_size, 4u);
    append_raw(&audio_format, 2u);
    append_raw(&channels_, 2u);
    append_raw(&sample_rate_, 4u);
    append_raw(&byte_rate, 4u);
    append_raw(&block_align, 2u);
    append_raw(&bits_per_sample, 2u);
    append_raw("data", 4u);
    append_raw(&data_bytes, 4u);
    append_raw(pcm16.data(), data_bytes);

    return writeBinaryFile(path_, wav);
}

// ============================================================================
// Synthesizers: 1) 8-second 120 BPM Stereo Synth Music Loop (for .mair)
// ============================================================================

std::vector<F32> synthesizeMusicLoop120Bpm(U32 sample_rate_, U64 total_frames_) {
    constexpr U16 kChannels = 2u;
    std::vector<F32> pcm(static_cast<USize>(total_frames_ * kChannels), 0.0f);

    // 4-bar chord progression in C minor: Cm7 - Abmaj7 - Fm7 - G7 (each bar = 2.0s @ 120 BPM)
    constexpr std::array<std::array<F64, 4>, 4> kChords = {{
        {48.0, 55.0, 60.0, 63.0}, // Cm
        {44.0, 51.0, 56.0, 60.0}, // Ab
        {41.0, 48.0, 53.0, 56.0}, // Fm
        {43.0, 50.0, 55.0, 59.0}, // G
    }};

    // 16th-note melody arpeggio degrees (C minor pentatonic + octave)
    constexpr std::array<F64, 16> kArpOffsets = {
        0.0, 3.0, 7.0, 12.0, 7.0, 10.0, 12.0, 15.0,
        12.0, 10.0, 7.0, 3.0, 7.0, 12.0, 15.0, 19.0,
    };

    U32 rng_state = 0x12345678u;
    auto next_noise = [&]() noexcept -> F32 {
        rng_state = rng_state * 1664525u + 1013904223u;
        return (static_cast<F32>((rng_state >> 9u) & 0x7FFFFFu) / 4194304.0f) - 1.0f;
    };

    constexpr F64 kLeadInSec = 0.05; // 50 ms leading silence to test silence detection
    constexpr F64 kBeatSec = 0.5;    // 120 BPM -> 0.5 s / beat
    constexpr F64 kBarSec = 2.0;

    for (U64 frame = 0u; frame < total_frames_; ++frame) {
        const F64 t = static_cast<F64>(frame) / static_cast<F64>(sample_rate_);
        if (t < kLeadInSec) {
            continue;
        }
        const F64 mt = t - kLeadInSec;
        const F64 song_len = (static_cast<F64>(total_frames_) / static_cast<F64>(sample_rate_)) - kLeadInSec;
        if (mt >= song_len - 0.05) {
            continue; // 50 ms trailing silence
        }

        const USize bar = static_cast<USize>(mt / kBarSec) % kChords.size();
        const F64 beat_pos = std::fmod(mt, kBeatSec);
        const F64 eighth_pos = std::fmod(mt, kBeatSec * 0.5);
        const F64 sixteenth_pos = std::fmod(mt, kBeatSec * 0.25);
        const USize step16 = static_cast<USize>(mt / (kBeatSec * 0.25)) % kArpOffsets.size();

        // 1. Warm stereo pad (detuned voices panned slightly L/R)
        F64 pad_l = 0.0;
        F64 pad_r = 0.0;
        for (USize voice = 0u; voice < 4u; ++voice) {
            const F64 freq = midiToHz(kChords[bar][voice]);
            const F64 detune = (voice % 2u == 0u) ? 1.003 : 0.997;
            const F64 s_l = std::sin(kTwoPi * freq * mt) + 0.25 * std::sin(kTwoPi * freq * 2.0 * mt);
            const F64 s_r = std::sin(kTwoPi * freq * detune * mt) + 0.25 * std::sin(kTwoPi * freq * detune * 2.0 * mt);
            pad_l += s_l * 0.065;
            pad_r += s_r * 0.065;
        }

        // 2. Plucky synth arpeggio (alternating stereo ping-pong pan)
        const F64 arp_freq = midiToHz(kChords[bar][0] + 12.0 + kArpOffsets[step16]);
        const F64 arp_env = std::exp(-sixteenth_pos * 18.0);
        const F64 arp_sig = (std::sin(kTwoPi * arp_freq * mt) +
                             0.4 * std::sin(kTwoPi * arp_freq * 2.0 * mt) +
                             0.15 * std::sin(kTwoPi * arp_freq * 3.0 * mt)) * arp_env * 0.22;
        const F64 pan = (step16 % 2u == 0u) ? 0.35 : 0.65;

        // 3. Punchy 4-on-the-floor kick drum (pitch sweep 150 Hz -> 45 Hz)
        const F64 kick_env = std::exp(-beat_pos * 16.0);
        const F64 kick_phase = kTwoPi * (45.0 * beat_pos + (105.0 / 28.0) * (1.0 - std::exp(-beat_pos * 28.0)));
        const F64 kick = std::sin(kick_phase) * kick_env * 0.42;

        // 4. Crisp off-beat hi-hat
        F64 hat = 0.0;
        if (eighth_pos < 0.04) {
            hat = static_cast<F64>(next_noise()) * std::exp(-eighth_pos * 85.0) * 0.12;
        }

        // 5. Sub bass on root note
        const F64 bass_freq = midiToHz(kChords[bar][0] - 12.0);
        const F64 bass_env = 0.5 + 0.5 * std::exp(-beat_pos * 8.0);
        const F64 bass = std::sin(kTwoPi * bass_freq * mt) * bass_env * 0.20;

        const F64 fade_out = (mt > song_len - 0.25) ? std::max(0.0, (song_len - 0.05 - mt) / 0.20) : 1.0;

        const F32 out_l = static_cast<F32>((pad_l + arp_sig * (1.0 - pan) + kick + bass + hat * 0.8) * fade_out);
        const F32 out_r = static_cast<F32>((pad_r + arp_sig * pan + kick + bass + hat * 1.2) * fade_out);

        pcm[static_cast<USize>(frame * 2u)] = out_l;
        pcm[static_cast<USize>(frame * 2u + 1u)] = out_r;
    }

    return pcm;
}

// ============================================================================
// Synthesizers: 2) Short SFX (UI Click & Impact Hit for .msir)
// ============================================================================

std::vector<F32> synthesizeUiClick(U32 sample_rate_, U32 total_frames_) {
    std::vector<F32> pcm(total_frames_, 0.0f);
    for (U32 frame = 0u; frame < total_frames_; ++frame) {
        const F64 t = static_cast<F64>(frame) / static_cast<F64>(sample_rate_);
        if (t < 0.002) {
            continue; // 2 ms leading silence
        }
        const F64 dt = t - 0.002;
        const F64 env = std::exp(-dt * 180.0);
        const F64 tone = std::sin(kTwoPi * 2400.0 * dt) * 0.6 + std::sin(kTwoPi * 4800.0 * dt) * 0.35;
        pcm[frame] = static_cast<F32>(tone * env * 0.85);
    }
    return pcm;
}

std::vector<F32> synthesizeImpactHit(U32 sample_rate_, U32 total_frames_) {
    std::vector<F32> pcm(static_cast<USize>(total_frames_ * 2u), 0.0f);
    U32 rng_state = 0xCAFEBABEu;
    auto next_noise = [&]() noexcept -> F32 {
        rng_state = rng_state * 1664525u + 1013904223u;
        return (static_cast<F32>((rng_state >> 9u) & 0x7FFFFFu) / 4194304.0f) - 1.0f;
    };

    for (U32 frame = 0u; frame < total_frames_; ++frame) {
        const F64 t = static_cast<F64>(frame) / static_cast<F64>(sample_rate_);
        if (t < 0.015) {
            continue; // 15 ms leading silence before impact
        }
        const F64 dt = t - 0.015;
        const F64 sub_env = std::exp(-dt * 10.0);
        const F64 sub_phase = kTwoPi * (55.0 * dt + (160.0 / 24.0) * (1.0 - std::exp(-dt * 24.0)));
        const F64 sub = std::sin(sub_phase) * sub_env * 0.82;

        const F64 crack_env = std::exp(-dt * 55.0);
        const F64 crack_l = static_cast<F64>(next_noise()) * crack_env * 0.45;
        const F64 crack_r = static_cast<F64>(next_noise()) * crack_env * 0.45;

        const F64 ring_env = std::exp(-dt * 14.0);
        const F64 ring = std::sin(kTwoPi * 620.0 * dt) * ring_env * 0.18;

        pcm[static_cast<USize>(frame) * 2u] = static_cast<F32>(sub + crack_l + ring);
        pcm[static_cast<USize>(frame) * 2u + 1u] = static_cast<F32>(sub + crack_r - ring * 0.8);
    }
    return pcm;
}

// ============================================================================
// Real Signal Analysis Helpers (used to populate .mair and .msir sections)
// ============================================================================

Mair::LoudnessInput analyzeLoudnessForMair(std::span<const F32> pcm_, U16 channels_, U64 frames_) {
    Mair::LoudnessInput out{};
    out.channels.resize(channels_);
    out.summary.flags = Mair::LoudnessFlag::HasDcOffset;

    F64 global_sq_sum = 0.0;
    F32 global_peak = 0.0f;
    U32 total_clipped = 0u;

    for (U16 ch = 0u; ch < channels_; ++ch) {
        F32 ch_peak = 0.0f;
        U64 ch_peak_frame = 0u;
        F64 ch_sq_sum = 0.0;
        F64 ch_sum = 0.0;
        U32 ch_clipped = 0u;

        for (U64 frame = 0u; frame < frames_; ++frame) {
            const F32 s = pcm_[static_cast<USize>(frame * channels_ + ch)];
            const F32 a = std::fabs(s);
            if (a > ch_peak) {
                ch_peak = a;
                ch_peak_frame = frame;
            }
            if (a >= 1.0f) {
                ++ch_clipped;
            }
            ch_sq_sum += static_cast<F64>(s) * static_cast<F64>(s);
            ch_sum += static_cast<F64>(s);
        }

        auto& m = out.channels[ch];
        m.sample_peak = ch_peak;
        m.rms = frames_ > 0u ? static_cast<F32>(std::sqrt(ch_sq_sum / static_cast<F64>(frames_))) : 0.0f;
        m.dc_offset = frames_ > 0u ? static_cast<F32>(ch_sum / static_cast<F64>(frames_)) : 0.0f;
        m.peak_frame_index = ch_peak_frame;
        m.clipped_samples = ch_clipped;

        global_peak = std::max(global_peak, ch_peak);
        global_sq_sum += ch_sq_sum;
        total_clipped += ch_clipped;
    }

    out.summary.global_sample_peak = global_peak;
    out.summary.global_rms = frames_ > 0u
        ? static_cast<F32>(std::sqrt(global_sq_sum / static_cast<F64>(frames_ * channels_)))
        : 0.0f;
    out.summary.total_clipped_samples = total_clipped;
    return out;
}

Mair::WaveformInput buildWaveformPyramid(
    std::span<const F32> pcm_,
    U16 channels_,
    U64 frames_,
    U32 base_frames_per_bucket_ = 256u,
    U16 decimation_ = 4u
) {
    Mair::WaveformInput wave{};
    wave.base_frames_per_bucket = base_frames_per_bucket_;
    wave.decimation_factor = decimation_;
    wave.bucket_format = Mair::WaveformBucketFormat::MinMaxRmsFloat32;

    std::vector<std::vector<Mair::WaveformBucketMinMaxRms>> cur_level(channels_);
    const U32 lvl0_buckets = static_cast<U32>((frames_ + base_frames_per_bucket_ - 1u) / base_frames_per_bucket_);

    for (U16 ch = 0u; ch < channels_; ++ch) {
        cur_level[ch].resize(lvl0_buckets);
        for (U32 b = 0u; b < lvl0_buckets; ++b) {
            const U64 f_start = static_cast<U64>(b) * base_frames_per_bucket_;
            const U64 f_end = std::min<U64>(frames_, f_start + base_frames_per_bucket_);
            F32 min_v = 1e9f;
            F32 max_v = -1e9f;
            F64 sq_sum = 0.0;
            for (U64 f = f_start; f < f_end; ++f) {
                const F32 s = pcm_[static_cast<USize>(f * channels_ + ch)];
                min_v = std::min(min_v, s);
                max_v = std::max(max_v, s);
                sq_sum += static_cast<F64>(s) * static_cast<F64>(s);
            }
            const U64 count = f_end - f_start;
            cur_level[ch][b] = Mair::WaveformBucketMinMaxRms{
                min_v,
                max_v,
                count > 0u ? static_cast<F32>(std::sqrt(sq_sum / static_cast<F64>(count))) : 0.0f,
            };
        }
    }

    U32 fpb = base_frames_per_bucket_;
    while (true) {
        Mair::WaveformLevelInput lvl_in{};
        lvl_in.frames_per_bucket = fpb;
        lvl_in.buckets_per_channel = static_cast<U32>(cur_level[0].size());
        lvl_in.channel_bucket_bytes.resize(channels_);
        for (U16 ch = 0u; ch < channels_; ++ch) {
            const auto raw = std::as_bytes(std::span<const Mair::WaveformBucketMinMaxRms>(cur_level[ch]));
            lvl_in.channel_bucket_bytes[ch].assign(raw.begin(), raw.end());
        }
        wave.levels.push_back(std::move(lvl_in));

        if (cur_level[0].size() <= 64u) {
            break;
        }

        const U32 next_count = static_cast<U32>((cur_level[0].size() + decimation_ - 1u) / decimation_);
        std::vector<std::vector<Mair::WaveformBucketMinMaxRms>> next_level(channels_);
        for (U16 ch = 0u; ch < channels_; ++ch) {
            next_level[ch].resize(next_count);
            for (U32 b = 0u; b < next_count; ++b) {
                const USize child_start = static_cast<USize>(b) * decimation_;
                const USize child_end = std::min(cur_level[ch].size(), child_start + decimation_);
                F32 min_v = 1e9f;
                F32 max_v = -1e9f;
                F64 rms_sq_sum = 0.0;
                for (USize c = child_start; c < child_end; ++c) {
                    min_v = std::min(min_v, cur_level[ch][c].min_val);
                    max_v = std::max(max_v, cur_level[ch][c].max_val);
                    rms_sq_sum += static_cast<F64>(cur_level[ch][c].rms_val) * cur_level[ch][c].rms_val;
                }
                const USize n = child_end - child_start;
                next_level[ch][b] = Mair::WaveformBucketMinMaxRms{
                    min_v,
                    max_v,
                    static_cast<F32>(std::sqrt(rms_sq_sum / static_cast<F64>(n))),
                };
            }
        }
        cur_level = std::move(next_level);
        fpb *= decimation_;
    }

    return wave;
}

Msir::SfxAnalysis analyzeShortSfx(
    std::span<const F32> pcm_,
    U16 channels_,
    U32 frames_,
    F32 silence_threshold_db_ = -60.0f
) {
    Msir::SfxAnalysis out{};
    out.silence_threshold_db = silence_threshold_db_;
    const F32 silence_linear = std::pow(10.0f, silence_threshold_db_ / 20.0f);

    F64 total_sq = 0.0;
    F64 dc_sum = 0.0;
    U32 first_active = frames_;
    U32 last_active = 0u;

    for (U32 f = 0u; f < frames_; ++f) {
        F32 frame_max = 0.0f;
        for (U16 ch = 0u; ch < channels_; ++ch) {
            const F32 s = pcm_[static_cast<USize>(f) * channels_ + ch];
            const F32 a = std::fabs(s);
            frame_max = std::max(frame_max, a);
            if (a > out.sample_peak) {
                out.sample_peak = a;
                out.peak_frame = f;
            }
            if (a >= 1.0f) {
                ++out.clipped_samples;
            }
            total_sq += static_cast<F64>(s) * static_cast<F64>(s);
            dc_sum += static_cast<F64>(s);
        }
        if (frame_max > silence_linear) {
            first_active = std::min(first_active, f);
            last_active = f;
        }
    }

    out.rms = frames_ > 0u
        ? static_cast<F32>(std::sqrt(total_sq / static_cast<F64>(static_cast<U64>(frames_) * channels_)))
        : 0.0f;
    out.dc_offset = frames_ > 0u
        ? static_cast<F32>(dc_sum / static_cast<F64>(static_cast<U64>(frames_) * channels_))
        : 0.0f;

    if (first_active < frames_) {
        out.leading_silence_frames = first_active;
        out.trailing_silence_frames = frames_ - 1u - last_active;
        out.attack_frame = first_active;

        F64 active_sq = 0.0;
        const U32 active_frames = last_active - first_active + 1u;
        for (U32 f = first_active; f <= last_active; ++f) {
            for (U16 ch = 0u; ch < channels_; ++ch) {
                const F32 s = pcm_[static_cast<USize>(f) * channels_ + ch];
                active_sq += static_cast<F64>(s) * static_cast<F64>(s);
            }
        }
        out.active_rms = static_cast<F32>(
            std::sqrt(active_sq / static_cast<F64>(static_cast<U64>(active_frames) * channels_))
        );
    } else {
        out.leading_silence_frames = frames_;
        out.trailing_silence_frames = 0u;
    }

    return out;
}

std::vector<Audio::WaveformBucketMinMax> buildMiniPreviewMono(
    std::span<const F32> pcm_,
    U16 channels_,
    U32 frames_,
    U16 bucket_count_
) {
    std::vector<Audio::WaveformBucketMinMax> buckets(bucket_count_);
    for (U16 b = 0u; b < bucket_count_; ++b) {
        const U32 f_start = static_cast<U32>((static_cast<U64>(b) * frames_) / bucket_count_);
        const U32 f_end = std::max(
            f_start + 1u,
            static_cast<U32>((static_cast<U64>(b + 1u) * frames_) / bucket_count_)
        );
        F32 min_v = 1e9f;
        F32 max_v = -1e9f;
        for (U32 f = f_start; f < std::min(f_end, frames_); ++f) {
            F32 mono = 0.0f;
            for (U16 ch = 0u; ch < channels_; ++ch) {
                mono += pcm_[static_cast<USize>(f) * channels_ + ch];
            }
            mono /= static_cast<F32>(channels_);
            min_v = std::min(min_v, mono);
            max_v = std::max(max_v, mono);
        }
        buckets[b] = Audio::WaveformBucketMinMax{min_v, max_v};
    }
    return buckets;
}

std::string renderAsciiWaveform(std::span<const F32> peaks_) {
    constexpr std::string_view kBars = " .:-=+*#%@";
    std::string line;
    line.reserve(peaks_.size());
    for (const F32 p : peaks_) {
        const F32 clamped = std::clamp(p, 0.0f, 1.0f);
        const auto idx = static_cast<USize>(std::lround(clamped * static_cast<F32>(kBars.size() - 1u)));
        line.push_back(kBars[idx]);
    }
    return line;
}

// ============================================================================
// End-to-End Music (.mair) & SFX (.msir) Disk Round-Trip Tests
// ============================================================================

void runMusicMairDemo(const std::filesystem::path& output_dir_) {
    constexpr U32 kSampleRate = 48000u;
    constexpr U16 kChannels = 2u;
    constexpr U64 kTotalFrames = kSampleRate * 8u; // 8.0 seconds @ 120 BPM (4 bars)

    const auto pcm = synthesizeMusicLoop120Bpm(kSampleRate, kTotalFrames);
    const auto raw_pcm_bytes = std::as_bytes(std::span<const F32>(pcm));

    const auto wav_path = output_dir_ / "music_synth_120bpm.wav";
    const auto mair_path = output_dir_ / "music_synth_120bpm.mair";
    MELOSYNE_EXPECT(writeWavInt16(wav_path, kSampleRate, kChannels, pcm));

    Mair::MairHeaderInput header_in{};
    header_in.importer_version = 1u;
    header_in.analysis_version = 1u;
    header_in.source_file_size = std::filesystem::file_size(wav_path);
    header_in.source_content_hash = computePseudoHash256(raw_pcm_bytes);
    header_in.cache_key = computePseudoHash256(raw_pcm_bytes);
    header_in.source_codec = Audio::SourceCodec::Wav;
    header_in.source_bit_depth = 32u;
    header_in.source_path = "Assets/Music/music_synth_120bpm.wav";
    header_in.track.sample_rate = kSampleRate;
    header_in.track.channel_count = kChannels;
    header_in.track.channel_mask = std::to_underlying(Audio::ChannelMask::Stereo);
    header_in.track.layout_kind = Audio::ChannelLayoutKind::StandardMask;
    header_in.track.sample_format = Audio::SampleFormat::Float32;
    header_in.track.block_frame_count = Mair::kDefaultBlockFrames;
    header_in.track.compression = Mair::BlockCompression::None;

    auto builder_res = Mair::MairBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res) {
        return;
    }

    // Stream samples in 65536-frame blocks
    U64 offset_frame = 0u;
    while (offset_frame < kTotalFrames) {
        const U64 chunk = std::min<U64>(Mair::kDefaultBlockFrames, kTotalFrames - offset_frame);
        const auto chunk_span = std::as_bytes(
            std::span<const F32>(pcm.data() + static_cast<USize>(offset_frame * kChannels), static_cast<USize>(chunk * kChannels))
        );
        MELOSYNE_EXPECT(builder_res->appendUncompressedSamples(chunk_span, chunk).has_value());
        offset_frame += chunk;
    }

    // Metadata: Loop, Bar Markers, 120 BPM Tempo Map, Tags
    Mair::MetadataInput meta{};
    meta.musical.has_musical_info = 1u;
    meta.musical.root_midi_note = 60u; // C4
    meta.musical.key_tonic = 1u;       // C
    meta.musical.key_mode = 2u;        // Minor
    meta.musical.default_bpm = 120.0f;
    meta.musical.default_time_sig_num = 4u;
    meta.musical.default_time_sig_den = 4u;
    meta.loops.push_back(Mair::LoopPointInput{
        2400u, kTotalFrames - 2400u, 1u, 0u, Audio::LoopType::Forward, Mair::LoopFlag::None, "Main4BarLoop"
    });
    for (U32 bar = 0u; bar < 4u; ++bar) {
        meta.markers.push_back(Mair::MarkerInput{
            2400u + static_cast<U64>(bar) * (kSampleRate * 2u),
            0u,
            bar + 1u,
            Mair::MarkerFlag::None,
            "Bar " + std::to_string(bar + 1u),
            "120 BPM C minor",
        });
    }
    meta.tempo_events.push_back(Mair::TempoEvent{
        2400u, 120.0, 4u, 4u, Mair::TempoEventFlag::HasTempo | Mair::TempoEventFlag::HasTimeSig
    });
    meta.tags.push_back(Mair::TagInput{"Title", "Melosyne Synth Test Loop"});
    meta.tags.push_back(Mair::TagInput{"Key", "C Minor"});
    builder_res->setMetadata(std::move(meta));

    // Real analysis sections
    builder_res->setLoudness(analyzeLoudnessForMair(pcm, kChannels, kTotalFrames));
    builder_res->setWaveform(buildWaveformPyramid(pcm, kChannels, kTotalFrames));

    Mair::SilenceInput silence{};
    silence.threshold_db = -60.0f;
    silence.min_duration_ms = 20u;
    silence.leading_silence_frames = 2400u;
    silence.trailing_silence_frames = 2400u;
    silence.spans = {
        Mair::SilenceSpan{0u, 2400u},
        Mair::SilenceSpan{kTotalFrames - 2400u, 2400u},
    };
    builder_res->setSilence(std::move(silence));

    Mair::BeatGridInput beats{};
    beats.algorithm_id = 1u;
    beats.flags = Mair::BeatGridFlag::Advisory;
    beats.estimated_bpm = 120.0;
    beats.bpm_confidence = 0.99f;
    beats.estimated_time_sig_num = 4u;
    beats.estimated_time_sig_den = 4u;
    for (U32 beat_idx = 0u; beat_idx < 15u; ++beat_idx) {
        const U64 beat_frame = 2400u + static_cast<U64>(beat_idx) * (kSampleRate / 2u);
        const auto beat_in_bar = static_cast<U8>((beat_idx % 4u) + 1u);
        beats.beats.push_back(Mair::BeatEvent{
            beat_frame,
            beat_in_bar == 1u ? 1.0f : 0.7f,
            beat_in_bar,
            beat_in_bar == 1u ? Mair::BeatEventFlag::IsDownbeat : Mair::BeatEventFlag::None,
            0u,
        });
    }
    builder_res->setBeatGrid(std::move(beats));

    const auto mair_image = std::move(*builder_res).finalize();
    MELOSYNE_EXPECT(mair_image.has_value());
    if (!mair_image) {
        return;
    }

    MELOSYNE_EXPECT(writeBinaryFile(mair_path, *mair_image));

    // Reload from disk and verify bit-exact round-trip
    const auto reloaded = readBinaryFile(mair_path);
    const auto view_res = Mair::MairView::parse(reloaded);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res) {
        return;
    }

    const auto samples_res = view_res->sampleView<F32>(0u, kTotalFrames);
    MELOSYNE_EXPECT(samples_res.has_value());
    if (samples_res) {
        MELOSYNE_EXPECT(std::memcmp(samples_res->flatSpan().data(), pcm.data(), raw_pcm_bytes.size()) == 0);
    }

    const auto loud_res = view_res->loudness();
    const auto wave_res = view_res->waveform();
    MELOSYNE_EXPECT(loud_res.has_value() && loud_res->has_value());
    MELOSYNE_EXPECT(wave_res.has_value() && wave_res->has_value());
    if (!loud_res || !*loud_res || !wave_res || !*wave_res) {
        return;
    }

    const auto& loud_view = **loud_res;
    const auto& wave_view = **wave_res;

    std::vector<F32> ascii_peaks;
    const U16 level = wave_view.selectLevel(kTotalFrames, 64u);
    const auto desc = wave_view.levelDesc(level);
    if (desc) {
        for (U32 b = 0u; b < desc->buckets_per_channel; ++b) {
            const auto bucket = wave_view.bucketMinMaxRms(level, 0u, b);
            if (bucket) {
                ascii_peaks.push_back(std::max(std::fabs(bucket->min_val), std::fabs(bucket->max_val)));
            }
        }
    }

    std::cout << "\n=== [MAIR] Long Music Round-Trip Report ===\n"
              << "  MAIR File : " << mair_path.string() << " (" << reloaded.size() << " bytes)\n"
              << "  WAV File  : " << wav_path.string() << "\n"
              << "  Track     : " << view_res->track().sample_rate << " Hz, "
              << view_res->track().channel_count << " ch, "
              << view_res->track().total_frames << " frames ("
              << std::fixed << std::setprecision(2)
              << static_cast<F64>(view_res->track().total_frames) / view_res->track().sample_rate
              << " s), " << view_res->track().blockCount() << " blocks\n"
              << "  Peak/RMS  : peak=" << linearToDb(loud_view.summary().global_sample_peak)
              << " dBFS, rms=" << linearToDb(loud_view.summary().global_rms) << " dBFS\n"
              << "  Wave LODs : " << wave_view.levelCount() << " levels\n"
              << "  Waveform  : [" << renderAsciiWaveform(ascii_peaks) << "]\n";
}

void runSfxMsirDemos(const std::filesystem::path& output_dir_) {
    constexpr U32 kSampleRate = 48000u;

    // 1. UI Click (35 ms mono Int16)
    {
        constexpr U32 kFrames = 1680u;
        const auto pcm_f32 = synthesizeUiClick(kSampleRate, kFrames);
        std::vector<I16> pcm_i16(kFrames);
        for (U32 i = 0u; i < kFrames; ++i) {
            pcm_i16[i] = static_cast<I16>(std::lround(std::clamp(pcm_f32[i], -1.0f, 1.0f) * 32767.0f));
        }

        const auto wav_path = output_dir_ / "sfx_ui_click.wav";
        const auto msir_path = output_dir_ / "sfx_ui_click.msir";
        MELOSYNE_EXPECT(writeWavInt16(wav_path, kSampleRate, 1u, pcm_f32));

        Msir::MsirHeaderInput header_in{};
        header_in.importer_version = 1u;
        header_in.analysis_version = 1u;
        header_in.source_file_size = std::filesystem::file_size(wav_path);
        header_in.source_content_hash = computePseudoHash256(std::as_bytes(std::span<const I16>(pcm_i16)));
        header_in.cache_key = header_in.source_content_hash;
        header_in.source_codec = Audio::SourceCodec::Wav;
        header_in.source_bit_depth = 16u;
        header_in.source_path = "Assets/SFX/UI/sfx_ui_click.wav";
        header_in.track.sample_rate = kSampleRate;
        header_in.track.channel_count = 1u;
        header_in.track.channel_mask = std::to_underlying(Audio::ChannelMask::FrontCenter);
        header_in.track.layout_kind = Audio::ChannelLayoutKind::StandardMask;
        header_in.track.sample_format = Audio::SampleFormat::Int16;
        header_in.track.compression = Msir::PayloadCompression::None;

        auto builder_res = Msir::MsirBuilder::create(header_in);
        MELOSYNE_EXPECT(builder_res.has_value());
        MELOSYNE_EXPECT(builder_res->setUncompressedSamples(std::as_bytes(std::span<const I16>(pcm_i16)), kFrames).has_value());

        const auto analysis = analyzeShortSfx(pcm_f32, 1u, kFrames);
        builder_res->setAnalysis(
            analysis,
            Msir::HeaderFlag::HasDcOffset | Msir::HeaderFlag::HasAttackInfo | Msir::HeaderFlag::HasSilenceInfo
        );
        const auto preview = buildMiniPreviewMono(pcm_f32, 1u, kFrames, 32u);
        MELOSYNE_EXPECT(builder_res->setPreviewMono(preview).has_value());

        const auto msir_image = std::move(*builder_res).finalize();
        MELOSYNE_EXPECT(msir_image.has_value());
        MELOSYNE_EXPECT(writeBinaryFile(msir_path, *msir_image));

        const auto reloaded = readBinaryFile(msir_path);
        MELOSYNE_EXPECT(reloaded.size() <= 4096u); // fits in 1 page even WITH 32-bucket preview!

        const auto view_res = Msir::MsirView::parse(reloaded);
        MELOSYNE_EXPECT(view_res.has_value());
        if (view_res) {
            const auto sv = view_res->sampleView<I16>(0u, kFrames);
            MELOSYNE_EXPECT(sv.has_value());
            if (sv) {
                MELOSYNE_EXPECT(std::memcmp(sv->flatSpan().data(), pcm_i16.data(), pcm_i16.size() * sizeof(I16)) == 0);
            }
            std::vector<F32> peaks;
            for (U16 b = 0u; b < view_res->previewBucketCount(); ++b) {
                const auto bk = view_res->previewBucket(b);
                if (bk) {
                    peaks.push_back(std::max(std::fabs(bk->min_val), std::fabs(bk->max_val)));
                }
            }
            std::cout << "\n=== [MSIR] UI Click SFX Report ===\n"
                      << "  MSIR File : " << msir_path.string() << " (" << reloaded.size() << " bytes, single 4KB page!)\n"
                      << "  WAV File  : " << wav_path.string() << "\n"
                      << "  Analysis  : peak=" << linearToDb(view_res->analysis().sample_peak)
                      << " dBFS, rms=" << linearToDb(view_res->analysis().rms)
                      << " dBFS, active_rms=" << linearToDb(view_res->analysis().active_rms) << " dBFS\n"
                      << "  Timing    : attack_frame=" << view_res->analysis().attack_frame
                      << ", peak_frame=" << view_res->analysis().peak_frame
                      << ", lead_silence=" << view_res->analysis().leading_silence_frames
                      << ", trail_silence=" << view_res->analysis().trailing_silence_frames << "\n"
                      << "  Preview   : [" << renderAsciiWaveform(peaks) << "]\n";
        }
    }

    // 2. Impact Hit (420 ms stereo Float32)
    {
        constexpr U32 kFrames = 20160u;
        const auto pcm = synthesizeImpactHit(kSampleRate, kFrames);

        const auto wav_path = output_dir_ / "sfx_impact_hit.wav";
        const auto msir_path = output_dir_ / "sfx_impact_hit.msir";
        MELOSYNE_EXPECT(writeWavInt16(wav_path, kSampleRate, 2u, pcm));

        Msir::MsirHeaderInput header_in{};
        header_in.importer_version = 1u;
        header_in.analysis_version = 1u;
        header_in.source_file_size = std::filesystem::file_size(wav_path);
        header_in.source_content_hash = computePseudoHash256(std::as_bytes(std::span<const F32>(pcm)));
        header_in.cache_key = header_in.source_content_hash;
        header_in.source_codec = Audio::SourceCodec::Wav;
        header_in.source_bit_depth = 32u;
        header_in.source_path = "Assets/SFX/Combat/sfx_impact_hit.wav";
        header_in.track.sample_rate = kSampleRate;
        header_in.track.channel_count = 2u;
        header_in.track.channel_mask = std::to_underlying(Audio::ChannelMask::Stereo);
        header_in.track.layout_kind = Audio::ChannelLayoutKind::StandardMask;
        header_in.track.sample_format = Audio::SampleFormat::Float32;
        header_in.track.compression = Msir::PayloadCompression::None;

        auto builder_res = Msir::MsirBuilder::create(header_in);
        MELOSYNE_EXPECT(builder_res.has_value());
        MELOSYNE_EXPECT(builder_res->setUncompressedSamples(std::as_bytes(std::span<const F32>(pcm)), kFrames).has_value());

        const auto analysis = analyzeShortSfx(pcm, 2u, kFrames);
        builder_res->setAnalysis(
            analysis,
            Msir::HeaderFlag::HasDcOffset | Msir::HeaderFlag::HasAttackInfo | Msir::HeaderFlag::HasSilenceInfo
        );
        builder_res->addTag("Category", "CombatImpact");
        const auto preview = buildMiniPreviewMono(pcm, 2u, kFrames, 48u);
        MELOSYNE_EXPECT(builder_res->setPreviewMono(preview).has_value());

        const auto msir_image = std::move(*builder_res).finalize();
        MELOSYNE_EXPECT(msir_image.has_value());
        MELOSYNE_EXPECT(writeBinaryFile(msir_path, *msir_image));

        const auto reloaded = readBinaryFile(msir_path);
        const auto view_res = Msir::MsirView::parse(reloaded);
        MELOSYNE_EXPECT(view_res.has_value());
        if (view_res) {
            const auto sv = view_res->sampleView<F32>(0u, kFrames);
            MELOSYNE_EXPECT(sv.has_value());
            if (sv) {
                MELOSYNE_EXPECT(std::memcmp(sv->flatSpan().data(), pcm.data(), pcm.size() * sizeof(F32)) == 0);
            }
            std::vector<F32> peaks;
            for (U16 b = 0u; b < view_res->previewBucketCount(); ++b) {
                const auto bk = view_res->previewBucket(b);
                if (bk) {
                    peaks.push_back(std::max(std::fabs(bk->min_val), std::fabs(bk->max_val)));
                }
            }
            std::cout << "\n=== [MSIR] Combat Impact SFX Report ===\n"
                      << "  MSIR File : " << msir_path.string() << " (" << reloaded.size() << " bytes)\n"
                      << "  WAV File  : " << wav_path.string() << "\n"
                      << "  Analysis  : peak=" << linearToDb(view_res->analysis().sample_peak)
                      << " dBFS, rms=" << linearToDb(view_res->analysis().rms)
                      << " dBFS, active_rms=" << linearToDb(view_res->analysis().active_rms) << " dBFS\n"
                      << "  Timing    : attack_frame=" << view_res->analysis().attack_frame
                      << ", peak_frame=" << view_res->analysis().peak_frame
                      << ", lead_silence=" << view_res->analysis().leading_silence_frames
                      << ", trail_silence=" << view_res->analysis().trailing_silence_frames << "\n"
                      << "  Preview   : [" << renderAsciiWaveform(peaks) << "]\n";
        }
    }
}

} // namespace

int main() {
    try {
        const auto output_dir = std::filesystem::current_path() / "generated_audio";
        std::filesystem::create_directories(output_dir);

        runMusicMairDemo(output_dir);
        runSfxMsirDemos(output_dir);

        if (failed_checks != 0) {
            std::cerr << "Total failed checks: " << failed_checks << '\n';
            return EXIT_FAILURE;
        }
        std::cout << "\nAll synthesized music (.mair) & SFX (.msir) round-trip tests passed.\n";
        return EXIT_SUCCESS;
    } catch (...) {
        return EXIT_FAILURE;
    }
}
