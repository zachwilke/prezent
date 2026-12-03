import Foundation

public enum PrezentSettingsTab: String, CaseIterable, Identifiable {
    case general      = "General"
    case screens      = "Screens"
    case stageLayout  = "Stage Layout"
    case inputs       = "Inputs"
    case audio        = "Audio"
    case importPresets = "Import"
    case media        = "Media"
    case labels       = "Labels"
    case network      = "Network"
    case devices      = "Devices"
    case integrations = "Integrations"
    case sync         = "Backups"
    case advanced     = "Advanced"

    public var id: String { rawValue }

    public var icon: String {
        switch self {
        case .general:       return "gearshape.fill"
        case .screens:       return "display.2"
        case .stageLayout:   return "rectangle.3.group.fill"
        case .inputs:        return "video.fill"
        case .audio:         return "speaker.wave.2.fill"
        case .importPresets: return "square.and.arrow.down.on.square"
        case .media:         return "film.stack"
        case .labels:        return "tag.fill"
        case .network:       return "network"
        case .devices:       return "cable.connector"
        case .integrations:  return "puzzlepiece.extension.fill"
        case .sync:          return "externaldrive.badge.checkmark"
        case .advanced:      return "slider.horizontal.3"
        }
    }
}

public enum SlideViewMode: String, CaseIterable, Identifiable {
    case grid  = "Grid"
    case table = "Table"
    case easy  = "Easy"

    public var id: String { rawValue }

    public var icon: String {
        switch self {
        case .grid:  return "square.grid.2x2"
        case .table: return "list.bullet.rectangle"
        case .easy:  return "textformat.size.larger"
        }
    }
}

public enum ClassicViewLayout: String, CaseIterable, Identifiable {
    case previewAndLive      = "Preview & Live"
    case combined            = "Combined"
    case liveResourcePreview = "Resource Preview"

    public var id: String { rawValue }

    public var icon: String {
        switch self {
        case .previewAndLive:      return "rectangle.split.3x1"
        case .combined:            return "rectangle.split.2x1"
        case .liveResourcePreview: return "rectangle.bottomhalf.inset.filled"
        }
    }
}

public enum ClassicAlertTab: String, CaseIterable, Identifiable {
    case nursery  = "Nursery"
    case message  = "Message"
    case foldback = "Foldback"

    public var id: String { rawValue }

    public var icon: String {
        switch self {
        case .nursery:  return "figure.and.child.holdinghands"
        case .message:  return "megaphone.fill"
        case .foldback: return "person.wave.2.fill"
        }
    }
}

public struct ServiceIntervalModel: Identifiable, Hashable, Codable {
    public var id: String
    public var dayOfWeek: String
    public var startTime: String
    public var stopTime: String
    public var allowOverrun: Bool

    public init(id: String = UUID().uuidString, dayOfWeek: String, startTime: String, stopTime: String, allowOverrun: Bool = true) {
        self.id = id
        self.dayOfWeek = dayOfWeek
        self.startTime = startTime
        self.stopTime = stopTime
        self.allowOverrun = allowOverrun
    }

    public static let defaults: [ServiceIntervalModel] = [
        ServiceIntervalModel(id: "svc_sun_1", dayOfWeek: "Sunday", startTime: "09:00", stopTime: "10:15", allowOverrun: true),
        ServiceIntervalModel(id: "svc_sun_2", dayOfWeek: "Sunday", startTime: "10:45", stopTime: "12:00", allowOverrun: true),
        ServiceIntervalModel(id: "svc_wed_1", dayOfWeek: "Wednesday", startTime: "18:30", stopTime: "19:45", allowOverrun: true)
    ]
}

public struct TransitionChannelConfig: Hashable, Codable {
    public var style: String
    public var durationSeconds: Double

    public init(style: String = "Dissolve", durationSeconds: Double = 0.5) {
        self.style = style
        self.durationSeconds = durationSeconds
    }
}

public struct GroupLabelModel: Identifiable, Hashable, Codable {
    public var id: String
    public var name: String
    public var colorHex: String

    public init(id: String = UUID().uuidString, name: String, colorHex: String) {
        self.id = id
        self.name = name
        self.colorHex = colorHex
    }

    public static let defaults: [GroupLabelModel] = [
        GroupLabelModel(id: "grp_title",      name: "Title",      colorHex: "#6366F1"),
        GroupLabelModel(id: "grp_intro",      name: "Intro",      colorHex: "#0EA5E9"),
        GroupLabelModel(id: "grp_verse1",     name: "Verse 1",    colorHex: "#2563EB"),
        GroupLabelModel(id: "grp_verse2",     name: "Verse 2",    colorHex: "#1D4ED8"),
        GroupLabelModel(id: "grp_verse3",     name: "Verse 3",    colorHex: "#3B82F6"),
        GroupLabelModel(id: "grp_prechorus",  name: "Pre-Chorus", colorHex: "#8B5CF6"),
        GroupLabelModel(id: "grp_chorus",     name: "Chorus",     colorHex: "#EF4444"),
        GroupLabelModel(id: "grp_bridge",     name: "Bridge",     colorHex: "#F59E0B"),
        GroupLabelModel(id: "grp_tag",        name: "Tag",        colorHex: "#10B981"),
        GroupLabelModel(id: "grp_outro",      name: "Outro",      colorHex: "#64748B")
    ]
}

public struct KeyMappingEntry: Identifiable, Hashable, Codable {
    public let id: String
    public let menu: String
    public let command: String
    public let defaultShortcut: String
    public var customShortcut: String
    public var isCustomized: Bool { customShortcut != defaultShortcut }

