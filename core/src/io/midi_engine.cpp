#include "io/midi_engine.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

#ifdef __APPLE__
  #include <CoreFoundation/CoreFoundation.h>
  #include <CoreMIDI/CoreMIDI.h>
#elif defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
  #include <mmsystem.h>
#endif

namespace prezent::io {

namespace {

#ifdef __APPLE__
std::string cfstring_to_utf8(CFStringRef str) {
    if (!str) return {};
    char buf[256]{};
    if (CFStringGetCString(str, buf, sizeof(buf), kCFStringEncodingUTF8)) {
        return std::string(buf);
    }
    return {};
}

std::string coremidi_endpoint_name(MIDIEndpointRef ep) {
    CFStringRef name = nullptr;
    if (MIDIObjectGetStringProperty(ep, kMIDIPropertyDisplayName, &name) == noErr && name) {
        std::string s = cfstring_to_utf8(name);
        CFRelease(name);
        if (!s.empty()) return s;
    }
    if (MIDIObjectGetStringProperty(ep, kMIDIPropertyName, &name) == noErr && name) {
        std::string s = cfstring_to_utf8(name);
        CFRelease(name);
        return s;
    }
    return "CoreMIDI Port";
}

void coremidi_read_proc(const MIDIPacketList* pktlist, void* readProcRefCon, void* /*srcConnRefCon*/) {
    auto* engine = static_cast<MidiEngine*>(readProcRefCon);
    if (!engine || !pktlist) return;
    const MIDIPacket* packet = &pktlist->packet[0];
    for (UInt32 i = 0; i < pktlist->numPackets; ++i) {
        engine->process_incoming_buffer(packet->data, packet->length);
        packet = MIDIPacketNext(packet);
    }
}
#elif defined(_WIN32)
void CALLBACK winmm_midi_in_proc(HMIDIIN /*hMidiIn*/, UINT wMsg, DWORD_PTR dwInstance, DWORD_PTR dwParam1, DWORD_PTR /*dwParam2*/) {
    if (wMsg != MIM_DATA) return;
    auto* engine = reinterpret_cast<MidiEngine*>(dwInstance);
    if (!engine) return;
    const uint8_t status = static_cast<uint8_t>(dwParam1 & 0xFF);
    const uint8_t data1 = static_cast<uint8_t>((dwParam1 >> 8) & 0xFF);
    const uint8_t data2 = static_cast<uint8_t>((dwParam1 >> 16) & 0xFF);
    // MIM_DATA always carries one complete message with its status byte (winmm expands running
    // status); process_incoming_bytes rejects anything that is not a well-formed channel message.
    engine->process_incoming_bytes(status, data1, data2);
}

// Device names cross the C API as UTF-8; the ...CapsA calls return the ANSI code page.
std::string utf8_from_wide(const wchar_t* wide) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), n, nullptr, nullptr);
    out.resize(static_cast<size_t>(n) - 1);
    return out;
}
#endif

} // namespace

MidiEngine::MidiEngine() {
    init_default_map_locked();
}

MidiEngine::~MidiEngine() {
    stop_os_ports();
}

void MidiEngine::set_action_callback(ActionCallback cb) {
    std::lock_guard<std::mutex> lock(mu_);
    action_cb_ = std::move(cb);
}

