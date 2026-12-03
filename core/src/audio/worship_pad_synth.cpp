#include "audio/worship_pad_synth.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace prezent::audio {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

// Warm triangle wave approximation with zero aliasing harshness for lush analog pads
inline double warm_wave(double phase) {
    // Blend fundamental sine (78%) + soft 2nd harmonic (16%) + subtle 3rd harmonic (6%)
    return 0.78 * std::sin(phase) + 0.16 * std::sin(phase * 2.0) + 0.06 * std::sin(phase * 3.0);
}

inline void wrap_phase(double& p) {
    if (p >= kTwoPi) p -= kTwoPi * std::floor(p / kTwoPi);
}

} // namespace

WorshipPadSynth::WorshipPadSynth() = default;

std::string WorshipPadSynth::normalize_key_name(const std::string& raw) {
    std::string s;
    for (char c : raw) {
        if (!std::isspace(static_cast<unsigned char>(c))) s.push_back(c);
    }
    if (s.empty()) return "";
    s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    if (s.size() > 1) {
        if (s[1] == 'B') s[1] = 'b';
        if (s.size() > 2) s.resize(2);
    }
    if (s == "Db") return "C#";
    if (s == "D#") return "Eb";
    if (s == "Gb") return "F#";
    if (s == "G#") return "Ab";
    if (s == "A#") return "Bb";
    if (s == "C" || s == "C#" || s == "D" || s == "Eb" || s == "E" || s == "F" ||
        s == "F#" || s == "G" || s == "Ab" || s == "A" || s == "Bb" || s == "B") {
        return s;
    }
    return "";
}

double WorshipPadSynth::root_frequency_hz(const std::string& normalized_key) {
    // Placed in the warm church-pad range (F2 = 87.31 Hz .. E3 = 164.81 Hz) so every key sits richly under vocals.
    if (normalized_key == "F")  return 87.3071;
    if (normalized_key == "F#") return 92.4986;
    if (normalized_key == "G")  return 97.9989;
    if (normalized_key == "Ab") return 103.8262;
    if (normalized_key == "A")  return 110.0000;
    if (normalized_key == "Bb") return 116.5409;
    if (normalized_key == "B")  return 123.4708;
    if (normalized_key == "C")  return 130.8128;
    if (normalized_key == "C#") return 138.5913;
    if (normalized_key == "D")  return 146.8324;
    if (normalized_key == "Eb") return 155.5635;
    if (normalized_key == "E")  return 164.8138;
    return 130.8128;
}

bool WorshipPadSynth::start(const std::string& key_name, float volume, int32_t crossfade_ms, const std::string& bus_id) {
    const std::string norm = normalize_key_name(key_name);
    if (norm.empty()) return false;

    std::lock_guard<std::mutex> lock(mu_);
    const float clamped_vol = std::clamp(volume, 0.0f, 1.0f);
    const int32_t clamped_fade = std::clamp(crossfade_ms, 50, 10000);

    master_volume_ = clamped_vol;
    crossfade_ms_ = clamped_fade;
    if (!bus_id.empty()) bus_id_ = bus_id;

    // If same key is already active, just update volume & fade smoothly back to full gain.
    if (active_ && key_name_ == norm) {
        voices_[active_slot_].target_gain = 1.0f;
        voices_[active_slot_].pending_fade_ms = clamped_fade;
        voices_[active_slot_].ramp_per_sample = 0.0f;
        return true;
    }

    // Fade out current active slot while crossfading new key in on the alternate slot
    const int old_slot = active_slot_;
    const int new_slot = 1 - active_slot_;

    if (voices_[old_slot].used && voices_[old_slot].gain > 0.0001f) {
        voices_[old_slot].target_gain = 0.0f;
        voices_[old_slot].pending_fade_ms = clamped_fade;
        voices_[old_slot].ramp_per_sample = 0.0f;
    }

    PadVoice& nv = voices_[new_slot];
    nv = PadVoice{};
    nv.used = true;
    nv.root_hz = root_frequency_hz(norm);
    nv.gain = 0.0f;
    nv.target_gain = 1.0f;
    nv.pending_fade_ms = clamped_fade;
    nv.ramp_per_sample = 0.0f;
    // Gently offset starting phases to avoid an initial DC thump
    nv.phases[0] = 0.0;
    nv.phases[1] = 0.4;
    nv.phases[2] = 1.7;
    nv.phases[3] = 2.5;
    nv.phases[4] = 3.9;
    nv.phases[5] = 5.1;

    active_slot_ = new_slot;
    active_ = true;
    key_name_ = norm;
    return true;
}