    public static let proPresenterDefaults: [KeyMappingEntry] = [
        KeyMappingEntry(id: "settings",     menu: "Prezent",      command: "Open Settings",                       defaultShortcut: "⌘ ,",   customShortcut: "⌘ ,"),
        KeyMappingEntry(id: "new_pres",     menu: "File",         command: "New Presentation / Song",             defaultShortcut: "⌘ N",   customShortcut: "⌘ N"),
        KeyMappingEntry(id: "open_sched",   menu: "File",         command: "Open Schedule…",                      defaultShortcut: "⌘ O",   customShortcut: "⌘ O"),
        KeyMappingEntry(id: "save_sched",   menu: "File",         command: "Save Schedule",                       defaultShortcut: "⌘ S",   customShortcut: "⌘ S"),
        KeyMappingEntry(id: "save_sched_as", menu: "File",        command: "Save Schedule As…",                   defaultShortcut: "⌥ ⌘ S", customShortcut: "⌥ ⌘ S"),
        KeyMappingEntry(id: "import_file",  menu: "File",         command: "Import > File…",                      defaultShortcut: "⇧ ⌘ I", customShortcut: "⇧ ⌘ I"),
        KeyMappingEntry(id: "find",         menu: "Edit",         command: "Quick Search / Find",                 defaultShortcut: "⌘ F",   customShortcut: "⌘ F"),
        KeyMappingEntry(id: "next_slide",   menu: "Presentation", command: "Next Slide",                          defaultShortcut: "→",     customShortcut: "→"),
        KeyMappingEntry(id: "prev_slide",   menu: "Presentation", command: "Previous Slide",                      defaultShortcut: "←",     customShortcut: "←"),
        KeyMappingEntry(id: "clear_all",    menu: "Presentation", command: "Clear All Layers",                    defaultShortcut: "F1",    customShortcut: "F1"),
        KeyMappingEntry(id: "clear_slide",  menu: "Presentation", command: "Clear Slide Layer",                   defaultShortcut: "F2",    customShortcut: "F2"),
        KeyMappingEntry(id: "clear_media",  menu: "Presentation", command: "Clear Media / Video Input",           defaultShortcut: "F3",    customShortcut: "F3"),
        KeyMappingEntry(id: "clear_props",  menu: "Presentation", command: "Clear Props Layer",                   defaultShortcut: "F4",    customShortcut: "F4"),
        KeyMappingEntry(id: "clear_audio",  menu: "Presentation", command: "Clear Audio Layer",                   defaultShortcut: "F5",    customShortcut: "F5"),
        KeyMappingEntry(id: "clear_msg",    menu: "Presentation", command: "Clear Message Layer",                 defaultShortcut: "F6",    customShortcut: "F6"),
        KeyMappingEntry(id: "clear_ann",    menu: "Presentation", command: "Clear Announcements Layer",           defaultShortcut: "F7",    customShortcut: "F7"),
        KeyMappingEntry(id: "stage_only",   menu: "Presentation", command: "Show Slide on Stage Screens Only",    defaultShortcut: "⌘ 0",   customShortcut: "⌘ 0"),
        KeyMappingEntry(id: "tog_aud",      menu: "Screens",      command: "Toggle Audience Output Screens",      defaultShortcut: "⌘ 1",   customShortcut: "⌘ 1"),
        KeyMappingEntry(id: "edit_looks",   menu: "Screens",      command: "Open Edit Looks",                     defaultShortcut: "⇧ ⌘ 1", customShortcut: "⇧ ⌘ 1"),
        KeyMappingEntry(id: "tog_stage",    menu: "Screens",      command: "Toggle Stage Display Screens",        defaultShortcut: "⌘ 2",   customShortcut: "⌘ 2"),
        KeyMappingEntry(id: "cfg_screens",  menu: "Screens",      command: "Open Configure Screens",              defaultShortcut: "⌥ ⌘ 1", customShortcut: "⌥ ⌘ 1"),
        KeyMappingEntry(id: "view_show",    menu: "View",         command: "Show Mode",                           defaultShortcut: "⌃ S",   customShortcut: "⌃ S"),
        KeyMappingEntry(id: "view_reflow",  menu: "View",         command: "Reflow / Lyric Editor",               defaultShortcut: "⌃ R",   customShortcut: "⌃ R"),
        KeyMappingEntry(id: "view_bibles",  menu: "View",         command: "Bibles",                              defaultShortcut: "⌃ B",   customShortcut: "⌃ B"),
        KeyMappingEntry(id: "view_timers",  menu: "View",         command: "Timers",                              defaultShortcut: "⌃ C",   customShortcut: "⌃ C"),
        KeyMappingEntry(id: "view_msgs",    menu: "View",         command: "Messages",                            defaultShortcut: "⌃ M",   customShortcut: "⌃ M"),
        KeyMappingEntry(id: "view_props",   menu: "View",         command: "Props",                               defaultShortcut: "⌃ P",   customShortcut: "⌃ P"),
        KeyMappingEntry(id: "view_stage",   menu: "View",         command: "Stage Controls",                      defaultShortcut: "⇧ ⌘ S", customShortcut: "⇧ ⌘ S"),
        KeyMappingEntry(id: "view_lowlight", menu: "View",        command: "Toggle Low Light Mode (Crowd)",       defaultShortcut: "⇧ ⌘ L", customShortcut: "⇧ ⌘ L")
    ]
}