void MidiEngine::init_default_map_locked() {
    mappings_.clear();
    // 100% ProPresenter Standard MIDI Note Assignments (compatible with Ableton Live, MultiTracks Playback & Lightkey)
    const std::vector<std::pair<uint8_t, std::pair<const char*, const char*>>> defaults = {
        {0,  {"clear_all",            "Clear All Layers"}},
        {1,  {"clear_slide",          "Clear Slide Layer"}},
        {2,  {"clear_media",          "Clear Media / Background"}},
        {3,  {"clear_props",          "Clear Props Layer"}},
        {4,  {"clear_audio",          "Clear Audio Layer"}},
        {5,  {"clear_messages",       "Clear Messages Layer"}},
        {6,  {"clear_announcements",  "Clear Announcements Layer"}},
        {7,  {"clear_to_logo",        "Clear to Logo"}},
        {11, {"next_playlist_item",   "Next Playlist Item"}},
        {12, {"prev_playlist_item",   "Previous Playlist Item"}},
        {13, {"select_playlist",      "Select Playlist (Velocity = Index)"}},
        {14, {"select_playlist_item", "Select Playlist Item (Velocity = Index)"}},
        {15, {"trigger_slide",        "Trigger Slide (Velocity = Slide #1..127)"}},
        {16, {"next_slide",           "Next Slide"}},
        {17, {"prev_slide",           "Previous Slide"}},
        {18, {"go_live",              "Go Live from Preview"}},
        {19, {"trigger_macro",        "Trigger Macro (Velocity = Macro #)"}},
        {20, {"trigger_look",         "Trigger Look (Velocity = Look #)"}},
        {21, {"timer_start",          "Start Timer (Velocity = Timer #)"}},
        {22, {"timer_stop",           "Stop Timer (Velocity = Timer #)"}},
        {23, {"timer_reset",          "Reset Timer (Velocity = Timer #)"}},
        {24, {"trigger_audio",        "Trigger Audio Track (Velocity = Track #)"}},
        {25, {"audio_stop",           "Stop Audio"}},
        {26, {"toggle_blackout",      "Toggle Blackout Screen"}},
        {27, {"toggle_logo",          "Toggle Logo Screen"}},
        {28, {"toggle_stage_only",    "Toggle Stage-Only Slide Destination"}}
    };
    for (const auto& [note, pair] : defaults) {
        MidiMappingEntry entry;
        entry.note_or_cc = note;
        entry.kind = MidiMessageKind::NoteOn;
        entry.action_id = pair.first;
        entry.label = pair.second;
        mappings_[mapping_key(MidiMessageKind::NoteOn, note)] = std::move(entry);
    }
}

void MidiEngine::reset_default_propresenter_map() {
    std::lock_guard<std::mutex> lock(mu_);
    init_default_map_locked();
}

