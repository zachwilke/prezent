#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace prezent::io {

enum class MidiMessageKind : uint8_t {
    NoteOn = 0,
    NoteOff = 1,
    ControlChange = 2,
    ProgramChange = 3
};

struct MidiDeviceInfo {
    int32_t index = 0;
    bool is_input = true;
    bool is_virtual = false;
    bool is_connected = false;
    std::string name;
};

struct MidiConfig {
    bool enabled = true;
    int32_t input_channel = 0;      // 0 = Omni (All channels 1..16), 1..16 = specific channel
    int32_t note_offset = 0;        // ProPresenter C-2 = 0 (default), Ableton C-1 offset = +12/-12
    int32_t input_device_index = -1;
    int32_t output_device_index = -1;
    bool auto_reconnect = true;
};

struct MidiMappingEntry {
    int32_t note_or_cc = 0;         // 0..127
    MidiMessageKind kind = MidiMessageKind::NoteOn;
    std::string action_id;          // e.g. "clear_all", "trigger_slide", "next_slide", "trigger_macro"
    std::string label;
};

struct MidiLogEntry {
    uint64_t sequence = 0;
    bool is_outbound = false;
    uint8_t channel = 1;            // 1..16
    MidiMessageKind kind = MidiMessageKind::NoteOn;
    uint8_t data1 = 0;              // note or CC or program
    uint8_t data2 = 0;              // velocity or value
    std::string resolved_action;
};

struct MidiActionCommand {
    std::string action_id;
    int32_t velocity_param = 0;     // 1-based velocity index for slide/playlist/macro/look/timer/audio
};

// Cross-platform ProPresenter-compatible MIDI Engine:
// - macOS: CoreMIDI (virtual "Prezent MIDI In" / "Prezent MIDI Out" + hardware & Network RTP-MIDI ports)
// - Windows: WinMM (midiInOpen / midiOutOpen for USB-MIDI, loopMIDI, rtpMIDI, X32/Wing, lighting consoles)
class MidiEngine {
public:
    using ActionCallback = std::function<void(const MidiActionCommand&)>;

    MidiEngine();
    ~MidiEngine();

    MidiEngine(const MidiEngine&) = delete;
    MidiEngine& operator=(const MidiEngine&) = delete;

    void set_action_callback(ActionCallback cb);
    bool start_os_ports();
    void stop_os_ports();

    std::vector<MidiDeviceInfo> list_devices() const;
    MidiConfig config() const;
    bool set_config(const MidiConfig& cfg);

    // ProPresenter Standard MIDI Map + Custom Learn Overrides
    std::vector<MidiMappingEntry> list_mappings() const;
    void reset_default_propresenter_map();
    void set_custom_mapping(MidiMessageKind kind, uint8_t note_or_cc, const std::string& action_id, const std::string& label = "");
    void arm_midi_learn(const std::string& action_id);
    std::string armed_learn_action() const;

    // Inbound processing (called by CoreMIDI/WinMM callbacks AND directly testable via C ABI)
    bool process_incoming_bytes(uint8_t status, uint8_t data1, uint8_t data2);

    // Splits one raw OS packet (any length, any bytes) into channel messages and feeds each to
    // process_incoming_bytes. Returns how many were handled. Never reads past data[length - 1].
    size_t process_incoming_buffer(const uint8_t* data, size_t length);

    // Outbound MIDI Cue transmission (to connected hardware/virtual port + lighting/audio desks)
    bool send_message(MidiMessageKind kind, uint8_t channel_1_to_16, uint8_t data1, uint8_t data2);

    // Real-time MIDI Monitor log (most recent 64 events)
    std::vector<MidiLogEntry> recent_log(size_t max_entries = 64) const;
    bool is_os_backend_active() const;

private:
    static uint16_t mapping_key(MidiMessageKind kind, uint8_t data1) {
        return static_cast<uint16_t>((static_cast<uint16_t>(kind) << 8) | data1);
    }

    void init_default_map_locked();
    void append_log_locked(bool outbound, uint8_t channel, MidiMessageKind kind, uint8_t d1, uint8_t d2, const std::string& action);

    mutable std::mutex mu_;
    ActionCallback action_cb_;
    MidiConfig config_{};
    std::unordered_map<uint16_t, MidiMappingEntry> mappings_;
    std::string learn_action_id_;
    std::deque<MidiLogEntry> log_;
    uint64_t next_seq_ = 1;

    // Platform handles (guarded per OS for zero unused-field warnings)
    bool os_active_ = false;
#ifdef __APPLE__
    uint32_t mac_client_ = 0;
    uint32_t mac_in_port_ = 0;
    uint32_t mac_out_port_ = 0;
    uint32_t mac_virtual_in_ = 0;
    uint32_t mac_virtual_out_ = 0;
    uint32_t mac_connected_src_ = 0;
    uint32_t mac_connected_dst_ = 0;
#elif defined(_WIN32)
    void* win_midi_in_ = nullptr;
    void* win_midi_out_ = nullptr;
#endif
};

} // namespace prezent::io