void WorshipPadSynth::stop(int32_t fade_ms) {
    std::lock_guard<std::mutex> lock(mu_);
    const int32_t clamped = std::clamp(fade_ms, 50, 10000);
    active_ = false;
    for (auto& v : voices_) {
        if (v.used) {
            v.target_gain = 0.0f;
            v.pending_fade_ms = clamped;
            v.ramp_per_sample = 0.0f;
        }
    }
}

void WorshipPadSynth::set_volume(float volume) {
    std::lock_guard<std::mutex> lock(mu_);
    master_volume_ = std::clamp(volume, 0.0f, 1.0f);
}

WorshipPadStatus WorshipPadSynth::status() const {
    std::lock_guard<std::mutex> lock(mu_);
    WorshipPadStatus st;
    st.active = active_;
    st.key_name = key_name_;
    st.volume = master_volume_;
    st.crossfade_ms = crossfade_ms_;
    st.bus_id = bus_id_;
    return st;
}

bool WorshipPadSynth::is_audible() const {
    std::lock_guard<std::mutex> lock(mu_);
    if (active_) return true;
    return (voices_[0].used && voices_[0].gain > 0.0005f) ||
           (voices_[1].used && voices_[1].gain > 0.0005f);
}

void WorshipPadSynth::step_voice(PadVoice& v, int32_t sample_rate, float& out_l, float& out_r) {
    if (!v.used) {
        out_l = 0.0f;
        out_r = 0.0f;
        return;
    }

    const double sr = static_cast<double>(sample_rate);
    if (v.ramp_per_sample == 0.0f && std::fabs(v.target_gain - v.gain) > 1e-6f) {
        const double ramp_samples = std::max(1.0, (static_cast<double>(v.pending_fade_ms) * 0.001) * sr);
        v.ramp_per_sample = static_cast<float>((v.target_gain - v.gain) / ramp_samples);
    }

    if (v.ramp_per_sample != 0.0f) {
        v.gain += v.ramp_per_sample;
        if ((v.ramp_per_sample > 0.0f && v.gain >= v.target_gain) ||
            (v.ramp_per_sample < 0.0f && v.gain <= v.target_gain)) {
            v.gain = v.target_gain;
            v.ramp_per_sample = 0.0f;
            if (v.gain <= 0.00001f && v.target_gain == 0.0f) {
                v.used = false;
                out_l = 0.0f;
                out_r = 0.0f;
                return;
            }
        }
    }

    // 6 warm layered oscillators: sub-octave, stereo-detuned root, fifth, octave, soft major-9th shimmer
    const double f = v.root_hz;
    const double inc[6] = {
        kTwoPi * (f * 0.5000) / sr,     // Sub-octave foundation
        kTwoPi * (f * 0.9982) / sr,     // Root Left (-3 cents detune)
        kTwoPi * (f * 1.0018) / sr,     // Root Right (+3 cents detune)
        kTwoPi * (f * 1.4983) / sr,     // Pure Fifth
        kTwoPi * (f * 2.0015) / sr,     // Octave shimmer
        kTwoPi * (f * 2.2449) / sr      // Warm 9th color (gentle stereo width)
    };
    for (int i = 0; i < 6; ++i) {
        v.phases[i] += inc[i];
        wrap_phase(v.phases[i]);
    }

    // Slow breathing LFO (0.11 Hz -> ~9 second gentle swell)
    v.lfo_phase += kTwoPi * 0.11 / sr;
    wrap_phase(v.lfo_phase);
    const double lfo = 0.5 + 0.5 * std::sin(v.lfo_phase);

    const double sub = std::sin(v.phases[0]) * 0.28;
    const double r_l = warm_wave(v.phases[1]) * 0.26;
    const double r_r = warm_wave(v.phases[2]) * 0.26;
    const double fifth = warm_wave(v.phases[3]) * 0.20;
    const double oct = std::sin(v.phases[4]) * (0.12 + 0.05 * lfo);
    const double ninth = std::sin(v.phases[5]) * (0.05 + 0.03 * (1.0 - lfo));

    const double raw_l = sub + r_l + 0.85 * fifth + oct + 0.35 * ninth;
    const double raw_r = sub + r_r + 0.85 * fifth + 0.80 * oct + 0.85 * ninth;

    // Gentle warm low-pass filter sweeping ~420 Hz .. ~980 Hz with the breathing LFO
    const double cutoff_hz = 420.0 + 560.0 * lfo;
    const double alpha = std::clamp(kTwoPi * cutoff_hz / (kTwoPi * cutoff_hz + sr), 0.002, 0.45);
    v.lp_l += alpha * (raw_l - v.lp_l);
    v.lp_r += alpha * (raw_r - v.lp_r);

    // Equal-power fade curve feels smoother to the human ear during 2-second key transitions
    const float shaped_gain = std::sin(std::clamp(v.gain, 0.0f, 1.0f) * 1.5707963f);
    out_l = static_cast<float>(v.lp_l) * shaped_gain;
    out_r = static_cast<float>(v.lp_r) * shaped_gain;
}