bool MidiEngine::start_os_ports() {
    std::lock_guard<std::mutex> lock(mu_);
    if (os_active_) return true;

#ifdef __APPLE__
    MIDIClientRef client = 0;
    if (MIDIClientCreate(CFSTR("Prezent"), nullptr, nullptr, &client) != noErr) {
        return false;
    }
    mac_client_ = static_cast<uint32_t>(client);

    MIDIPortRef inPort = 0;
    MIDIPortRef outPort = 0;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    if (MIDIInputPortCreate(client, CFSTR("Prezent Hardware In"), coremidi_read_proc, this, &inPort) == noErr) {
        mac_in_port_ = static_cast<uint32_t>(inPort);
    }
    if (MIDIOutputPortCreate(client, CFSTR("Prezent Hardware Out"), &outPort) == noErr) {
        mac_out_port_ = static_cast<uint32_t>(outPort);
    }
    // Create virtual ports visible immediately inside Ableton Live, MultiTracks Playback, MainStage & Network RTP-MIDI
    MIDIEndpointRef vIn = 0;
    if (MIDIDestinationCreate(client, CFSTR("Prezent MIDI In"), coremidi_read_proc, this, &vIn) == noErr) {
        mac_virtual_in_ = static_cast<uint32_t>(vIn);
    }
    MIDIEndpointRef vOut = 0;
    if (MIDISourceCreate(client, CFSTR("Prezent MIDI Out"), &vOut) == noErr) {
        mac_virtual_out_ = static_cast<uint32_t>(vOut);
    }
#pragma clang diagnostic pop

    // Auto-connect first external hardware/network source if requested
    if (mac_in_port_ != 0) {
        const ItemCount numSrc = MIDIGetNumberOfSources();
        if (config_.input_device_index >= 0 && static_cast<ItemCount>(config_.input_device_index) < numSrc) {
            MIDIEndpointRef src = MIDIGetSource(static_cast<ItemCount>(config_.input_device_index));
            if (src && src != static_cast<MIDIEndpointRef>(mac_virtual_out_)) {
                if (MIDIPortConnectSource(static_cast<MIDIPortRef>(mac_in_port_), src, nullptr) == noErr) {
                    mac_connected_src_ = static_cast<uint32_t>(src);
                }
            }
        }
    }
    if (mac_out_port_ != 0) {
        const ItemCount numDst = MIDIGetNumberOfDestinations();
        if (config_.output_device_index >= 0 && static_cast<ItemCount>(config_.output_device_index) < numDst) {
            MIDIEndpointRef dst = MIDIGetDestination(static_cast<ItemCount>(config_.output_device_index));
            if (dst && dst != static_cast<MIDIEndpointRef>(mac_virtual_in_)) {
                mac_connected_dst_ = static_cast<uint32_t>(dst);
            }
        }
    }
    os_active_ = true;
    return true;
#elif defined(_WIN32)
    const UINT numIn = midiInGetNumDevs();
    if (config_.input_device_index >= 0 && static_cast<UINT>(config_.input_device_index) < numIn) {
        HMIDIIN hIn = nullptr;
        if (midiInOpen(&hIn, static_cast<UINT>(config_.input_device_index),
                       reinterpret_cast<DWORD_PTR>(winmm_midi_in_proc),
                       reinterpret_cast<DWORD_PTR>(this), CALLBACK_FUNCTION) == MMSYSERR_NOERROR) {
            midiInStart(hIn);
            win_midi_in_ = hIn;
        }
    }
    const UINT numOut = midiOutGetNumDevs();
    if (config_.output_device_index >= 0 && static_cast<UINT>(config_.output_device_index) < numOut) {
        HMIDIOUT hOut = nullptr;
        if (midiOutOpen(&hOut, static_cast<UINT>(config_.output_device_index), 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR) {
            win_midi_out_ = hOut;
        }
    }
    os_active_ = true;
    return true;
#else
    os_active_ = true;
    return true;
#endif
}

void MidiEngine::stop_os_ports() {
    // Detach the OS handles under the lock, then tear them down with the lock RELEASED.
    // MIDIEndpointDispose / midiInReset wait for in-flight read callbacks, and those callbacks
    // take mu_ in process_incoming_bytes — disposing under the lock deadlocks the caller forever.
#ifdef __APPLE__
    uint32_t in_port = 0, out_port = 0, client = 0, virtual_in = 0, virtual_out = 0, connected_src = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!os_active_) return;
        std::swap(in_port, mac_in_port_);
        std::swap(out_port, mac_out_port_);
        std::swap(client, mac_client_);
        std::swap(virtual_in, mac_virtual_in_);
        std::swap(virtual_out, mac_virtual_out_);
        std::swap(connected_src, mac_connected_src_);
        mac_connected_dst_ = 0;
        os_active_ = false;
    }
    if (in_port && connected_src) {
        MIDIPortDisconnectSource(static_cast<MIDIPortRef>(in_port), static_cast<MIDIEndpointRef>(connected_src));
    }
    if (virtual_in) MIDIEndpointDispose(static_cast<MIDIEndpointRef>(virtual_in));
    if (virtual_out) MIDIEndpointDispose(static_cast<MIDIEndpointRef>(virtual_out));
    if (in_port) MIDIPortDispose(static_cast<MIDIPortRef>(in_port));
    if (out_port) MIDIPortDispose(static_cast<MIDIPortRef>(out_port));
    if (client) MIDIClientDispose(static_cast<MIDIClientRef>(client));
#elif defined(_WIN32)
    void* midi_in = nullptr;
    void* midi_out = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!os_active_) return;
        std::swap(midi_in, win_midi_in_);
        std::swap(midi_out, win_midi_out_);
        os_active_ = false;
    }
    if (midi_in) {
        auto hIn = static_cast<HMIDIIN>(midi_in);
        midiInStop(hIn);
        midiInReset(hIn);
        midiInClose(hIn);
    }
    if (midi_out) {
        auto hOut = static_cast<HMIDIOUT>(midi_out);
        midiOutReset(hOut);
        midiOutClose(hOut);
    }
#else
    std::lock_guard<std::mutex> lock(mu_);
    os_active_ = false;
#endif
}

