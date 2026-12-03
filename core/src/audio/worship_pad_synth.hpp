#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace prezent::audio {

struct WorshipPadStatus {
    bool active = false;
    std::string key_name;
    float volume = 0.55f;
    int32_t crossfade_ms = 2000;
    std::string bus_id = "bus_foh";
};

// Pure C++20 warm ambient worship pad synthesizer (12 musical keys, smooth equal-power key crossfades,
// zero heap allocation during PCM rendering — safe on CoreAudio / AVAudioEngine & WASAPI audio threads).
class WorshipPadSynth {
public:
    WorshipPadSynth();

    static std::string normalize_key_name(const std::string& raw);
    static double root_frequency_hz(const std::string& normalized_key);

    bool start(const std::string& key_name, float volume, int32_t crossfade_ms, const std::string& bus_id);
    void stop(int32_t fade_ms);
    void set_volume(float volume);

    WorshipPadStatus status() const;
    bool is_audible() const;

    // Renders `frames` stereo interleaved float32 samples into `out_interleaved` (2 * frames floats).
    void render_interleaved_stereo(float* out_interleaved, int32_t frames, int32_t sample_rate);

private:
    struct PadVoice {
        bool used = false;
        double root_hz = 130.8128; // C3
        double phases[6]{};        // sub, root_l, root_r, fifth, oct_l, ninth_r
        double lfo_phase = 0.0;
        double lp_l = 0.0;
        double lp_r = 0.0;
        float gain = 0.0f;
        float target_gain = 0.0f;
        float ramp_per_sample = 0.0f;
        int32_t pending_fade_ms = 2000;
    };

    void step_voice(PadVoice& v, int32_t sample_rate, float& out_l, float& out_r);

    mutable std::mutex mu_;
    PadVoice voices_[2]{};
    int active_slot_ = 0;
    bool active_ = false;
    std::string key_name_;
    float master_volume_ = 0.55f;
    int32_t crossfade_ms_ = 2000;
    std::string bus_id_ = "bus_foh";
};

// Sample-accurate stereo ring-buffer A/V lip-sync delay (0..500 ms).
class StereoDelayLine {
public:
    void configure(int32_t sample_rate, int32_t delay_ms);
    void process_in_place(float* interleaved_stereo, int32_t frames);
    void reset();

private:
    std::vector<float> buf_;
    size_t write_idx_ = 0;
    size_t delay_frames_ = 0;
    int32_t sample_rate_ = 48000;
};

// Maps a stereo source onto discrete physical channels [channel_start..channel_start+channel_count-1]
// (1-based) of an N-channel output buffer (USB / Dante / MADI / stereo device), applying bus gain_db & mute.
void mix_stereo_to_multichannel_bus(
    const float* src_interleaved_stereo,
    float* dst_interleaved_multi,
    int32_t frames,
    int32_t dst_channels,
    int32_t bus_channel_start_1based,
    int32_t bus_channel_count,
    float gain_db,
    bool muted);

} // namespace prezent::audio