void WorshipPadSynth::render_interleaved_stereo(float* out_interleaved, int32_t frames, int32_t sample_rate) {
    if (!out_interleaved || frames <= 0) return;
    if (sample_rate < 8000 || sample_rate > 192000) sample_rate = 48000;

    std::lock_guard<std::mutex> lock(mu_);
    const bool any_used = voices_[0].used || voices_[1].used;
    if (!any_used) {
        std::memset(out_interleaved, 0, static_cast<size_t>(frames) * 2 * sizeof(float));
        return;
    }

    const float vol = master_volume_ * 0.65f; // Comfortable headroom so pad sits smoothly under voices
    for (int32_t i = 0; i < frames; ++i) {
        float l0 = 0.0f, r0 = 0.0f, l1 = 0.0f, r1 = 0.0f;
        if (voices_[0].used) step_voice(voices_[0], sample_rate, l0, r0);
        if (voices_[1].used) step_voice(voices_[1], sample_rate, l1, r1);
        out_interleaved[i * 2 + 0] = std::clamp((l0 + l1) * vol, -0.98f, 0.98f);
        out_interleaved[i * 2 + 1] = std::clamp((r0 + r1) * vol, -0.98f, 0.98f);
    }
}

void StereoDelayLine::configure(int32_t sample_rate, int32_t delay_ms) {
    sample_rate_ = std::clamp(sample_rate, 8000, 192000);
    const int32_t clamped_ms = std::clamp(delay_ms, 0, 500);
    const size_t wanted_delay = static_cast<size_t>((static_cast<int64_t>(sample_rate_) * clamped_ms) / 1000);
    const size_t needed_frames = std::max<size_t>(wanted_delay + 1, 1);
    if (buf_.size() != needed_frames * 2) {
        buf_.assign(needed_frames * 2, 0.0f);
        write_idx_ = 0;
    }
    delay_frames_ = wanted_delay;
}

void StereoDelayLine::reset() {
    std::fill(buf_.begin(), buf_.end(), 0.0f);
    write_idx_ = 0;
}

void StereoDelayLine::process_in_place(float* interleaved_stereo, int32_t frames) {
    if (!interleaved_stereo || frames <= 0 || delay_frames_ == 0 || buf_.empty()) return;
    const size_t cap = buf_.size() / 2;
    for (int32_t i = 0; i < frames; ++i) {
        const size_t read_idx = (write_idx_ + cap - delay_frames_) % cap;
        const float in_l = interleaved_stereo[i * 2 + 0];
        const float in_r = interleaved_stereo[i * 2 + 1];
        interleaved_stereo[i * 2 + 0] = buf_[read_idx * 2 + 0];
        interleaved_stereo[i * 2 + 1] = buf_[read_idx * 2 + 1];
        buf_[write_idx_ * 2 + 0] = in_l;
        buf_[write_idx_ * 2 + 1] = in_r;
        write_idx_ = (write_idx_ + 1) % cap;
    }
}

void mix_stereo_to_multichannel_bus(
    const float* src_interleaved_stereo,
    float* dst_interleaved_multi,
    int32_t frames,
    int32_t dst_channels,
    int32_t bus_channel_start_1based,
    int32_t bus_channel_count,
    float gain_db,
    bool muted) {
    if (!src_interleaved_stereo || !dst_interleaved_multi || frames <= 0 || dst_channels <= 0 || muted) return;
    const float lin_gain = std::pow(10.0f, std::clamp(gain_db, -60.0f, 18.0f) / 20.0f);
    int32_t start0 = std::max(0, bus_channel_start_1based - 1);
    if (start0 >= dst_channels) start0 = 0; // Graceful fallback to Ch 1-2 when hardware has fewer channels than bus map
    const int32_t count = std::max(1, std::min(bus_channel_count, dst_channels - start0));

    for (int32_t i = 0; i < frames; ++i) {
        const float l = src_interleaved_stereo[i * 2 + 0] * lin_gain;
        const float r = src_interleaved_stereo[i * 2 + 1] * lin_gain;
        float* dst = dst_interleaved_multi + static_cast<size_t>(i) * static_cast<size_t>(dst_channels);
        if (count == 1) {
            dst[start0] = std::clamp(dst[start0] + 0.5f * (l + r), -1.0f, 1.0f);
        } else {
            for (int32_t c = 0; c < count; ++c) {
                const float sample = (c % 2 == 0) ? l : r;
                dst[start0 + c] = std::clamp(dst[start0 + c] + sample, -1.0f, 1.0f);
            }
        }
    }
}

} // namespace prezent::audio