std::vector<MidiDeviceInfo> MidiEngine::list_devices() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<MidiDeviceInfo> out;
#ifdef __APPLE__
    if (mac_virtual_in_) {
        out.push_back(MidiDeviceInfo{-1, true, true, true, "Prezent MIDI In (Virtual — Ableton / MultiTracks)"});
    }
    const ItemCount numSrc = MIDIGetNumberOfSources();
    for (ItemCount i = 0; i < numSrc; ++i) {
        MIDIEndpointRef ep = MIDIGetSource(i);
        if (ep == static_cast<MIDIEndpointRef>(mac_virtual_out_)) continue;
        MidiDeviceInfo d;
        d.index = static_cast<int32_t>(i);
        d.is_input = true;
        d.is_virtual = false;
        d.is_connected = (static_cast<uint32_t>(ep) == mac_connected_src_);
        d.name = coremidi_endpoint_name(ep);
        out.push_back(std::move(d));
    }
    if (mac_virtual_out_) {
        out.push_back(MidiDeviceInfo{-1, false, true, true, "Prezent MIDI Out (Virtual — Lighting / Audio)"});
    }
    const ItemCount numDst = MIDIGetNumberOfDestinations();
    for (ItemCount i = 0; i < numDst; ++i) {
        MIDIEndpointRef ep = MIDIGetDestination(i);
        if (ep == static_cast<MIDIEndpointRef>(mac_virtual_in_)) continue;
        MidiDeviceInfo d;
        d.index = static_cast<int32_t>(i);
        d.is_input = false;
        d.is_virtual = false;
        d.is_connected = (static_cast<uint32_t>(ep) == mac_connected_dst_);
        d.name = coremidi_endpoint_name(ep);
        out.push_back(std::move(d));
    }
#elif defined(_WIN32)
    const UINT numIn = midiInGetNumDevs();
    for (UINT i = 0; i < numIn; ++i) {
        MIDIINCAPSW caps{};
        if (midiInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            out.push_back(MidiDeviceInfo{
                static_cast<int32_t>(i), true, false,
                win_midi_in_ != nullptr && config_.input_device_index == static_cast<int32_t>(i),
                utf8_from_wide(caps.szPname)
            });
        }
    }
    const UINT numOut = midiOutGetNumDevs();
    for (UINT i = 0; i < numOut; ++i) {
        MIDIOUTCAPSW caps{};
        if (midiOutGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            out.push_back(MidiDeviceInfo{
                static_cast<int32_t>(i), false, false,
                win_midi_out_ != nullptr && config_.output_device_index == static_cast<int32_t>(i),
                utf8_from_wide(caps.szPname)
            });
        }
    }
#endif
    return out;
}

MidiConfig MidiEngine::config() const {
    std::lock_guard<std::mutex> lock(mu_);
    return config_;
}

bool MidiEngine::set_config(const MidiConfig& cfg) {
    bool restart = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        restart = (cfg.input_device_index != config_.input_device_index ||
                   cfg.output_device_index != config_.output_device_index ||
                   cfg.enabled != config_.enabled);
        config_ = cfg;
        config_.input_channel = std::clamp(config_.input_channel, 0, 16);
        config_.note_offset = std::clamp(config_.note_offset, -48, 48);
    }
    if (restart) {
        stop_os_ports();
        if (cfg.enabled) {
            return start_os_ports();
        }
    }
    return true;
}

std::vector<MidiMappingEntry> MidiEngine::list_mappings() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<MidiMappingEntry> out;
    out.reserve(mappings_.size());
    for (const auto& [_, m] : mappings_) out.push_back(m);
    std::sort(out.begin(), out.end(), [](const MidiMappingEntry& a, const MidiMappingEntry& b) {
        if (a.kind != b.kind) return static_cast<uint8_t>(a.kind) < static_cast<uint8_t>(b.kind);
        return a.note_or_cc < b.note_or_cc;
    });
    return out;
}

void MidiEngine::set_custom_mapping(MidiMessageKind kind, uint8_t note_or_cc, const std::string& action_id, const std::string& label) {
    std::lock_guard<std::mutex> lock(mu_);
    MidiMappingEntry e;
    e.note_or_cc = note_or_cc;
    e.kind = kind;
    e.action_id = action_id;
    e.label = label.empty() ? action_id : label;
    mappings_[mapping_key(kind, note_or_cc)] = std::move(e);
}

void MidiEngine::arm_midi_learn(const std::string& action_id) {
    std::lock_guard<std::mutex> lock(mu_);
    learn_action_id_ = action_id;
}

std::string MidiEngine::armed_learn_action() const {
    std::lock_guard<std::mutex> lock(mu_);
    return learn_action_id_;
}

void MidiEngine::append_log_locked(bool outbound, uint8_t channel, MidiMessageKind kind, uint8_t d1, uint8_t d2, const std::string& action) {
    MidiLogEntry entry;
    entry.sequence = next_seq_++;
    entry.is_outbound = outbound;
    entry.channel = channel;
    entry.kind = kind;
    entry.data1 = d1;
    entry.data2 = d2;
    entry.resolved_action = action;
    log_.push_back(std::move(entry));
    while (log_.size() > 64) log_.pop_front();
}

size_t MidiEngine::process_incoming_buffer(const uint8_t* data, size_t length) {
    if (!data) return 0;
    size_t handled = 0;
    // size_t, not the packet's UInt16 length type: `offset += 3` on a 65535-byte packet ending in
    // a truncated channel message wrapped to 0 and spun the CoreMIDI thread forever.
    size_t offset = 0;
    while (offset < length) {
        const uint8_t status = data[offset];
        const uint8_t msg_type = status & 0xF0;
        // Stray data bytes (SysEx payload / continuation packets), SysEx framing, system common
        // and real-time bytes. CoreMIDI and winmm never deliver running status, so a data byte
        // without a status byte is never the start of a channel message.
        if (status < 0x80 || msg_type == 0xF0) {
            ++offset;
            continue;
        }
        const size_t data_bytes = (msg_type == 0xC0 || msg_type == 0xD0) ? 1 : 2;
        if (length - offset <= data_bytes) break; // truncated message at the end of the packet
        const uint8_t d1 = data[offset + 1];
        const uint8_t d2 = data_bytes == 2 ? data[offset + 2] : 0;
        // A status byte where a data byte belongs (interleaved real-time, corrupt stream): drop
        // this message and resynchronise on that byte instead of swallowing it as data.
        if (d1 & 0x80) {
            offset += 1;
            continue;
        }
        if (d2 & 0x80) {
            offset += 2;
            continue;
        }
        if (process_incoming_bytes(status, d1, d2)) ++handled;
        offset += 1 + data_bytes;
    }
    return handled;
}

bool MidiEngine::process_incoming_bytes(uint8_t status, uint8_t data1, uint8_t data2) {
    const uint8_t msg_type = status & 0xF0;
    // Reachable with arbitrary bytes from the C ABI and the winmm callback: data bytes are 7-bit.
    // (Program Change has no second data byte, so whatever arrives there is ignored.)
    if (msg_type == 0xC0) data2 = 0;
    if ((data1 & 0x80) || (data2 & 0x80)) return false;
    const uint8_t channel = static_cast<uint8_t>((status & 0x0F) + 1); // 1..16

    MidiMessageKind kind = MidiMessageKind::NoteOn;
    if (msg_type == 0x90) {
        kind = (data2 == 0) ? MidiMessageKind::NoteOff : MidiMessageKind::NoteOn;
    } else if (msg_type == 0x80) {
        kind = MidiMessageKind::NoteOff;
    } else if (msg_type == 0xB0) {
        kind = MidiMessageKind::ControlChange;
    } else if (msg_type == 0xC0) {
        kind = MidiMessageKind::ProgramChange;
    } else {
        return false;
    }

    ActionCallback cb_copy;
    MidiActionCommand cmd;
    bool should_dispatch = false;

    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!config_.enabled) return false;
        if (config_.input_channel != 0 && config_.input_channel != static_cast<int32_t>(channel)) {
            append_log_locked(false, channel, kind, data1, data2, "Ignored (Channel Filter)");
            return false;
        }

        // Apply ProPresenter/Ableton note offset for Note On messages
        int32_t logical_data1 = static_cast<int32_t>(data1);
        if (kind == MidiMessageKind::NoteOn) {
            logical_data1 -= config_.note_offset;
            if (logical_data1 < 0 || logical_data1 > 127) {
                append_log_locked(false, channel, kind, data1, data2, "Out of Offset Range");
                return false;
            }
        }
        const uint8_t key_d1 = static_cast<uint8_t>(logical_data1);

        // 1-Click MIDI Learn mode captures NoteOn or CC and binds immediately!
        if (!learn_action_id_.empty() && (kind == MidiMessageKind::NoteOn || kind == MidiMessageKind::ControlChange)) {
            MidiMappingEntry learned;
            learned.note_or_cc = key_d1;
            learned.kind = kind;
            learned.action_id = learn_action_id_;
            learned.label = "Learned: " + learn_action_id_;
            mappings_[mapping_key(kind, key_d1)] = learned;
            append_log_locked(false, channel, kind, data1, data2, "Learned -> " + learn_action_id_);
            learn_action_id_.clear();
            return true;
        }

        if (kind == MidiMessageKind::NoteOff) {
            append_log_locked(false, channel, kind, data1, data2, "Note Off");
            return false;
        }

        auto it = mappings_.find(mapping_key(kind, key_d1));
        if (it == mappings_.end()) {
            append_log_locked(false, channel, kind, data1, data2, "Unmapped");
            return false;
        }

        cmd.action_id = it->second.action_id;
        cmd.velocity_param = static_cast<int32_t>(data2);
        cb_copy = action_cb_;
        should_dispatch = (cb_copy != nullptr);
        append_log_locked(false, channel, kind, data1, data2, it->second.action_id);
    }

    if (should_dispatch) {
        // Runs on the CoreMIDI / winmm callback thread: an exception here would unwind through
        // C frames and terminate the app.
        try {
            cb_copy(cmd);
        } catch (...) {
        }
    }
    return true;
}

bool MidiEngine::send_message(MidiMessageKind kind, uint8_t channel_1_to_16, uint8_t data1, uint8_t data2) {
    const uint8_t ch = static_cast<uint8_t>(std::clamp<int>(channel_1_to_16, 1, 16) - 1);
    uint8_t status = 0x90 | ch;
    size_t len = 3;
    switch (kind) {
        case MidiMessageKind::NoteOn:        status = static_cast<uint8_t>(0x90 | ch); len = 3; break;
        case MidiMessageKind::NoteOff:       status = static_cast<uint8_t>(0x80 | ch); len = 3; break;
        case MidiMessageKind::ControlChange: status = static_cast<uint8_t>(0xB0 | ch); len = 3; break;
        case MidiMessageKind::ProgramChange: status = static_cast<uint8_t>(0xC0 | ch); len = 2; break;
    }

    std::lock_guard<std::mutex> lock(mu_);
    const uint8_t bytes[3] = {status, static_cast<uint8_t>(data1 & 0x7F), static_cast<uint8_t>(data2 & 0x7F)};

#ifdef __APPLE__
    if (os_active_) {
        Byte pktBuf[64]{};
        auto* pktList = reinterpret_cast<MIDIPacketList*>(pktBuf);
        MIDIPacket* pkt = MIDIPacketListInit(pktList);
        pkt = MIDIPacketListAdd(pktList, sizeof(pktBuf), pkt, 0, len, bytes);
        if (pkt) {
            if (mac_virtual_out_) {
                MIDIReceived(static_cast<MIDIEndpointRef>(mac_virtual_out_), pktList);
            }
            if (mac_out_port_ && mac_connected_dst_) {
                MIDISend(static_cast<MIDIPortRef>(mac_out_port_), static_cast<MIDIEndpointRef>(mac_connected_dst_), pktList);
            }
        }
    }
#elif defined(_WIN32)
    if (os_active_ && win_midi_out_) {
        const DWORD packed = static_cast<DWORD>(bytes[0]) |
                             (static_cast<DWORD>(bytes[1]) << 8) |
                             (len == 3 ? (static_cast<DWORD>(bytes[2]) << 16) : 0u);
        midiOutShortMsg(static_cast<HMIDIOUT>(win_midi_out_), packed);
    }
#endif

    append_log_locked(true, static_cast<uint8_t>(ch + 1), kind, bytes[1], bytes[2], "Outbound Cue");
    return true;
}

std::vector<MidiLogEntry> MidiEngine::recent_log(size_t max_entries) const {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<MidiLogEntry> out;
    const size_t n = std::min(max_entries, log_.size());
    out.reserve(n);
    const size_t start = log_.size() - n;
    for (size_t i = start; i < log_.size(); ++i) {
        out.push_back(log_[i]);
    }
    return out;
}

bool MidiEngine::is_os_backend_active() const {
    std::lock_guard<std::mutex> lock(mu_);
    return os_active_;
}

} // namespace prezent::io
