import AppKit
import AVFoundation
import CoreVideo
import CPrezentCore
import CPrezentEngine
import Foundation
import QuartzCore
import Security
import SwiftUI
import UniformTypeIdentifiers

public enum WorkspaceMode: Int, CaseIterable, Identifiable {
    case studio = 0   // ProPresenter-familiar
    case classic = 1  // EasyWorship-familiar

    public var id: Int { rawValue }

    public var title: String {
        switch self {
        case .studio: return "Studio (Pro-Style)"
        case .classic: return "Classic (EasyWorship-Style)"
        }
    }

    public var scheduleLabel: String {
        switch self {
        case .studio: return "Playlist"
        case .classic: return "Schedule"
        }
    }
}

public enum PrezentTestPatternKind: Int32, CaseIterable, Identifiable, Hashable {
    case off = 0
    case alignmentGrid = 1
    case smpteBars = 2
    case edgeBlend = 3
    case focusLedMap = 4
    case grayscaleRgb = 5
    case safeAreas = 6
    case customImage = 7
    case avSync = 8

    public var id: Int32 { rawValue }

    public var shortLabel: String {
        switch self {
        case .off:           return "Off"
        case .alignmentGrid: return "Grid"
        case .smpteBars:     return "SMPTE"
        case .edgeBlend:     return "Edge Blend"
        case .focusLedMap:   return "Focus / LED"
        case .grayscaleRgb:  return "Color"
        case .safeAreas:     return "Safe Areas"
        case .customImage:   return "Custom…"
        case .avSync:        return "A/V Sync"
        }
    }

    public var title: String {
        switch self {
        case .off:           return "Off (Normal Output)"
        case .alignmentGrid: return "Alignment Grid"
        case .smpteBars:     return "SMPTE RP 219 Color Bars"
        case .edgeBlend:     return "Edge Blend & Gamma"
        case .focusLedMap:   return "Focus & LED Pixel Map"
        case .grayscaleRgb:  return "Grayscale & RGB Purity"
        case .safeAreas:     return "Broadcast Safe Areas"
        case .customImage:   return "Custom Calibration Image"
        case .avSync:        return "A/V Sync (Beep + Flash)"
        }
    }

    public var icon: String {
        switch self {
        case .off:           return "eye.slash"
        case .alignmentGrid: return "grid"
        case .smpteBars:     return "chart.bar.fill"
        case .edgeBlend:     return "square.on.square.intersection.dashed"
        case .focusLedMap:   return "scope"
        case .grayscaleRgb:  return "paintpalette"
        case .safeAreas:     return "viewfinder"
        case .customImage:   return "photo"
        case .avSync:        return "metronome"
        }
    }

    public var tooltip: String {
        switch self {
        case .off:           return "Turn off calibration test pattern and resume normal presentation output"
        case .alignmentGrid: return "16×9 crosshatch, corner brackets, diagonals & aspect circles for projector alignment & keystone"
        case .smpteBars:     return "Rec.709 SMPTE RP 219 HD color bars + PLUGE black/white level calibration"
        case .edgeBlend:     return "50% mid-gray uniformity field, L/R overlap percentage rulers & phase-alignment chevrons"
        case .focusLedMap:   return "1px/2px Nyquist optical lens focus gratings & numbered LED cabinet tile map"
        case .grayscaleRgb:  return "16-step luminance patches, RGBCMY purity swatches & continuous banding ramps"
        case .safeAreas:     return "93% Action / 90% Title / 80% Sanctuary safe zones, 4:3, 2.39:1 scope & lower-third guide"
        case .customImage:   return "Project a custom PNG/JPEG calibration image through this screen's live warp & blend"
        case .avSync:        return "Once per second: a white flash on screen and a 1 kHz beep through the main audio output. Adjust the audio delay until they line up."
        }
    }

    public var fileSlug: String {
        switch self {
        case .off:           return "none"
        case .alignmentGrid: return "alignment_grid"
        case .smpteBars:     return "smpte_rp219_bars"
        case .edgeBlend:     return "edge_blend_gamma"
        case .focusLedMap:   return "focus_led_map"
        case .grayscaleRgb:  return "grayscale_rgb_match"
        case .safeAreas:     return "broadcast_safe_areas"
        case .customImage:   return "custom_pattern"
        case .avSync:        return "av_sync"
        }
    }

    public var isProcedural: Bool {
        (rawValue >= 1 && rawValue <= 6) || self == .avSync
    }
}

public struct ScheduleItemModel: Identifiable, Hashable {
    public let id: String
    public let index: Int
    public let itemId: String
    public let title: String
    public let kind: String
}

public struct LibraryItemModel: Identifiable, Hashable {
    public let id: String
    public let libraryName: String
    public let kind: String
    public let title: String
    public let author: String
    public let ccliNumber: String
    public let sourceOrigin: String
}

public struct SlideModel: Identifiable, Hashable {
    public let id: String
    public let itemId: String
    public let index: Int
    public let masterIndex: Int
    public let groupLabel: String
    public let groupColorHex: String
    public let text: String
    public let mediaPath: String
    public let notes: String
    public let secondaryText: String
    public let chordsText: String
    public let transitionKind: Int
    public let hasTransitionOverride: Bool
    public let transitionDurationMs: Int

    public init(
        id: String,
        itemId: String,
        index: Int,
        masterIndex: Int? = nil,
        groupLabel: String,
        groupColorHex: String,
        text: String,
        mediaPath: String = "",
        notes: String = "",
        secondaryText: String = "",
        chordsText: String = "",
        transitionKind: Int = 1,
        hasTransitionOverride: Bool = false,
        transitionDurationMs: Int = 220
    ) {
        self.id = id
        self.itemId = itemId
        self.index = index
        self.masterIndex = masterIndex ?? index
        self.groupLabel = groupLabel
        self.groupColorHex = groupColorHex
        self.text = text
        self.mediaPath = mediaPath
        self.notes = notes
        self.secondaryText = secondaryText
        self.chordsText = chordsText
        self.transitionKind = transitionKind
        self.hasTransitionOverride = hasTransitionOverride
        self.transitionDurationMs = transitionDurationMs
    }
}

public struct VideoPlaybackConfigModel: Equatable {
    public var targetRefreshHz: Int = 0       // 0 = Auto (Match Display 60/120/144/240 Hz)
    public var highQuality10Bit: Bool = true
    public var vsyncEnabled: Bool = true
    public var hwVideoDecode: Bool = true
    public var lowLatencyTripleBuffer: Bool = true
}

public struct PlaybackTelemetryModel: Equatable {
    public var displayRefreshHz: Double = 60.0
    public var targetRefreshHz: Double = 60.0
    public var measuredFps: Double = 60.0
    public var videoFps: Double = 0.0
    public var videoWidth: Int = 0
    public var videoHeight: Int = 0
    public var totalFrames: UInt64 = 0
    public var droppedFrames: UInt64 = 0
    public var vsyncLocked: Bool = true
    public var is10BitPipeline: Bool = false
    public var hwDecodeActive: Bool = true
    public var pixelFormat: String = "NV12 Zero-Copy"
    public var pacerMode: String = "CVDisplayLink VSync"
}

public struct MidiDeviceModel: Identifiable, Hashable {
    public var id: String { "\(isInput ? "in" : "out")_\(isVirtual ? "v" : "h")_\(index)_\(name)" }
    public let index: Int
    public let isInput: Bool
    public let isVirtual: Bool
    public let isConnected: Bool
    public let name: String
}

public struct MidiConfigModel: Equatable {
    public var enabled: Bool = true
    public var autoReconnect: Bool = true
    public var osBackendActive: Bool = false
    public var inputChannel: Int = 0          // 0 = Omni (All), 1..16
    public var noteOffset: Int = 0            // 0 (ProPresenter C-2), +12/-12 (Ableton)
    public var inputDeviceIndex: Int = -1
    public var outputDeviceIndex: Int = -1
}

public struct MidiMappingModel: Identifiable, Hashable {
    public var id: String { "\(messageKind)_\(noteOrCC)_\(actionId)" }
    public let noteOrCC: Int
    public let messageKind: Int
    public let actionId: String
    public let label: String
}

public struct MidiLogModel: Identifiable, Hashable {
    public var id: UInt64 { sequence }
    public let sequence: UInt64
    public let isOutbound: Bool
    public let channel: Int
    public let messageKind: Int
    public let data1: Int
    public let data2: Int
    public let resolvedAction: String
}

public struct DeckLinkDeviceModel: Identifiable, Hashable {
    public var id: Int { deviceIndex }
    public let deviceIndex: Int
    public let modelName: String
    public let displayName: String
    public let supportsOutput: Bool
    public let supportsInput: Bool
    public let supportsExternalKeying: Bool
    public let supportsInternalKeying: Bool
    public let isActiveOutput: Bool
}

public struct DeckLinkConfigModel: Equatable {
    public var enabled: Bool = false
    public var runtimeAvailable: Bool = false
    public var outputDeviceIndex: Int = 0
    public var inputDeviceIndex: Int = -1
    public var videoMode: String = "1080p59.94"
    public var pixelFormat: Int = 0           // 0 = BGRA8 Alpha, 1 = 10-bit v210, 2 = 10-bit r210
    public var keyingMode: Int = 1            // 0 = Standard SDI, 1 = External Key+Fill (ATEM), 2 = Internal Keyer
    public var keyLevel: Int = 255
    public var premultipliedAlpha: Bool = true
    public var referenceSyncEnabled: Bool = true
    public var framesSubmitted: UInt64 = 0
    public var libraryPath: String = ""
}

public struct AtemConfigModel: Equatable {
    public var enabled: Bool = false
    public var ipAddress: String = "192.168.10.240"
    public var port: Int = 9910
    public var lastProgramInput: Int = 1
    public var lastPreviewInput: Int = 2
    public var dsk1OnAir: Bool = false
    public var dsk2OnAir: Bool = false
    public var commandsSent: UInt64 = 0
    public var lastStatus: String = "Idle"
    public var connected: Bool = false
    public var sessionId: UInt16 = 0
}

public struct WorshipPadModel: Equatable {
    public var active: Bool = false
    public var keyName: String = "G"
    public var volume: Float = 0.55
    public var crossfadeMs: Int = 2000
    public var busId: String = "bus_foh"

    public static let allKeys: [String] = ["C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"]
}

public struct PcoServiceTypeModel: Identifiable, Equatable, Hashable {
    public let id: String
    public let name: String
}

public struct PcoPlanSummaryModel: Identifiable, Equatable, Hashable {
    public let id: String
    public let serviceTypeId: String
    public let title: String
    public let dates: String
    public let sortDate: String
}

public struct CoreServiceIntervalModel: Identifiable, Equatable, Hashable {
    public var id: String
    public var name: String
    public var weekday: Int        // -1 = Every day, 0 = Sunday .. 6 = Saturday
    public var hour24: Int
    public var minute: Int
    public var enabled: Bool
    public var actionKind: String  // "timer_start", "timer_reset", "macro", "worship_pad"
    public var targetId: String

    public var formattedTime: String {
        String(format: "%02d:%02d", hour24, minute)
    }

    public var weekdayLabel: String {
        switch weekday {
        case 0: return "Sunday"
        case 1: return "Monday"
        case 2: return "Tuesday"
        case 3: return "Wednesday"
        case 4: return "Thursday"
        case 5: return "Friday"
        case 6: return "Saturday"
        default: return "Every Day"
        }
    }
}

public struct ScriptureSearchHitModel: Identifiable, Hashable {
    public let id: String
    public let bibleAbbrev: String
    public let reference: String
    public let text: String
}

public enum ScriptureSuggestionKind: Int, Hashable {
    case book = 0
    case reference = 1
    case verse = 2
}

public struct ScriptureSuggestionModel: Identifiable, Hashable {
    public let id: String
    public let kind: ScriptureSuggestionKind
    public let bookNum: Int
    public let chapter: Int
    public let verseStart: Int
    public let verseEnd: Int
    public let chapterCount: Int
    public let score: Int
    public let cachedInActive: Bool
    public let bibleAbbrev: String
    public let completion: String
    public let displayRef: String
    public let matchHint: String
    public let snippet: String
}

public struct BibleTranslationModel: Identifiable, Hashable {
    public var id: String { abbreviation }
    public let abbreviation: String
    public let name: String
    public let provider: String
    public let defaultApiBibleId: String
    public let copyrightNotice: String
    public let isPublicDomain: Bool
    public let requiresApiKey: Bool
    public let cachedVerseCount: Int

    public var pickerLabel: String {
        if cachedVerseCount > 0 {
            return "\(abbreviation) (\(cachedVerseCount))"
        }
        switch provider {
        case "esv": return "\(abbreviation) · ESV API"
        case "nlt": return "\(abbreviation) · Tyndale"
        case "api_bible": return "\(abbreviation) · API.Bible"
        default: return isPublicDomain ? "\(abbreviation) (PD)" : abbreviation
        }
    }
}

public struct MigrationScanModel {
    public let found: Bool
    public let sourceKind: String
    public let presentations: Int
    public let libraries: Int
    public let playlists: Int
    public let themes: Int
    public let media: Int
    public let summary: String
}

public struct ScreenModel: Identifiable, Hashable {
    public let id: String
    public let name: String
    public let role: String
}

public struct LookModel: Identifiable, Hashable {
    public let id: String
    public let name: String
    public let isActive: Bool
}

public struct TimerModel: Identifiable, Hashable {
    public let id: String
    public let name: String
    public let isRunning: Bool
    public let isOverrun: Bool
    public let formattedTime: String
}

public struct PropModel: Identifiable, Hashable {
    public let id: String
    public let name: String
    public let textContent: String
    public let position: String
    public let isActive: Bool
}

public struct MacroModel: Identifiable, Hashable {
    public let id: String
    public let name: String
    public let colorHex: String
    public let actionCount: Int
}

public struct AudioBusModel: Identifiable, Hashable {
    public let id: String
    public let name: String
    public let channelStart: Int
    public let channelCount: Int
    public let gainDb: Float
    public let muted: Bool
}

public struct AudioTrackModel: Identifiable, Hashable {
    public let id: String
    public let playlistName: String
    public let title: String
    public let filePath: String
    public let busId: String
    public let loopEnabled: Bool
    public let isPlaying: Bool
}

public struct BroadcastStatusModel: Equatable {
    public let ndiRuntimeAvailable: Bool
    public let ndiSenderActive: Bool
    public let deckLinkRuntimeAvailable: Bool
    public let liveVideoInputEnabled: Bool
    public let ndiSourceName: String
    public let activeAudioTrackPath: String
    public let activeAudioBusId: String
    public let activeAudioChannelStart: Int
}

public struct CcliUsageModel: Identifiable, Hashable {
    public let id: String
    public let songTitle: String
    public let author: String
    public let ccliNumber: String
    public let serviceDate: String
    public let displayCount: Int
}

public struct ThemeConfigModel: Identifiable, Equatable, Hashable {
    public var id: String = ""
    public var name: String = "Untitled Theme"
    public var layoutStyle: Int = 0         // 0 = Fullscreen, 1 = Lower-Third, 2 = Scripture
    public var textAlign: Int = 1           // 0 = Left, 1 = Center, 2 = Right
    public var verticalAlign: Int = 1       // 0 = Top, 1 = Middle, 2 = Bottom
    public var fontWeight: Int = 700        // 400 = Regular, 600 = SemiBold, 700 = Bold
    public var fontSizeRatio: Float = 0.062
    public var lineSpacingRatio: Float = 1.28
    public var boxX: Float = 0.09
    public var boxY: Float = 0.12
    public var boxW: Float = 0.82
    public var boxH: Float = 0.76
    public var outlineWidth: Float = 0.0
    public var shadowOffsetX: Float = 3.0
    public var shadowOffsetY: Float = 4.0
    public var transparentBg: Bool = false
    public var drawShadow: Bool = true
    public var uppercase: Bool = false
    public var fontFamily: String = "System Sans"
    public var textColor: String = "#F8FAFC"
    public var outlineColor: String = "#000000"
    public var shadowColor: String = "#000000B8"
    public var scrimColor: String = "#00000000"
    public var backgroundColor: String = "#0B0D12"
    public var backgroundMediaPath: String = ""
    public var secondaryFontSizeRatio: Float = 0.044
    public var secondaryTextColor: String = "#67E8F9"

    public var isSystemTheme: Bool {
        id == "theme_fullscreen" || id == "theme_lower_third" || id == "theme_scripture"
    }

    public init() {}
}

public enum TransitionKindOption: Int, CaseIterable, Identifiable, Hashable {
    case cut = 0
    case dissolve = 1
    case fadeBlack = 2
    case slideLeft = 3
    case slideRight = 4
    case pushUp = 5

    public var id: Int { rawValue }

    public var title: String {
        switch self {
        case .cut: return "Cut (Instant)"
        case .dissolve: return "Dissolve"
        case .fadeBlack: return "Fade Through Black"
        case .slideLeft: return "Slide Left"
        case .slideRight: return "Slide Right"
        case .pushUp: return "Push Up"
        }
    }

    public var cValue: PrezentTransitionKind {
        PrezentTransitionKind(rawValue: UInt32(rawValue))
    }
}

public struct WatchFolderModel: Identifiable, Equatable, Hashable {
    public let id: String
    public let folderPath: String
    public let label: String
    public let defaultTag: String
    public let enabled: Bool
    public let itemCount: Int
}

public struct MediaAssetModel: Identifiable, Equatable, Hashable {
    public let id: String
    public let filePath: String
    public let folderId: String
    public let title: String
    public let mediaKind: String
    public let tag: String
    public let fileSizeBytes: Int64
    public let mtimeSec: Int64
}

public struct StageWidgetRectModel: Identifiable, Equatable, Hashable {
    public var id: String { widgetId }
    public var widgetId: String
    public var visible: Bool
    public var x: Float
    public var y: Float
    public var w: Float
    public var h: Float
    public var fontScale: Float
    public var colorHex: String

    public var displayTitle: String {
        switch widgetId {
        case "current_slide": return "Current Slide"
        case "next_slide": return "Next Slide"
        case "clock": return "Wall Clock"
        case "timer": return "Countdown Timer"
        case "notes": return "Speaker / Band Notes"
        case "stage_message": return "Stage Alert Banner"
        case "progress_bar": return "Slide Progress Bar"
        default: return widgetId
        }
    }
}

public struct StageLayoutConfigModel: Equatable {
    public var id: String = "stage_default"
    public var name: String = "Default Stage Layout"
    public var isActive: Bool = true
    public var widgets: [StageWidgetRectModel] = []

    public init() {}
}

public enum SyncRoleOption: Int, CaseIterable, Identifiable {
    case off = 0
    case leader = 1
    case follower = 2

    public var id: Int { rawValue }

    public var title: String {
        switch self {
        case .off: return "Off (Standalone)"
        case .leader: return "Leader (Broadcast Cues & Library)"
        case .follower: return "Follower (Mirror Leader)"
        }
    }
}

public struct SyncConfigModel: Equatable {
    public var role: SyncRoleOption
    public var mirrorLiveCues: Bool
    public var syncLibraryDeltas: Bool
    public var leaderUrl: String
    public var accessToken: String
    public var lastStatus: String

    public init(
        role: SyncRoleOption = .off,
        mirrorLiveCues: Bool = true,
        syncLibraryDeltas: Bool = true,
        leaderUrl: String = "",
        accessToken: String = "",
        lastStatus: String = "Idle"
    ) {
        self.role = role
        self.mirrorLiveCues = mirrorLiveCues
        self.syncLibraryDeltas = syncLibraryDeltas
        self.leaderUrl = leaderUrl
        self.accessToken = accessToken
        self.lastStatus = lastStatus
    }
}

public enum PreflightStatusLevel: Int, Equatable {
    case pass = 0
    case warn = 1
    case fail = 2
}

public struct PreflightCheckModel: Identifiable, Equatable, Hashable {
    public let id: String
    public let category: String
    public let title: String
    public let detail: String
    public let status: PreflightStatusLevel
    public let actionHint: String
}

public struct CopyrightConfigModel: Equatable {
    public var mode: Int = 1                // 0=Off, 1=First, 2=Last, 3=First+Last, 4=All
    public var fontSizeRatio: Float = 0.022
    public var showTitle: Bool = true
    public var showAuthor: Bool = true
    public var showCopyright: Bool = true
    public var showCcli: Bool = true
    public var ccliLicenseNumber: String = ""

    public init() {}
}

public struct SongArrangementModel: Identifiable, Equatable, Hashable {
    public let id: String
    public let itemId: String
    public let name: String
    public let groups: [String]
    public let isDefault: Bool
    public let effectiveSlideCount: Int
}

public struct MasterSectionGroup: Identifiable, Hashable {
    public var id: String { label.lowercased() }
    public let label: String
    public let colorHex: String
    public let slideCount: Int
}

public struct PluginSummaryModel: Identifiable, Hashable {
    public let id: String
    public let name: String
    public let version: String
    public let author: String
    public let eventsReceived: UInt32
    /// Faults that escaped the plugin's event handler.
    public let failures: UInt32
    /// The core stopped sending it events after a failure; it stays listed.
    public let disabled: Bool
}

public struct ProductionStatusModel: Equatable {
    public let isRecording: Bool
    public let isStreamingRtmp: Bool
    public let liveCaptionsEnabled: Bool
    public let localeIsRtl: Bool
    public let recordedFrames: UInt64
    public let loadedPluginsCount: Int
    public let activeLocale: String
    public let activeCaptionText: String
}

public struct OnlineSongHitModel: Identifiable, Hashable {
    public let id: String
    public let provider: String
    public let externalId: String
    public let title: String
    public let author: String
    public let ccliNumber: String
    public let copyright: String
    public let isPublicDomain: Bool
    public let previewLyrics: String
}

public struct SmartPastePreviewModel: Equatable {
    public let detected: Bool
    public let formatKind: String
    public let title: String
    public let author: String
    public let ccliNumber: String
    public let estimatedSlides: Int
}

public struct ExtractedWebLyricsModel: Equatable {
    public let ok: Bool
    public let blockedByCaptcha: Bool
    public let title: String
    public let author: String
    public let ccliNumber: String
    public let copyright: String
    public let sourceHost: String
    public let extractionMethod: String
    public let message: String
    public let lyrics: String
}

public struct GpuAdapterModel: Identifiable, Hashable {
    public var id: Int { adapterIndex }
    public let adapterIndex: Int
    public let vendorId: UInt32
    public let deviceId: UInt32
    public let dedicatedVramMb: UInt64
    public let sharedMemoryMb: UInt64
    public let isHardwareAccelerated: Bool
    public let isUnifiedMemory: Bool
    public let isHighPerformance: Bool
    public let supportsHwVideoDecode: Bool
    public let supportsHwVideoEncode: Bool
    public let supportsBcHapTextures: Bool
    public let supportsNv12ZeroCopy: Bool
    public let isActive: Bool
    public let name: String
    public let vendor: String
    public let backend: String
    public let gpuFamily: String
}

@MainActor
public final class EngineStore: ObservableObject {
    private var core: OpaquePointer?
    private var renderer: OpaquePointer?
    private var frameTimer: Timer?

    @Published public var workspaceMode: WorkspaceMode = .studio
    @Published public var scheduleItems: [ScheduleItemModel] = []
    @Published public var libraryItems: [LibraryItemModel] = []
    @Published public var librarySearchQuery: String = ""
    /// True when the library has more rows than one page: the list is a window, search finds the rest.
    @Published public private(set) var libraryListIsTruncated: Bool = false
    private var librarySearchDebounce: Task<Void, Never>?
    public static let libraryPageSize = 1000
    @Published public var selectedItemId: String = ""
    @Published public var selectedSlides: [SlideModel] = []
    @Published public var liveSlides: [SlideModel] = []

    @Published public var liveItemId: String = ""
    @Published public var liveSlideIndex: Int = -1
    @Published public var liveSlideText: String = ""
    @Published public var liveReference: String = ""
    @Published public var activeMediaPath: String = ""

    @Published public var previewItemId: String = ""
    @Published public var previewSlideIndex: Int = -1
    @Published public var previewSlideText: String = ""

    @Published public var isBlackout: Bool = false
    @Published public var isLogoActive: Bool = false
    @Published public var isAudienceOutputOpen: Bool = false
    @Published public private(set) var globalTestPattern: PrezentTestPatternKind = .off
    @Published public private(set) var screenTestPatterns: [String: PrezentTestPatternKind] = [:]
    @Published public private(set) var customTestPatternPath: String = ""

    public var hasAnyActiveTestPattern: Bool {
        globalTestPattern != .off || screenTestPatterns.values.contains(where: { $0 != .off })
    }

    public var isAvSyncTestActive: Bool {
        globalTestPattern == .avSync || screenTestPatterns.values.contains(.avSync)
    }

    /// Live readout of the A/V sync test (polled by housekeeping only while the test runs).
    @Published public private(set) var avSyncAudioLatencyMs: Double = 0
    @Published public private(set) var avSyncBeatCount: UInt64 = 0

    /// Delay of the audio sent to NDI / streams (separate from the room speakers' coreAudioDelayMs).
    @Published public private(set) var streamAudioDelayMs: Int = 0
    /// Per-screen picture delay as set (show setting) and as the renderer actually applies it.
    @Published public private(set) var screenVideoDelayMs: [String: Int] = [:]
    @Published public private(set) var screenEffectiveVideoDelayMs: [String: Int] = [:]

    // Automatic A/V sync measurement (camera + microphone at an audience seat)
    @Published public private(set) var avSyncCameras: [AvCaptureDeviceOption] = []
    @Published public private(set) var avSyncMicrophones: [AvCaptureDeviceOption] = []
    @Published public var avSyncCameraId: String = ""
    @Published public var avSyncMicrophoneId: String = ""
    @Published public private(set) var avSyncMeasurement = AvSyncMeasurementModel()
    /// Screen the last measurement was started on (its suggestions apply to that screen).
    @Published public private(set) var avSyncMeasurementScreenId: String = ""
    /// Problem before the engine could start measuring (no permission, test not showing, …).
    @Published public private(set) var avSyncMeasurementError: String = ""
    @Published public private(set) var avSyncCaptureAccessDenied: Bool = false
    private var avSyncPanelsVisible: Int = 0
    private var captureDeviceObservers: [NSObjectProtocol] = []

    // Reliability status the operator must always be able to see (OperatorStatusViews.swift)
    @Published public private(set) var libraryOpenFailure: LibraryOpenFailureModel?
    @Published public private(set) var persistenceWarning: String = ""
    @Published public private(set) var audienceOutputStatus = AudienceOutputStatusModel()
    @Published public private(set) var audienceOutputWarning: String = ""
    /// The graphics engine could not be created; retried with back-off until it starts.
    @Published public private(set) var rendererWarning: String = ""
    /// One-off message for the main window (failed action, where a recording was saved); dismissible.
    /// Every non-empty value is also kept in `noticeLog`.
    @Published public var operatorNotice: String = "" {
        didSet {
            let revealPath = pendingNoticeRevealPath
            pendingNoticeRevealPath = ""
            if operatorNoticeRevealPath != revealPath { operatorNoticeRevealPath = revealPath }
            guard !operatorNotice.isEmpty else { return }
            noticeLog = OperatorSafety.appendingNotice(noticeLog, text: operatorNotice, revealPath: revealPath, date: Date())
        }
    }
    /// File the current notice offers "Reveal in Finder" for; empty for plain notices.
    @Published public private(set) var operatorNoticeRevealPath: String = ""
    /// The last ~20 notices with their times, oldest first (OperatorNoticeHistoryButton).
    @Published public private(set) var noticeLog: [OperatorNoticeEntry] = []
    private var pendingNoticeRevealPath: String = ""
    private var lastRendererNoticeSerial: UInt32 = 0
    /// PREZENT_RENDER_CAP_* bits of the running renderer; 0 until it has started.
    @Published public private(set) var rendererCapabilities: UInt32 = 0
    /// True while a temporary session has no starter content (banner offers "Load sample content").
    @Published public private(set) var canLoadSampleContent: Bool = false
    /// CGDirectDisplayID the audience output should open on; 0 = automatic (first external display).
    @Published public var audienceDisplayID: UInt32 = UInt32(truncatingIfNeeded: UserDefaults.standard.integer(forKey: "prezent.screens.audienceDisplayID")) {
        didSet { UserDefaults.standard.set(Int(audienceDisplayID), forKey: "prezent.screens.audienceDisplayID") }
    }
    /// Live list of physical displays currently connected to this Mac (updated on display plug/unplug/rearrangement).
    @Published public private(set) var connectedDisplays: [AttachedDisplay] = []
    @Published public private(set) var isIdentifyingScreens: Bool = false
    private var screenParamsObserver: NSObjectProtocol?
    private var identifyPanels: [NSPanel] = []
    private var identifyDismissTask: Task<Void, Never>?
    private var libraryPath: String = ""
    private var usesDefaultLibrary = true
    private var isTemporarySession = false
    private var libraryProblemForBanner: String = ""
    private var sampleContentLoaded = false
    private var startupAudienceOpenFailed = false
    /// The audience output was asked for (startup setting or ⌘1) before the renderer existed.
    private var audienceOutputWanted = false
    private var rendererRetryTask: Task<Void, Never>?
    /// Detached jobs currently inside the core; the engine must not be destroyed under them.
    private let coreJobs = CoreJobTracker()
    /// How long quitting waits for a detached import / export before abandoning it.
    private static let shutdownJobGraceSeconds: TimeInterval = 10
    private var didShutDown = false
    private var lastRecordingPath: String = ""
    /// True between a successful start and a stop made from this UI; lets a recording that ended
    /// on its own (encoder failed to start, disk full, stopped by a remote) be reported.
    private var recordingExpected = false
    @Published public var backendName: String = "Metal + AVFoundation"
    @Published public var activeGpu: GpuAdapterModel?
    @Published public var gpuAdapters: [GpuAdapterModel] = []
    @Published public var hasDeterministicText: Bool = false

    @Published public var scriptureQuery: String = "jn 3:16-17"
    @Published public var scriptureTranslation: String = "BSB"
    @Published public var bibleTranslations: [BibleTranslationModel] = []
    @Published public var scriptureFetchInProgress: Bool = false
    @Published public var scripturePreviewRef: String = ""
    @Published public var scripturePreviewText: String = ""
    @Published public var scriptureKeywordHits: [ScriptureSearchHitModel] = []
    @Published public var scriptureSuggestions: [ScriptureSuggestionModel] = []
    @Published public var statusBanner: String = ""

    @Published public var esvApiKey: String = UserDefaults.standard.string(forKey: "prezent.bible.esvApiKey") ?? "" {
        didSet { UserDefaults.standard.set(esvApiKey, forKey: "prezent.bible.esvApiKey") }
    }
    @Published public var apiBibleKey: String = UserDefaults.standard.string(forKey: "prezent.bible.apiBibleKey") ?? "" {
        didSet { UserDefaults.standard.set(apiBibleKey, forKey: "prezent.bible.apiBibleKey") }
    }
    @Published public var nltApiKey: String = UserDefaults.standard.string(forKey: "prezent.bible.nltApiKey") ?? "" {
        didSet { UserDefaults.standard.set(nltApiKey, forKey: "prezent.bible.nltApiKey") }
    }
    private var scriptureAutoFetchTask: Task<Void, Never>?
    private var scriptureFetchTask: Task<Void, Never>?
    private var scriptureFetchGeneration = 0
    @Published public private(set) var bibleImportInProgress: Bool = false

    @Published public var showOnboarding: Bool = false
    @Published public var hasCompletedOnboarding: Bool = UserDefaults.standard.bool(forKey: "prezent.onboarding.completed") {
        didSet { UserDefaults.standard.set(hasCompletedOnboarding, forKey: "prezent.onboarding.completed") }
    }
    /// Anonymous usage statistics (Support/Telemetry.swift). On unless turned off; nothing is sent until the
    /// choice has been shown (onboarding, or the one-time notice for installs that finished onboarding before).
    @Published public var shareAnonymousUsage: Bool = UserDefaults.standard.object(forKey: TelemetryKeys.enabled) as? Bool ?? true {
        didSet {
            UserDefaults.standard.set(shareAnonymousUsage, forKey: TelemetryKeys.enabled)
            if !shareAnonymousUsage { TelemetryKeys.clearLocalData() }   // also forgets the install ID
        }
    }
    @Published public var telemetryNoticeShown: Bool = UserDefaults.standard.bool(forKey: TelemetryKeys.noticeShown) {
        didSet { UserDefaults.standard.set(telemetryNoticeShown, forKey: TelemetryKeys.noticeShown) }
    }
    @Published public var showSongSelect: Bool = false
    @Published public var showLyricEditor: Bool = false
    /// Set to open the Settings window (the main window opens it and clears this); not a sheet any more.
    @Published public var showSettingsSheet: Bool = false
    @Published public var selectedSettingsTab: PrezentSettingsTab = .general
    @Published public var currentScheduleFilePath: String = ""
    @Published public var currentScheduleDisplayName: String = "Sunday Morning Service"
    @Published public var lastBackupSummary: String = UserDefaults.standard.string(forKey: "prezent.backup.lastSummary") ?? "" {
        didSet { UserDefaults.standard.set(lastBackupSummary, forKey: "prezent.backup.lastSummary") }
    }
    @Published public var lastBackupPath: String = UserDefaults.standard.string(forKey: "prezent.backup.lastPath") ?? "" {
        didSet { UserDefaults.standard.set(lastBackupPath, forKey: "prezent.backup.lastPath") }
    }
    @Published public var backupIncludeMedia: Bool = false
    @Published public var isBackupInProgress: Bool = false
    @Published public var showConfigureScreens: Bool = false
    @Published public var showEditLooks: Bool = false
    @Published public var showCaptureSettings: Bool = false
    @Published public var showPhoneRemotePopover: Bool = false
    @Published public var showTestPatterns: Bool = false
    @Published public var showQuickSearch: Bool = false
    @Published public var showKeyMappings: Bool = false
    @Published public var showClassicAlerts: Bool = false
    @Published public var activeAlertTab: ClassicAlertTab = .nursery
    @Published public var activeShowControlTab: String = "Macros"
    @Published public var migrationScan: MigrationScanModel?
    @Published public var migrationStatusMessage: String = ""
    @Published public private(set) var migrationScanInProgress: Bool = false
    @Published public private(set) var migrationImportInProgress: Bool = false
    private var pendingMigrationScan: (source: String, path: String)?

    // Console Appearance Mode: Booth Dark, Light Mode, or Low Light (Crowd Dimming)
    @Published public var appearanceMode: PrezentAppearanceMode = {
        let saved = UserDefaults.standard.string(forKey: "prezent.appearance.mode") ?? PrezentAppearanceMode.dark.rawValue
        let mode = PrezentAppearanceMode(rawValue: saved) ?? .dark
        PrezentThemeController.shared.activeMode = mode
        return mode
    }() {
        didSet {
            PrezentThemeController.shared.activeMode = appearanceMode
            UserDefaults.standard.set(appearanceMode.rawValue, forKey: "prezent.appearance.mode")
            NSApp?.appearance = NSAppearance(named: appearanceMode == .light ? .aqua : .darkAqua)
        }
    }

    @Published public var previousNonLowLightMode: PrezentAppearanceMode = {
        let saved = UserDefaults.standard.string(forKey: "prezent.appearance.prevMode") ?? PrezentAppearanceMode.dark.rawValue
        let mode = PrezentAppearanceMode(rawValue: saved) ?? .dark
        return mode == .lowLight ? .dark : mode
    }() {
        didSet {
            UserDefaults.standard.set(previousNonLowLightMode.rawValue, forKey: "prezent.appearance.prevMode")
        }
    }

    @Published public var lowLightDimLevel: Double = {
        let val = UserDefaults.standard.object(forKey: "prezent.appearance.lowLightDim") as? Double ?? 0.45
        return min(max(val, 0.15), 0.78)
    }() {
        didSet {
            let clamped = min(max(lowLightDimLevel, 0.15), 0.78)
            if clamped != lowLightDimLevel { lowLightDimLevel = clamped; return }
            UserDefaults.standard.set(lowLightDimLevel, forKey: "prezent.appearance.lowLightDim")
        }
    }

    @Published public var lowLightWarmFilter: Bool = UserDefaults.standard.object(forKey: "prezent.appearance.lowLightWarm") as? Bool ?? true {
        didSet { UserDefaults.standard.set(lowLightWarmFilter, forKey: "prezent.appearance.lowLightWarm") }
    }

    public var palette: PrezentSurfacePalette { appearanceMode.palette }

    public func setAppearanceMode(_ mode: PrezentAppearanceMode) {
        if mode != .lowLight {
            previousNonLowLightMode = mode
        } else if appearanceMode != .lowLight {
            previousNonLowLightMode = appearanceMode
        }
        PrezentThemeController.shared.activeMode = mode
        appearanceMode = mode
    }

    public func toggleLowLightMode() {
        if appearanceMode == .lowLight {
            setAppearanceMode(previousNonLowLightMode)
        } else {
            setAppearanceMode(.lowLight)
        }
    }

    public func adjustLowLightDim(delta: Double) {
        if appearanceMode != .lowLight {
            setAppearanceMode(.lowLight)
        }
        lowLightDimLevel = min(max(lowLightDimLevel + delta, 0.15), 0.78)
    }

    // Power & Sleep Protection (ON by default — prevents display dimming & system sleep while Prezent is open)
    private let powerManager = PrezentPowerManager()
    @Published public var isSleepPreventionActive: Bool = false
    @Published public var preventSleepWhileOpen: Bool = UserDefaults.standard.object(forKey: "prezent.power.preventSleep") as? Bool ?? true {
        didSet {
            UserDefaults.standard.set(preventSleepWhileOpen, forKey: "prezent.power.preventSleep")
            applySleepPreventionSetting()
        }
    }

    public func applySleepPreventionSetting() {
        powerManager.setPreventSleep(preventSleepWhileOpen)
        isSleepPreventionActive = powerManager.isAssertionActive
    }

    // Slide Transition Timing (0 = Instant Cut, 150-700 ms = Smooth Eased GPU Crossfade)
    @Published public var slideTransitionMs: Int = UserDefaults.standard.object(forKey: "prezent.transition.durationMs") as? Int ?? 220 {
        didSet {
            let clamped = max(0, min(5000, slideTransitionMs))
            if clamped != slideTransitionMs {
                slideTransitionMs = clamped
                return
            }
            UserDefaults.standard.set(clamped, forKey: "prezent.transition.durationMs")
            if let core {
                _ = prezent_set_transition_duration_ms(core, UInt32(clamped))
            }
        }
    }

    // EasyWorship Classic Mode Parity Options (persisted via UserDefaults)
    @Published public var classicViewLayout: ClassicViewLayout = .previewAndLive
    @Published public var advanceScheduleAfterGoLive: Bool = UserDefaults.standard.bool(forKey: "prezent.ew.advanceAfterGoLive") {
        didSet { UserDefaults.standard.set(advanceScheduleAfterGoLive, forKey: "prezent.ew.advanceAfterGoLive") }
    }
    @Published public var showLiveScreenOnStartup: Bool = UserDefaults.standard.bool(forKey: "prezent.ew.liveOnStartup") {
        didSet { UserDefaults.standard.set(showLiveScreenOnStartup, forKey: "prezent.ew.liveOnStartup") }
    }
    @Published public var lockBackgroundDuringTransition: Bool = UserDefaults.standard.object(forKey: "prezent.ew.lockBg") as? Bool ?? true {
        didSet { UserDefaults.standard.set(lockBackgroundDuringTransition, forKey: "prezent.ew.lockBg") }
    }
    @Published public var slideTransition = TransitionChannelConfig(style: "Dissolve", durationSeconds: 0.5)
    @Published public var blackTransition = TransitionChannelConfig(style: "Fade", durationSeconds: 0.5)
    @Published public var clearTransition = TransitionChannelConfig(style: "Dissolve", durationSeconds: 0.4)
    @Published public var logoTransition  = TransitionChannelConfig(style: "Fade", durationSeconds: 0.5)

    // EasyWorship Default Formatting & Auto-Capitalization Rules
    @Published public var normalizeTextSizeAcrossSlides: Bool = UserDefaults.standard.object(forKey: "prezent.ew.normalizeSize") as? Bool ?? true {
        didSet { UserDefaults.standard.set(normalizeTextSizeAcrossSlides, forKey: "prezent.ew.normalizeSize") }
    }
    @Published public var autoCapitalizeFirstWord: Bool = UserDefaults.standard.object(forKey: "prezent.ew.capFirstWord") as? Bool ?? true {
        didSet { UserDefaults.standard.set(autoCapitalizeFirstWord, forKey: "prezent.ew.capFirstWord") }
    }
    @Published public var autoCapitalizeWorshipWords: String = UserDefaults.standard.string(forKey: "prezent.ew.capWords") ?? "God, Lord, Jesus, Christ, Spirit, Father, Savior, He, Him, His, You, Your, King" {
        didSet { UserDefaults.standard.set(autoCapitalizeWorshipWords, forKey: "prezent.ew.capWords") }
    }
    @Published public var showVerseChorusLabelOnScreen: Bool = UserDefaults.standard.bool(forKey: "prezent.ew.showSlideLabel") {
        didSet { UserDefaults.standard.set(showVerseChorusLabelOnScreen, forKey: "prezent.ew.showSlideLabel") }
    }

    // EasyWorship Expanded Scripture Layout Options
    @Published public var bibleAbbreviateBookNames: Bool = UserDefaults.standard.bool(forKey: "prezent.bible.abbrevBooks") {
        didSet { UserDefaults.standard.set(bibleAbbreviateBookNames, forKey: "prezent.bible.abbrevBooks") }
    }
    @Published public var bibleShowCompletePassage: Bool = UserDefaults.standard.bool(forKey: "prezent.bible.completePassage") {
        didSet { UserDefaults.standard.set(bibleShowCompletePassage, forKey: "prezent.bible.completePassage") }
    }
    @Published public var bibleShowReferenceOnly: Bool = UserDefaults.standard.bool(forKey: "prezent.bible.refOnly") {
        didSet { UserDefaults.standard.set(bibleShowReferenceOnly, forKey: "prezent.bible.refOnly") }
    }
    @Published public var bibleMinFontSize: Int = UserDefaults.standard.object(forKey: "prezent.bible.minFont") as? Int ?? 36 {
        didSet { UserDefaults.standard.set(bibleMinFontSize, forKey: "prezent.bible.minFont") }
    }

    // EasyWorship Alerts & Service Intervals State
    @Published public var nurseryAlertCode: String = "104"
    @Published public var nurseryAlertAutoRemoveSeconds: Int = 45
    @Published public var nurseryAlertPosition: String = "Top Right"
    @Published public var messageAlertText: String = "Coffee & Fellowship in the Lobby after Service"
    @Published public var messageAlertScrollSpeed: Double = 0.5
    @Published public var messageAlertPosition: String = "Bottom Banner"
    @Published public var foldbackAlertText: String = "5 minutes remaining in sermon"
    @Published public var foldbackClockFormat: String = "hh:mm am/pm"
    @Published public var serviceIntervals: [ServiceIntervalModel] = ServiceIntervalModel.defaults
    @Published public var liveJumpFeedback: String = ""

    // Phase A (ABI v13): Visual Theme Designer, Legal Copyright Overlay, Song Arrangements & Quick Inline Edit
    @Published public var themeConfigs: [ThemeConfigModel] = []
    @Published public var availableFonts: [String] = ["System Sans"]
    @Published public var selectedItemThemeId: String = ""
    @Published public var copyrightConfig: CopyrightConfigModel = CopyrightConfigModel()
    @Published public var selectedItemArrangements: [SongArrangementModel] = []
    @Published public var selectedItemMasterGroups: [MasterSectionGroup] = []
    @Published public var activeArrangementId: String = ""
    @Published public var showThemeDesigner: Bool = false
    @Published public var quickEditSlide: SlideModel? = nil
    private var syncingCopyrightFromCore: Bool = false

    // Phase B (ABI v14): True Multi-Output Screens (Physical HDMI + Stage HDMI + NDI Alpha) & Foreground Media Transport
    public struct ActiveScreenOutputModel: Identifiable, Equatable {
        public let screenId: String
        public let role: String
        public let displayIndex: Int
        public let displayID: UInt32
        public let width: Int
        public let height: Int
        public let isOpen: Bool
        public let displayConnected: Bool
        public let isOnPrimary: Bool
        public let displayName: String
        public var id: String { screenId }
    }

    public struct MediaTransportModel: Equatable {
        public var hasMedia: Bool = false
        public var isVideo: Bool = false
        public var isPlaying: Bool = false
        public var isForeground: Bool = false
        public var isLooping: Bool = true
        public var isMuted: Bool = true
        public var endAction: Int = 1   // 0 = Clear, 1 = Hold Last Frame, 2 = Next Slide
        public var positionSec: Double = 0.0
        public var durationSec: Double = 0.0
        public var trimInSec: Double = 0.0
        public var trimOutSec: Double = 0.0
        public var volume: Float = 1.0
        public var mediaPath: String = ""
    }

    public struct LogicalOutputDefinition: Identifiable, Equatable {
        public let id: String
        public let name: String
        public let role: String
        public let subtitle: String
        public let icon: String
    }

    public static let logicalOutputDefinitions: [LogicalOutputDefinition] = [
        LogicalOutputDefinition(id: "screen_main", name: "Main Sanctuary", role: "audience", subtitle: "Full Lyrics & Media", icon: "tv"),
        LogicalOutputDefinition(id: "screen_stage", name: "Native Stage Display", role: "stage", subtitle: "HDMI Confidence Monitor", icon: "rectangle.split.2x1"),
        LogicalOutputDefinition(id: "screen_livestream", name: "Livestream Lower-Third", role: "livestream", subtitle: "Transparent / Keyed", icon: "dot.radiowaves.left.and.right"),
        LogicalOutputDefinition(id: "screen_lobby", name: "Lobby Announcements", role: "lobby", subtitle: "Announcements & Signage", icon: "megaphone"),
    ]

    @Published public var activeScreenOutputs: [ActiveScreenOutputModel] = []
    @Published public var screenDisplayAssignments: [String: Int] = [:]
    @Published public var ndiSourceScreenId: String = "screen_livestream"
    @Published public private(set) var mediaTransport = MediaTransportModel()
    @Published public private(set) var liveAutoAdvanceSeconds: Int = 0

    // Phase C (ABI v15): Multi-Bus Audio & Worship Pads, Live PCO OAuth + Keychain & Automated Service Intervals
    @Published public var worshipPad = WorshipPadModel()
    @Published public var coreAudioDelayMs: Int = 0
    @Published public var coreAudioNdiEmbed: Bool = false
    @Published public var coreServiceIntervals: [CoreServiceIntervalModel] = []
    @Published public var pcoConnected: Bool = false
    @Published public var pcoConnecting: Bool = false
    @Published public var pcoServiceTypes: [PcoServiceTypeModel] = []
    @Published public var pcoSelectedServiceTypeId: String = ""
    @Published public var pcoUpcomingPlans: [PcoPlanSummaryModel] = []
    private var pcoOAuthTask: Task<Void, Never>?

    // Phase D (ABI v16): Bilingual, Watch Folders, Undo/Redo, Stage Layout Editor, Transitions, LAN Sync, Captions, Booth Lock & Pre-Flight
    @Published public var transitionKind: TransitionKindOption = .dissolve
    @Published public var liveSecondaryText: String = ""
    @Published public var watchFolders: [WatchFolderModel] = []
    @Published public var mediaAssets: [MediaAssetModel] = []
    @Published public var mediaAssetTagFilter: String = ""
    @Published public var mediaAssetSearchQuery: String = ""
    @Published public var canUndo: Bool = false
    @Published public var canRedo: Bool = false
    @Published public var undoLabel: String = ""
    @Published public var redoLabel: String = ""
    @Published public var stageLayout = StageLayoutConfigModel()
    @Published public var syncConfig = SyncConfigModel()
    @Published public var isSyncingNow: Bool = false
    @Published public var isBoothLocked: Bool = false
    @Published public var boothLockHasPin: Bool = false
    @Published public var preflightChecks: [PreflightCheckModel] = []
    @Published public var showPreflightCheck: Bool = false
    @Published public var showStageLayoutEditor: Bool = false
    @Published public var showWatchFoldersSheet: Bool = false
    @Published public var showBoothLockSheet: Bool = false
    @Published public var showLiveCaptionsSheet: Bool = false
    public let liveCaptionsEngine = LiveCaptionsEngine()
    private var lanSyncTask: Task<Void, Never>?
    private var watchFolderSources: [DispatchSourceFileSystemObject] = []
    private var watchFolderFds: [Int32] = []
    private var lastSyncDeltaIso: String = ""

    // ProPresenter Documentation Parity Settings (persisted locally via UserDefaults)
    @Published public var showHouseOfWorshipIntegrations: Bool = UserDefaults.standard.object(forKey: "prezent.general.how") as? Bool ?? true {
        didSet { UserDefaults.standard.set(showHouseOfWorshipIntegrations, forKey: "prezent.general.how") }
    }
    @Published public var enableCopyrightDisplay: Bool = UserDefaults.standard.object(forKey: "prezent.general.copyright") as? Bool ?? true {
        didSet {
            UserDefaults.standard.set(enableCopyrightDisplay, forKey: "prezent.general.copyright")
            if !syncingCopyrightFromCore { syncLegacyCopyrightPrefsToCore() }
        }
    }
    @Published public var ccliLicenseNumber: String = UserDefaults.standard.string(forKey: "prezent.general.ccliLicense") ?? "" {
        didSet {
            UserDefaults.standard.set(ccliLicenseNumber, forKey: "prezent.general.ccliLicense")
            if !syncingCopyrightFromCore { syncLegacyCopyrightPrefsToCore() }
        }
    }
    @Published public var copyrightSlideTarget: String = UserDefaults.standard.string(forKey: "prezent.general.copyrightTarget") ?? "first" {
        didSet {
            UserDefaults.standard.set(copyrightSlideTarget, forKey: "prezent.general.copyrightTarget")
            if !syncingCopyrightFromCore { syncLegacyCopyrightPrefsToCore() }
        }
    }
    @Published public var supportFilesScope: String = UserDefaults.standard.string(forKey: "prezent.general.supportScope") ?? "this_user" {
        didSet { UserDefaults.standard.set(supportFilesScope, forKey: "prezent.general.supportScope") }
    }

    // Import & Media Management Presets (Settings > Import & Settings > Media)
    @Published public var bgScalingMode: String = UserDefaults.standard.string(forKey: "prezent.import.bgScale") ?? "fill" {
        didSet { UserDefaults.standard.set(bgScalingMode, forKey: "prezent.import.bgScale") }
    }
    @Published public var fgScalingMode: String = UserDefaults.standard.string(forKey: "prezent.import.fgScale") ?? "fit" {
        didSet { UserDefaults.standard.set(fgScalingMode, forKey: "prezent.import.fgScale") }
    }
    @Published public var defaultImageLayer: String = UserDefaults.standard.string(forKey: "prezent.import.imgLayer") ?? "background" {
        didSet { UserDefaults.standard.set(defaultImageLayer, forKey: "prezent.import.imgLayer") }
    }
    @Published public var defaultVideoPlayback: String = UserDefaults.standard.string(forKey: "prezent.import.vidPlay") ?? "loop" {
        didSet { UserDefaults.standard.set(defaultVideoPlayback, forKey: "prezent.import.vidPlay") }
    }
    @Published public var defaultAudioPlayback: String = UserDefaults.standard.string(forKey: "prezent.import.audPlay") ?? "stop" {
        didSet { UserDefaults.standard.set(defaultAudioPlayback, forKey: "prezent.import.audPlay") }
    }
    @Published public var manageMediaAutomatically: Bool = UserDefaults.standard.object(forKey: "prezent.media.autoManage") as? Bool ?? true {
        didSet { UserDefaults.standard.set(manageMediaAutomatically, forKey: "prezent.media.autoManage") }
    }
    @Published public var mediaSearchPaths: [String] = UserDefaults.standard.stringArray(forKey: "prezent.media.searchPaths") ?? [] {
        didSet { UserDefaults.standard.set(mediaSearchPaths, forKey: "prezent.media.searchPaths") }
    }

    // Audio & Inputs Settings (Settings > Audio & Settings > Inputs)
    @Published public var audioChannelCount: Int = OperatorSafety.clampedAudioChannelCount(UserDefaults.standard.object(forKey: "prezent.audio.channels") as? Int) {
        didSet { UserDefaults.standard.set(audioChannelCount, forKey: "prezent.audio.channels") }
    }
    @Published public var audioMainOutputDelayMs: Int = UserDefaults.standard.integer(forKey: "prezent.audio.mainDelayMs") {
        didSet { UserDefaults.standard.set(audioMainOutputDelayMs, forKey: "prezent.audio.mainDelayMs") }
    }
    @Published public var audioSdiNdiEnabled: Bool = UserDefaults.standard.bool(forKey: "prezent.audio.sdiNdi") {
        didSet { UserDefaults.standard.set(audioSdiNdiEnabled, forKey: "prezent.audio.sdiNdi") }
    }
    @Published public var audioInspectorListenOnMain: Bool = UserDefaults.standard.object(forKey: "prezent.audio.inspectMain") as? Bool ?? true {
        didSet { UserDefaults.standard.set(audioInspectorListenOnMain, forKey: "prezent.audio.inspectMain") }
    }
    @Published public var audioRoutingMatrix: [String: Bool] = ["1_1": true, "2_2": true, "3_3": true, "4_4": true]
    @Published public var audioInputMode: String = UserDefaults.standard.string(forKey: "prezent.inputs.audioMode") ?? "auto_off" {
        didSet { UserDefaults.standard.set(audioInputMode, forKey: "prezent.inputs.audioMode") }
    }
    @Published public var audioInputDelayMs: Int = UserDefaults.standard.integer(forKey: "prezent.inputs.audioDelayMs") {
        didSet { UserDefaults.standard.set(audioInputDelayMs, forKey: "prezent.inputs.audioDelayMs") }
    }

    // Screens, Looks, Capture & Test Patterns (Screens Menu)
    @Published public var isStageOutputEnabled: Bool = false
    @Published public var slideDestinationStageOnly: Bool = false {
        didSet {
            guard !syncingStageOnlyFromCore else { return }
            setStageOnlyMode(slideDestinationStageOnly)
        }
    }
    private var syncingStageOnlyFromCore: Bool = false
    @Published public var alphaKeyMode: String = UserDefaults.standard.string(forKey: "prezent.screens.alphaKey") ?? "premultiplied" {
        didSet { UserDefaults.standard.set(alphaKeyMode, forKey: "prezent.screens.alphaKey") }
    }
    @Published public var screenTopology: [String: String] = ["screen_main": "Single", "screen_stream": "Single", "screen_lobby": "Single"]
    @Published public var lookLayerMatrix: [String: UInt32] = [
        "look_worship_screen_main": 0xEF,
        "look_worship_screen_stream": 0xE8,
        "look_worship_screen_lobby": 0x10,
        "look_sermon_screen_main": 0xEF,
        "look_sermon_screen_stream": 0xEF,
        "look_sermon_screen_lobby": 0x10
    ]
    @Published public var lookTransitionSeconds: Double = 0.4
    @Published public var activeTestPattern: String = "Color Bars"

    @Published public var captureSourceScreenId: String = "screen_main"
    @Published public var captureDestination: String = "disk"
    @Published public var captureCodec: String = "h264"
    @Published public var captureResolution: String = "1920x1080"
    @Published public var captureFrameRate: Int = 30
    @Published public var captureBitrateKbps: Int = 6000
    @Published public var captureSaveLocalCopy: Bool = true
    @Published public var captureRtmpUrl: String = UserDefaults.standard.string(forKey: "prezent.capture.rtmpUrl") ?? "rtmp://a.rtmp.youtube.com/live2" {
        didSet { UserDefaults.standard.set(captureRtmpUrl, forKey: "prezent.capture.rtmpUrl") }
    }
    @Published public var captureRtmpKey: String = ""

    // Show Canvas View Options, Group Labels & Bible Options
    @Published public var slideViewMode: SlideViewMode = .grid
    @Published public var slidesByGroup: Bool = false
    @Published public var continuousPlaylist: Bool = false
    @Published public var groupLabels: [GroupLabelModel] = GroupLabelModel.defaults
    @Published public var keyMappings: [KeyMappingEntry] = KeyMappingEntry.proPresenterDefaults

    @Published public var bibleShowVerseNumbers: Bool = UserDefaults.standard.object(forKey: "prezent.bible.showNumbers") as? Bool ?? true {
        didSet { UserDefaults.standard.set(bibleShowVerseNumbers, forKey: "prezent.bible.showNumbers") }
    }
    @Published public var bibleBreakOnNewVerse: Bool = UserDefaults.standard.bool(forKey: "prezent.bible.breakVerse") {
        didSet { UserDefaults.standard.set(bibleBreakOnNewVerse, forKey: "prezent.bible.breakVerse") }
    }
    @Published public var bibleReferenceMode: String = UserDefaults.standard.string(forKey: "prezent.bible.refMode") ?? "each" {
        didSet { UserDefaults.standard.set(bibleReferenceMode, forKey: "prezent.bible.refMode") }
    }
    @Published public var bibleParallelTranslation: String = UserDefaults.standard.string(forKey: "prezent.bible.parallel") ?? "" {
        didSet { UserDefaults.standard.set(bibleParallelTranslation, forKey: "prezent.bible.parallel") }
    }

    // Network, Devices (OSC/DMX/MIDI/RossTalk) & Integrations (PCO)
    @Published public var networkLinkEnabled: Bool = false
    @Published public var networkLinkGroup: String = "Sanctuary Main"
    @Published public var oscTargetHost: String = "127.0.0.1"
    @Published public var oscTargetPort: Int = 8000
    @Published public var dmxTargetHost: String = "127.0.0.1"
    @Published public var dmxUniverse: Int = 0
    @Published public var pcoClientId: String = UserDefaults.standard.string(forKey: "prezent.pco.clientId") ?? "" {
        didSet { UserDefaults.standard.set(pcoClientId, forKey: "prezent.pco.clientId") }
    }
    @Published public var pcoStatusMessage: String = ""

    // Web URL Lyric Importer & Interactive Lyric Editor state
    @Published public var editorUrlInput: String = ""
    @Published public var editorTitle: String = ""
    @Published public var editorAuthor: String = ""
    @Published public var editorCcliNumber: String = ""
    @Published public var editorCopyright: String = ""
    @Published public var editorSourceOrigin: String = "web_editor"
    @Published public var editorLyrics: String = ""
    @Published public var editorMaxLinesPerSlide: Int = 4
    @Published public var editorStatusMessage: String = ""
    @Published public var editorBlockedByCaptcha: Bool = false
    @Published public var editorFetchingUrl: Bool = false

    // SongSelect Drop-In & Online Lyrics state
    @Published public var onlineSongHits: [OnlineSongHitModel] = []
    @Published public var onlineSearchLoading: Bool = false
    @Published public var detectedClipboardSong: SmartPastePreviewModel?
    @Published public var detectedClipboardRaw: String = ""
    private var lastClipboardChangeCount: Int = -1

    // Phase 2 Show Control state
    @Published public var screens: [ScreenModel] = []
    @Published public var activePreviewScreenId: String = "screen_main"
    @Published public var looks: [LookModel] = []
    @Published public var timers: [TimerModel] = []
    @Published public var props: [PropModel] = []
    @Published public var isMaskEnabled: Bool = false
    @Published public var stageServerRunning: Bool = false
    @Published public var stageServerPort: UInt16 = 0
    @Published public private(set) var stageServerBusy: Bool = false
    @Published public private(set) var stageServerHost: String = ""
    @Published public private(set) var remoteAccessToken: String = ""
    @Published public private(set) var firewallDiagnosis: MacFirewallDiagnosis = .unchecked
    @Published public private(set) var isCheckingFirewall: Bool = false
    @Published public private(set) var isFixingFirewall: Bool = false

    // Phase 3 Macros, Multi-Channel Audio & Broadcast I/O state
    @Published public var macros: [MacroModel] = []
    @Published public var audioBuses: [AudioBusModel] = []
    @Published public var audioTracks: [AudioTrackModel] = []
    @Published public var broadcastStatus: BroadcastStatusModel = BroadcastStatusModel(
        ndiRuntimeAvailable: false,
        ndiSenderActive: false,
        deckLinkRuntimeAvailable: false,
        liveVideoInputEnabled: false,
        ndiSourceName: "Prezent Output",
        activeAudioTrackPath: "",
        activeAudioBusId: "",
        activeAudioChannelStart: 1
    )
    @Published public var ccliEntries: [CcliUsageModel] = []
    @Published public var loadedPlugins: [PluginSummaryModel] = []
    @Published public var blendLeft: Double = 0.0
    @Published public var blendRight: Double = 0.0
    @Published public var screenWarp: ScreenWarpModel = .identity
    @Published public private(set) var screenWarpRevision: Int = 0
    @Published public var productionStatus: ProductionStatusModel = ProductionStatusModel(
        isRecording: false,
        isStreamingRtmp: false,
        liveCaptionsEnabled: false,
        localeIsRtl: false,
        recordedFrames: 0,
        loadedPluginsCount: 0,
        activeLocale: "en",
        activeCaptionText: ""
    )
    private final class DisplayLinkTarget: NSObject {
        weak var store: EngineStore?

        @objc func handleDisplayLinkTick(_ link: CADisplayLink) {
            MainActor.assumeIsolated {
                store?.onContinuousRenderTick()
            }
        }
    }

    @Published public var isMediaBusy: Bool = false
    private var activeMediaJobs: Int = 0
    @Published public var activeMediaFileSizeText: String = ""
    private let mediaStatQueue = DispatchQueue(label: "io.prezent.media-stat", qos: .utility)
    private var mediaStatGeneration: UInt64 = 0
    private var uiTickCounter: Int = 0

    public var isLibraryOpen: Bool { core != nil && libraryOpenFailure == nil }

    private func beginMediaJob() {
        activeMediaJobs += 1
        isMediaBusy = activeMediaJobs > 0
    }

    private func endMediaJob() {
        activeMediaJobs = max(0, activeMediaJobs - 1)
        isMediaBusy = activeMediaJobs > 0
    }
    private var caDisplayLink: CADisplayLink?
    private let displayLinkTarget = DisplayLinkTarget()
    private var housekeepingTimer: Timer?
    /// 30 Hz watcher: presents when the core changed off the UI thread and recovers a stalled display link.
    private var stateWatchTimer: Timer?
    private var lastPresentedStateRevision: UInt64 = 0
    private weak var displayLinkView: NSView?
    private var displayLinkIsViewBound = false
    private var lastRenderTickAt: CFTimeInterval = 0
    private var isContinuousLoopRunning = false
    private var pendingPreviewLayer: (layer: CAMetalLayer, size: CGSize)?
    private var lastMidiLogSeq: UInt64 = 0
    @Published public var coldInitMs: Double = 0.0

    // High-Refresh Video Engine, ProPresenter MIDI & Blackmagic Design DeckLink/ATEM State
    @Published public var videoConfig = VideoPlaybackConfigModel()
    @Published public var playbackTelemetry = PlaybackTelemetryModel()
    @Published public var midiDevices: [MidiDeviceModel] = []
    @Published public var midiConfig = MidiConfigModel()
    @Published public var midiMappings: [MidiMappingModel] = []
    @Published public var midiLog: [MidiLogModel] = []
    @Published public var armedMidiLearnAction: String = ""
    @Published public var deckLinkDevices: [DeckLinkDeviceModel] = []
    @Published public var deckLinkConfig = DeckLinkConfigModel()
    @Published public var atemConfig = AtemConfigModel()

    public init(dbPathOverride: String? = nil) {
        let t0 = CFAbsoluteTimeGetCurrent()
        // The old "Remote Control Password" was stored but never checked by anything; the remote
        // is protected by the access code. Do not leave a password lying in the preferences.
        UserDefaults.standard.removeObject(forKey: "prezent.net.password")
        usesDefaultLibrary = (dbPathOverride == nil)
        if let dbPathOverride {
            libraryPath = dbPathOverride
        } else {
            let location = Self.defaultLibraryLocation()
            libraryPath = location.path
            if let problem = location.problem {
                // Never fall back to a throw-away database on our own: the operator decides.
                libraryOpenFailure = LibraryOpenFailureModel(path: location.path, reason: problem, canQuarantine: false)
                return
            }
        }
        refreshConnectedDisplays()
        installDisplayParametersObserver()
        openLibrary(temporary: false, startedAt: t0)
    }

    private static func defaultLibraryLocation() -> (path: String, problem: String?) {
        guard let appSupport = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first else {
            return ("", "The Application Support folder could not be located.")
        }
        let dbDir = appSupport.appendingPathComponent("Prezent", isDirectory: true)
        let dbPath = dbDir.appendingPathComponent("prezent.sqlite3").path
        do {
            try FileManager.default.createDirectory(at: dbDir, withIntermediateDirectories: true)
        } catch {
            return (dbPath, "The library folder “\(dbDir.path)” could not be created: \(error.localizedDescription)")
        }
        return (dbPath, nil)
    }

    /// Opens the library, or records why it could not be opened so the main window can ask the
    /// operator what to do (LibraryOpenFailureView). A failed open leaves `core` nil on purpose.
    private func openLibrary(temporary: Bool, startedAt t0: CFAbsoluteTime? = nil) {
        guard core == nil else { return }
        guard let created = prezent_engine_create(temporary ? ":memory:" : libraryPath) else {
            // Code and reason are thread-local in the core: read both right here, on the thread
            // that called create, before anything else can call into the core.
            let code = prezent_get_last_create_error_code()
            var buf = [CChar](repeating: 0, count: 1024)
            _ = prezent_get_last_create_error(&buf, buf.count)
            let reason = OperatorSafety.libraryFailureReason(coreReason: String(cString: buf))
            if temporary {
                // Keep the real library's guidance; an in-memory session has nothing to move aside.
                libraryOpenFailure = LibraryOpenFailureModel(
                    path: libraryPath,
                    reason: "A temporary session could not be started either: \(reason)",
                    guidance: libraryOpenFailure?.guidance ?? "",
                    canQuarantine: false
                )
                return
            }
            let recovery = OperatorSafety.libraryRecovery(
                kind: LibraryOpenFailureKind(code: code),
                libraryFileExists: !libraryPath.isEmpty && FileManager.default.fileExists(atPath: libraryPath),
                otherInstanceRunning: Self.anotherCopyIsRunning()
            )
            libraryOpenFailure = LibraryOpenFailureModel(
                path: libraryPath,
                reason: reason,
                guidance: recovery.guidance,
                canQuarantine: recovery.canQuarantine,
                quarantineWarning: recovery.quarantineWarning
            )
            return
        }
        core = created
        isTemporarySession = temporary || libraryPath == ":memory:"
        libraryProblemForBanner = temporary ? (libraryOpenFailure?.reason ?? "") : ""
        libraryOpenFailure = nil
        // Starter content stays out of a session the operator chose as "temporary": sample songs
        // are too easy to mistake for the real library. The banner offers to load them.
        finishEngineStartup(startedAt: t0, seedStarterContent: !temporary)
    }

    private static func anotherCopyIsRunning() -> Bool {
        guard let bundleId = Bundle.main.bundleIdentifier else { return false }
        let me = ProcessInfo.processInfo.processIdentifier
        return NSRunningApplication.runningApplications(withBundleIdentifier: bundleId)
            .contains { $0.processIdentifier != me }
    }

    /// Startup choice (b): keep the unusable file as "<name>.corrupt-<timestamp>" and create a fresh library.
    public func quarantineLibraryAndStartNew() {
        guard core == nil, let failure = libraryOpenFailure, failure.canQuarantine else { return }
        if !failure.quarantineWarning.isEmpty {
            // The file may be intact (I/O or internal error): make the operator say so explicitly.
            let alert = NSAlert()
            alert.alertStyle = .warning
            alert.messageText = "Move your library aside and start with an empty one?"
            alert.informativeText = failure.quarantineWarning
            alert.addButton(withTitle: "Cancel")
            alert.addButton(withTitle: "Move Aside and Start New")
            guard alert.runModal() == .alertSecondButtonReturn else { return }
            // The window stayed live under the alert: the choice may have been made already.
            guard core == nil, libraryOpenFailure == failure else { return }
        }
        var buf = [CChar](repeating: 0, count: 2048)
        let rc = prezent_quarantine_database(libraryPath, &buf, buf.count)
        guard rc == PREZENT_OK else {
            libraryOpenFailure = LibraryOpenFailureModel(
                path: failure.path,
                reason: "The library could not be moved aside (error \(rc.rawValue)). Original problem: \(failure.reason)",
                guidance: failure.guidance,
                canQuarantine: false
            )
            return
        }
        let movedTo = String(cString: buf)
        let keptAt = movedTo.isEmpty ? "the same folder (renamed .corrupt-…)" : movedTo
        openLibrary(temporary: false)
        if core != nil {
            operatorNotice = "Started a new, empty library. Your previous library was kept at \(keptAt)."
        } else if let again = libraryOpenFailure {
            // The move worked but a new library still could not be created: say where the old one went.
            libraryOpenFailure = LibraryOpenFailureModel(
                path: again.path,
                reason: "Your previous library was moved to \(keptAt), but a new library could not be created: \(again.reason)",
                guidance: again.guidance,
                canQuarantine: false
            )
        }
    }

    /// Startup choice (c): work in memory. The red banner stays up for the whole session.
    public func continueWithTemporarySession() {
        guard core == nil, libraryOpenFailure != nil else { return }
        openLibrary(temporary: true)
    }

    private func finishEngineStartup(startedAt t0: CFAbsoluteTime?, seedStarterContent: Bool) {
        guard let core else { return }
        var isNewLibrary = false
        if seedStarterContent && isTemporarySession {
            // An in-memory library: the built-in sample service, so there is something to show.
            sampleContentLoaded = prezent_seed_demo_data(core) == PREZENT_OK
        } else if seedStarterContent {
            // A library opened for the first time gets the starter content (macros, sample Bible verses),
            // an empty schedule and the public-domain hymnal; a no-op on every later launch.
            var hymnsAdded: Int32 = 0
            if prezent_seed_new_library(core, &hymnsAdded) == PREZENT_OK {
                isNewLibrary = hymnsAdded > 0
            } else {
                operatorNotice = "The built-in starter content (hymnal, sample Bible verses, macros) could not be written to the library. Check the red banner for a saving problem."
            }
        }
        canLoadSampleContent = isTemporarySession && !sampleContentLoaded
        hasDeterministicText = prezent_has_deterministic_text_engine(core)

        // Critical-path fast paint (< 5 ms): only load what Frame 1 needs to render immediately!
        workspaceMode = prezent_get_workspace_mode(core) == PREZENT_WORKSPACE_CLASSIC ? .classic : .studio
        refreshSchedule()
        syncSnapshot()
        if selectedItemId.isEmpty, let first = scheduleItems.first {
            selectScheduleItem(first.itemId)
        }
        refreshPersistenceStatus()
        // Not in a temporary session: the wizard's migration import would go into a library
        // that is thrown away at quit.
        // A new library (first launch, or the old library was removed) always starts with onboarding.
        if usesDefaultLibrary && (!hasCompletedOnboarding || isNewLibrary) && !isTemporarySession {
            showOnboarding = true
        }
        if let t0 {
            coldInitMs = (CFAbsoluteTimeGetCurrent() - t0) * 1000.0
        }

        // Defer Metal GPU pipeline, MIDI/Blackmagic probing, Library & Bible hydration right after first frame paints!
        let openLiveOnStartup = (usesDefaultLibrary && showLiveScreenOnStartup)
        DispatchQueue.main.async { [weak self] in
            self?.completeDeferredStartup(openLiveOnStartup: openLiveOnStartup)
        }
    }

    /// Startup choice (c), later: the operator explicitly asks for the built-in sample content.
    public func loadSampleContentIntoTemporarySession() {
        guard let core, isTemporarySession, !sampleContentLoaded else { return }
        guard prezent_seed_demo_data(core) == PREZENT_OK else {
            operatorNotice = "The sample content could not be loaded into this temporary session."
            return
        }
        sampleContentLoaded = true
        canLoadSampleContent = false
        // Every cached list was read from the empty session: read them all again.
        refreshAll()
        refreshMidi()
        lookupScripture()
        refreshPersistenceStatus()
        presentGPUFrame()
    }

    private func completeDeferredStartup(openLiveOnStartup: Bool) {
        guard let core, !didShutDown else { return }
        if openLiveOnStartup { audienceOutputWanted = true }
        let rendererStarted = startRenderer()
        refreshLibrary()
        refreshBibleTranslations()
        refreshPhase2Controls()
        refreshPhase3Controls()
        refreshPhase5Production()
        refreshScreenWarp(for: activePreviewScreenId)
        lookupScripture()
        refreshMidi()
        refreshBlackmagic()
        _ = prezent_set_transition_duration_ms(core, UInt32(max(0, min(5000, slideTransitionMs))))
        startHousekeepingLoop()
        startStateWatchLoop()
        applySleepPreventionSetting()
        if rendererStarted {
            presentGPUFrame()
            openAudienceOutputIfWanted()
        } else {
            scheduleRendererRetry()
        }
    }

    /// Creates the renderer and everything that hangs off it. Main thread only, like every other
    /// renderer call. Returns false when the GPU pipeline could not be created (yet).
    private func startRenderer() -> Bool {
        guard let core, !didShutDown else { return false }
        if renderer == nil {
            guard let created = prezent_render_create(core) else { return false }
            renderer = created
            lastRendererNoticeSerial = 0
        }
        guard let renderer else { return false }
        if let cstr = prezent_render_backend_name(renderer) {
            backendName = String(cString: cstr)
        }
        rendererCapabilities = prezent_render_get_capabilities(renderer)
        if let pending = pendingPreviewLayer {
            pendingPreviewLayer = nil
            attachMetalLayer(pending.layer, size: pending.size)
        }
        refreshGpuInfo()
        refreshVideoTelemetry()
        return true
    }

    /// Without a renderer there is no preview and no audience output at all. A failed create at
    /// launch (GPU busy, display reconfiguring, transient driver failure) used to leave the app
    /// like that for good; keep trying, and say so until it works.
    private func scheduleRendererRetry() {
        guard rendererRetryTask == nil, renderer == nil, !didShutDown else { return }
        rendererWarning = "GRAPHICS ENGINE DID NOT START — there is no preview and no audience output. Prezent keeps retrying automatically; if this does not clear, quit and reopen Prezent."
        rendererRetryTask = Task { @MainActor [weak self] in
            var attempt = 0
            while !Task.isCancelled {
                let delay = OperatorSafety.rendererRetryDelaySeconds(attempt: attempt)
                try? await Task.sleep(nanoseconds: UInt64(delay * 1_000_000_000))
                // `self` is only held for one attempt, never across the sleep.
                guard !Task.isCancelled, let self, !self.didShutDown, self.core != nil else { return }
                attempt += 1
                guard self.startRenderer() else { continue }
                self.rendererRetryTask = nil
                self.rendererWarning = ""
                self.operatorNotice = "The graphics engine has started — preview and audience output are available again."
                self.presentGPUFrame()
                self.openAudienceOutputIfWanted()
                return
            }
        }
    }

    private func openAudienceOutputIfWanted() {
        guard audienceOutputWanted else { return }
        audienceOutputWanted = false
        // Unattended: same rules as the startup open (never covers the operator's own display).
        openAudienceOutput(atStartup: true)
    }

    /// Quitting does not run deinit, so this is the only place the recording is finalised and the
    /// engines are torn down in order. Called from applicationWillTerminate; safe to call twice.
    public func shutDownForTermination() {
        guard !didShutDown else { return }
        didShutDown = true   // from here on no new detached core job is started (runCoreJob)
        lanSyncTask?.cancel()
        lanSyncTask = nil
        pcoOAuthTask?.cancel()
        pcoOAuthTask = nil
        liveCaptionsEngine.stop()
        stopWatchFolderMonitors()
        rendererRetryTask?.cancel()
        rendererRetryTask = nil
        dismissIdentifyPanels(animated: false)
        if let obs = screenParamsObserver {
            NotificationCenter.default.removeObserver(obs)
            screenParamsObserver = nil
        }
        // A detached import / export still inside the core would be a use-after-free if the engine
        // were destroyed under it. Give it a bounded chance to finish first; the output keeps
        // presenting meanwhile because the timers and display link are still alive.
        let jobsFinished = waitForBackgroundCoreJobs(timeout: Self.shutdownJobGraceSeconds)
        caDisplayLink?.invalidate()
        caDisplayLink = nil
        housekeepingTimer?.invalidate()
        housekeepingTimer = nil
        stateWatchTimer?.invalidate()
        stateWatchTimer = nil
        frameTimer?.invalidate()
        frameTimer = nil
        isContinuousLoopRunning = false
        if let core {
            _ = prezent_stop_program_recording(core)
        }
        if let renderer {
            // The recorder notices the stop on the next presented frame.
            _ = prezent_render_present_frame(renderer)
            self.renderer = nil
            prezent_render_destroy(renderer)   // finalises the movie file; needs the core alive
        }
        // The job outlived the grace period: the recording is finalised and the renderer gone,
        // but the engine is left to process exit rather than destroyed under the job.
        if let core, jobsFinished, coreJobs.isIdle {
            self.core = nil
            prezent_engine_destroy(core)
        }
    }

    /// True while a detached import / export / network-server call is inside the core.
    public var hasBackgroundCoreJobs: Bool { !coreJobs.isIdle }

    /// Bounded wait for detached core jobs. The run loop is pumped (timers, display link and the
    /// jobs' own completion code keep running, so the output stays live and the "Finishing import…"
    /// panel draws) but no user events are dispatched, so nothing new can be started meanwhile.
    private func waitForBackgroundCoreJobs(timeout: TimeInterval) -> Bool {
        let deadline = Date().addingTimeInterval(timeout)
        while !coreJobs.isIdle {
            if Date() >= deadline { return false }
            if !RunLoop.current.run(mode: .default, before: Date().addingTimeInterval(0.05)) {
                Thread.sleep(forTimeInterval: 0.02)   // no sources in this mode: do not spin
            }
        }
        return true
    }

    /// Something the audience sees or hears is running (output open, recording or streaming); the updater
    /// neither checks in the background nor pops up while this is true.
    public var isShowInProgress: Bool {
        isAudienceOutputOpen || productionStatus.isRecording || productionStatus.isStreamingRtmp
    }

    /// Non-nil when quitting would interrupt something live; asked from applicationShouldTerminate.
    public func terminationWarning() -> String? {
        refreshAudienceOutputStatus()
        refreshPhase5Production()
        return OperatorSafety.terminationWarning(
            outputOpen: isAudienceOutputOpen,
            recording: productionStatus.isRecording,
            streaming: productionStatus.isStreamingRtmp,
            backgroundJobRunning: hasBackgroundCoreJobs
        )
    }

    deinit {
        if let obs = screenParamsObserver {
            NotificationCenter.default.removeObserver(obs)
        }
        lanSyncTask?.cancel()
        pcoOAuthTask?.cancel()
        for src in watchFolderSources { src.cancel() }
        identifyDismissTask?.cancel()
        rendererRetryTask?.cancel()
        caDisplayLink?.invalidate()
        housekeepingTimer?.invalidate()
        stateWatchTimer?.invalidate()
        frameTimer?.invalidate()
        if let renderer { prezent_render_destroy(renderer) }
        // Jobs only hold the store weakly, so one may still be inside the core: leak it then.
        if let core, coreJobs.isIdle { prezent_engine_destroy(core) }
    }

    private func startHousekeepingLoop() {
        housekeepingTimer?.invalidate()
        // Lean 3 Hz background housekeeping for timers & live MIDI monitor (~0.1% CPU at idle).
        // Common modes: the "not saving" / "projector lost" banners must keep updating while a
        // menu, an open panel or an alert is up.
        let timer = Timer(timeInterval: 0.33, repeats: true) { [weak self] _ in
            Task { @MainActor [weak self] in
                guard let self else { return }
                if self.timers.contains(where: { $0.isRunning }) || self.uiTickCounter % 3 == 0 {
                    self.refreshTimers()
                }
                self.pollLiveMidiUpdates()
                if self.isContinuousLoopRunning {
                    self.refreshVideoTelemetry()
                }
                self.refreshPersistenceStatus()
                self.refreshAudienceOutputStatus()
                self.refreshMediaTransportState()
                self.pollRendererNotice()
                self.refreshAvSyncStatus()
                self.refreshAvSyncMeasurement()
                self.uiTickCounter &+= 1
                if self.uiTickCounter % 3 == 0 {
                    self.refreshEffectiveVideoDelays()
                }
                if self.uiTickCounter % 3 == 0 {
                    // ~1 Hz: a recording/stream that stopped by itself must not keep showing as live.
                    self.refreshPhase5Production()
                }
            }
        }
        RunLoop.main.add(timer, forMode: .common)
        housekeepingTimer = timer
    }

    private func refreshAvSyncStatus() {
        guard isAvSyncTestActive, let renderer else { return }
        var st = PrezentAvSyncStatus()
        guard prezent_render_get_av_sync_status(renderer, &st) == PREZENT_OK, st.active != 0 else { return }
        // Publish only on change: this runs at 3 Hz while the test is up.
        let latency = (st.audio_latency_ms * 10).rounded() / 10
        if avSyncAudioLatencyMs != latency { avSyncAudioLatencyMs = latency }
        if avSyncBeatCount != st.beat_count { avSyncBeatCount = st.beat_count }
        let delay = Int(st.delay_ms)
        if coreAudioDelayMs != delay { coreAudioDelayMs = delay }
    }

    /// The A/V sync test beeps through the main (PA) output, so starting it is confirmed first.
    public func requestAvSyncTest(screenId: String?) {
        let alert = NSAlert()
        alert.messageText = "Start the A/V sync test?"
        alert.informativeText = "Plays a 1 kHz beep through the main audio output once per second (at a low level, controlled by the audio bus fader) and flashes the screen white in time with it. Blackout silences the beep."
        alert.addButton(withTitle: "Start Test")
        alert.addButton(withTitle: "Cancel")
        guard alert.runModal() == .alertFirstButtonReturn else { return }
        setTestPattern(.avSync, screenId: screenId)
    }

    /// The screen the A/V sync test is showing on: `preferred` when the test is up there (or on all
    /// screens), otherwise the first screen running it.
    public func avSyncScreenId(preferring preferred: String) -> String {
        if activeTestPattern(for: preferred) == .avSync { return preferred }
        return screenTestPatterns.first(where: { $0.value == .avSync })?.key ?? preferred
    }

    // MARK: Per-screen picture delay & stream audio delay

    public func videoDelayMs(for screenId: String) -> Int { screenVideoDelayMs[screenId] ?? 0 }
    public func effectiveVideoDelayMs(for screenId: String) -> Int { screenEffectiveVideoDelayMs[screenId] ?? 0 }

    /// Refresh rate of the display a screen is assigned to (0 when unknown / not assigned).
    public func refreshRateHz(forScreen screenId: String) -> Int {
        guard let index = screenDisplayAssignments[screenId], index >= 0 else { return 0 }
        let displays = connectedDisplays.isEmpty ? attachedDisplays() : connectedDisplays
        return displays.first(where: { $0.index == index })?.refreshRateHz ?? 0
    }

    public func setScreenVideoDelayMs(_ ms: Int, screenId: String) {
        guard let core, !screenId.isEmpty else { return }
        _ = prezent_set_screen_video_delay_ms(core, screenId, Int32(max(0, min(500, ms))))
        let stored = Int(prezent_get_screen_video_delay_ms(core, screenId))
        if screenVideoDelayMs[screenId] != stored { screenVideoDelayMs[screenId] = stored }
        presentGPUFrame()
        refreshEffectiveVideoDelays()
    }

    public func refreshScreenVideoDelays() {
        guard let core else { return }
        var map: [String: Int] = [:]
        for screen in screens { map[screen.id] = Int(prezent_get_screen_video_delay_ms(core, screen.id)) }
        if screenVideoDelayMs != map { screenVideoDelayMs = map }
        refreshEffectiveVideoDelays()
    }

    /// ~1 Hz from housekeeping: only screens with a delay set (or still applying one) are asked.
    private func refreshEffectiveVideoDelays() {
        guard let renderer else { return }
        var map = screenEffectiveVideoDelayMs
        for (id, requested) in screenVideoDelayMs where requested > 0 || (map[id] ?? 0) > 0 {
            map[id] = Int(prezent_render_get_effective_video_delay_ms(renderer, id))
        }
        if screenEffectiveVideoDelayMs != map { screenEffectiveVideoDelayMs = map }
    }

    public func setStreamAudioDelayMs(_ ms: Int) {
        let clamped = max(0, min(500, ms))
        streamAudioDelayMs = clamped
        guard let core else { return }
        _ = prezent_set_stream_audio_delay_ms(core, Int32(clamped))
        presentGPUFrame()
    }

    // MARK: Automatic A/V sync measurement

    /// The measurement panel is on screen: list devices, follow plug/unplug and poll the measurement.
    public func avSyncPanelDidAppear() {
        avSyncPanelsVisible += 1
        refreshCaptureDevices()
        refreshScreenVideoDelays()
        refreshAvSyncMeasurement()
        guard captureDeviceObservers.isEmpty else { return }
        for name in [AVCaptureDevice.wasConnectedNotification, AVCaptureDevice.wasDisconnectedNotification] {
            captureDeviceObservers.append(NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                Task { @MainActor [weak self] in self?.refreshCaptureDevices() }
            })
        }
    }

    public func avSyncPanelDidDisappear() {
        avSyncPanelsVisible = max(0, avSyncPanelsVisible - 1)
    }

    public func refreshCaptureDevices() {
        var capacity: Int32 = 32
        var list = [PrezentCaptureDeviceInfo](repeating: PrezentCaptureDeviceInfo(), count: Int(capacity))
        var total = prezent_render_list_capture_devices(&list, capacity)
        if total > capacity {
            capacity = min(total, 256)
            list = [PrezentCaptureDeviceInfo](repeating: PrezentCaptureDeviceInfo(), count: Int(capacity))
            total = prezent_render_list_capture_devices(&list, capacity)
        }
        let devices = list.prefix(Int(max(0, min(total, capacity)))).map(AvCaptureDeviceOption.init).filter { !$0.id.isEmpty }
        let cameras = devices.filter(\.isVideo)
        let mics = devices.filter { !$0.isVideo }
        if avSyncCameras != cameras { avSyncCameras = cameras }
        if avSyncMicrophones != mics { avSyncMicrophones = mics }
        if !cameras.contains(where: { $0.id == avSyncCameraId }) { avSyncCameraId = cameras.first?.id ?? "" }
        if !mics.contains(where: { $0.id == avSyncMicrophoneId }) { avSyncMicrophoneId = mics.first?.id ?? "" }
    }

    /// Housekeeping: polled only while a measurement runs or the panel is visible; publishes on change.
    private func refreshAvSyncMeasurement() {
        guard let renderer, avSyncPanelsVisible > 0 || avSyncMeasurement.state == .running else { return }
        var m = PrezentAvSyncMeasurement()
        guard prezent_render_get_av_sync_measurement(renderer, &m) == PREZENT_OK else { return }
        let model = AvSyncMeasurementModel(m)
        if avSyncMeasurement != model { avSyncMeasurement = model }
    }

    /// Asks macOS for camera and microphone access first (the engine cannot), then starts measuring.
    public func startAvSyncMeasurement(screenId: String, cameraId: String, micId: String, beats: Int = 10) {
        avSyncMeasurementError = ""
        avSyncCaptureAccessDenied = false
        Task { @MainActor [weak self] in
            let videoOK = await EngineStore.requestCaptureAccess(for: .video)
            let audioOK = videoOK ? await EngineStore.requestCaptureAccess(for: .audio) : false
            guard let self else { return }
            guard videoOK && audioOK else {
                self.avSyncCaptureAccessDenied = true
                self.avSyncMeasurementError = AvSyncText.permissionDenied
                return
            }
            guard let renderer = self.renderer else {
                self.avSyncMeasurementError = "The graphics engine is not running, so nothing can be measured yet."
                return
            }
            let status = prezent_render_start_av_sync_measurement(renderer, screenId, cameraId, micId, Int32(beats))
            switch status {
            case PREZENT_OK:
                self.avSyncMeasurementScreenId = screenId
            case PREZENT_ERR_NOT_FOUND:
                self.avSyncMeasurementError = "Could not start: the A/V Sync test must be showing on this screen (not blacked out), and the camera and microphone must still be connected."
            case PREZENT_ERR_IO:
                self.avSyncMeasurementError = "Could not open the camera or microphone. Check it is connected and not in use by another app, and that Prezent is allowed in System Settings > Privacy & Security."
            default:
                self.avSyncMeasurementError = "Could not start the measurement (error \(status.rawValue))."
            }
            self.refreshAvSyncMeasurement()
        }
    }

    private static func requestCaptureAccess(for type: AVMediaType) async -> Bool {
        switch AVCaptureDevice.authorizationStatus(for: type) {
        case .authorized: return true
        case .notDetermined: return await AVCaptureDevice.requestAccess(for: type)
        default: return false
        }
    }

    public func openCapturePrivacySettings() {
        if let url = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_Camera") {
            NSWorkspace.shared.open(url)
        }
    }

    public func cancelAvSyncMeasurement() {
        avSyncMeasurementError = ""
        guard let renderer else { return }
        _ = prezent_render_cancel_av_sync_measurement(renderer)
        refreshAvSyncMeasurement()
    }

    /// Sets the room audio delay and that screen's picture delay to the measurement's suggestions.
    public func applyAvSyncMeasurement(screenId: String) {
        guard avSyncMeasurement.state == .done else { return }
        setCoreAudioDelayMs(avSyncMeasurement.suggestedAudioDelayMs)
        setScreenVideoDelayMs(avSyncMeasurement.suggestedVideoDelayMs, screenId: screenId)
    }

    #if DEBUG
    /// README screenshots only (ReadmeScreenshotTests): shows the A/V sync panel with neutral demo devices
    /// and a sample result, without starting the test pattern (no beep) or touching real capture devices.
    func stageAvSyncPreviewForScreenshots(screenId: String, effectiveVideoDelayMs: Int, measurement: AvSyncMeasurementModel) {
        screenTestPatterns[screenId] = .avSync
        avSyncCameras = [AvCaptureDeviceOption(id: "demo-cam", name: "iPhone Camera (Continuity)", isVideo: true)]
        avSyncMicrophones = [AvCaptureDeviceOption(id: "demo-mic", name: "iPhone Microphone", isVideo: false)]
        avSyncCameraId = "demo-cam"
        avSyncMicrophoneId = "demo-mic"
        avSyncMeasurement = measurement
        avSyncMeasurementScreenId = screenId
        screenEffectiveVideoDelayMs[screenId] = effectiveVideoDelayMs
        avSyncPanelsVisible = 0  // stop the measurement poll so the sample result stays on screen
    }
    #endif

    /// Problems the renderer hit on its own (video unplayable, camera lost, recording stopped
    /// because the disk filled, …): shown once per new serial, and kept in the notice history.
    private func pollRendererNotice() {
        guard let renderer else { return }
        var buf = [CChar](repeating: 0, count: 1024)
        let serial = prezent_render_get_last_notice(renderer, &buf, buf.count)
        guard serial != 0, serial != lastRendererNoticeSerial else { return }
        lastRendererNoticeSerial = serial
        let text = String(cString: buf).trimmingCharacters(in: .whitespacesAndNewlines)
        if !text.isEmpty { operatorNotice = text }
    }

    /// Persistent banner while the library is in memory, read-only or failing writes; cleared when healthy.
    private func refreshPersistenceStatus() {
        guard let core else { return }
        var st = PrezentPersistenceStatus()
        let known = prezent_get_persistence_status(core, &st) == PREZENT_OK
        let text = OperatorSafety.persistenceWarning(
            temporarySession: isTemporarySession,
            isInMemory: known && st.is_in_memory != 0,
            isReadOnly: known && st.is_read_only != 0,
            isDegraded: known && st.is_degraded != 0,
            failedWriteCount: known ? Int(st.failed_write_count) : 0,
            lastError: known ? cTupleToString(st.last_error, capacity: 256) : "",
            libraryProblem: libraryProblemForBanner,
            sampleContentLoaded: sampleContentLoaded
        )
        if text != persistenceWarning { persistenceWarning = text }
    }

    private func startStateWatchLoop() {
        stateWatchTimer?.invalidate()
        let timer = Timer(timeInterval: 1.0 / 30.0, repeats: true) { [weak self] _ in
            Task { @MainActor [weak self] in
                self?.watchCoreState()
            }
        }
        RunLoop.main.add(timer, forMode: .common)
        stateWatchTimer = timer
    }

    /// The audience output is only redrawn when this app presents a frame. Slide changes made by a
    /// MIDI controller, the LAN remote / REST API, a plugin, or a timed alert expiring happen inside
    /// the core on other threads, so nothing on the UI side knows a new frame is due — the projector
    /// stayed on the old slide. Watch the core's revision counter and present when it moves.
    private func watchCoreState() {
        guard let core else { return }
        let revision = prezent_get_state_revision(core)
        if revision != lastPresentedStateRevision {
            lastPresentedStateRevision = revision
            syncSnapshot()
            // External triggers (LAN remote, MIDI, macros, plugins) can change looks, props,
            // timers, or audio state without touching SwiftUI actions: keep the UI in sync.
            refreshPhase2Controls()
            refreshPhase3Controls()
            presentGPUFrame()
        } else {
            // Every tick, not only after our own present: a transition, video or timer started by
            // the remote / MIDI / an async load needs its display link even when nothing here
            // presented, and the loop must stop again once the renderer no longer needs it.
            ensureContinuousLoopIfNeeded()
        }
        // A view-bound CADisplayLink silently stops ticking when its window is closed, minimised or
        // the app is hidden — which froze transitions and video on the audience output — and a
        // screen-bound one stops when its display goes away. Replace a link whose ticks go missing:
        // view-bound → screen-bound → plain timer.
        if isContinuousLoopRunning, frameTimer == nil, CACurrentMediaTime() - lastRenderTickAt > 0.5 {
            let stalledLinkWasScreenBound = (caDisplayLink != nil && !displayLinkIsViewBound)
            caDisplayLink?.invalidate()
            caDisplayLink = nil
            displayLinkIsViewBound = false
            isContinuousLoopRunning = false
            startRenderLoop(timerOnly: stalledLinkWasScreenBound)
        }
    }

    private var previewDisplayLinkCanTick: Bool {
        guard let window = displayLinkView?.window else { return false }
        return window.isVisible && !window.isMiniaturized && !NSApp.isHidden
    }

    /// Binds a reusable native macOS 14+ CADisplayLink to the Preview view's actual display.
    /// Kept paused (0% CPU) on static slides and resumed in <0.01 ms for transitions, video, or camera!
    public func bindDisplayLink(to view: NSView) {
        guard !didShutDown else { return }
        displayLinkTarget.store = self
        let wasRunning = isContinuousLoopRunning
        caDisplayLink?.invalidate()
        // The new link takes over from the timer fallback; both running would present twice per frame.
        frameTimer?.invalidate()
        frameTimer = nil
        let link = view.displayLink(target: displayLinkTarget, selector: #selector(DisplayLinkTarget.handleDisplayLinkTick(_:)))
        configureDisplayLinkRate(link)
        link.isPaused = !wasRunning
        link.add(to: .main, forMode: .common)
        caDisplayLink = link
        displayLinkView = view
        displayLinkIsViewBound = true
        lastRenderTickAt = CACurrentMediaTime()
    }

    private func configureDisplayLinkRate(_ link: CADisplayLink) {
        if videoConfig.targetRefreshHz > 0 {
            let hz = Float(max(24, min(240, videoConfig.targetRefreshHz)))
            link.preferredFrameRateRange = CAFrameRateRange(minimum: hz, maximum: hz, preferred: hz)
        } else {
            let maxHz = Float(max(60.0, playbackTelemetry.displayRefreshHz))
            link.preferredFrameRateRange = CAFrameRateRange(minimum: 60, maximum: maxHz, preferred: maxHz)
        }
    }

    private func stopContinuousRenderLoop() {
        caDisplayLink?.isPaused = true
        frameTimer?.invalidate()
        frameTimer = nil
        isContinuousLoopRunning = false
    }

    private func startRenderLoop(timerOnly: Bool = false) {
        // Fast path: unpause reusable window-synced CADisplayLink (zero spin-up latency, .common RunLoop mode!)
        lastRenderTickAt = CACurrentMediaTime()
        if !timerOnly, let link = caDisplayLink, !displayLinkIsViewBound || previewDisplayLinkCanTick {
            configureDisplayLinkRate(link)
            frameTimer?.invalidate()
            frameTimer = nil
            link.isPaused = false
            isContinuousLoopRunning = true
            return
        }
        // The preview view's window is closed / minimised / hidden: its link will not tick.
        caDisplayLink?.invalidate()
        caDisplayLink = nil
        displayLinkIsViewBound = false

        // Screen-level CADisplayLink fallback if preview view hasn't attached to a window yet
        if !timerOnly, let screen = NSScreen.main {
            displayLinkTarget.store = self
            let link = screen.displayLink(target: displayLinkTarget, selector: #selector(DisplayLinkTarget.handleDisplayLinkTick(_:)))
            configureDisplayLinkRate(link)
            link.isPaused = false
            link.add(to: .main, forMode: .common)
            caDisplayLink = link
            displayLinkIsViewBound = false
            frameTimer?.invalidate()   // never drive the loop from a link and a timer at once
            frameTimer = nil
            isContinuousLoopRunning = true
            return
        }

        // Final precision timer fallback in .common RunLoop mode
        stopContinuousRenderLoop()
        let targetHz = Double(videoConfig.targetRefreshHz > 0 ? videoConfig.targetRefreshHz : Int(max(60.0, playbackTelemetry.displayRefreshHz)))
        let interval = 1.0 / max(24.0, min(240.0, targetHz))
        let timer = Timer(timeInterval: interval, repeats: true) { [weak self] _ in
            Task { @MainActor [weak self] in
                self?.onContinuousRenderTick()
            }
        }
        RunLoop.main.add(timer, forMode: .common)
        frameTimer = timer
        isContinuousLoopRunning = true
    }

    private func ensureContinuousLoopIfNeeded() {
        guard let renderer else { return }
        let needContinuous = prezent_render_needs_continuous_present(renderer)
        if needContinuous && !isContinuousLoopRunning {
            startRenderLoop()
        } else if !needContinuous && isContinuousLoopRunning {
            // Static slide / idle booth: pause continuous GPU display-link -> ~0% GPU & cool silent fans!
            stopContinuousRenderLoop()
        }
    }

    private func onContinuousRenderTick() {
        guard let renderer else {
            stopContinuousRenderLoop()
            return
        }
        lastRenderTickAt = CACurrentMediaTime()
        _ = prezent_render_present_frame(renderer)
        if !prezent_render_needs_continuous_present(renderer) {
            stopContinuousRenderLoop()
        }
    }

    public func attachMetalLayer(_ layer: CAMetalLayer, size: CGSize) {
        guard let renderer else {
            pendingPreviewLayer = (layer, size)
            return
        }
        let ptr = Unmanaged.passUnretained(layer).toOpaque()
        _ = prezent_render_attach_preview_surface(
            renderer,
            ptr,
            UInt32(max(1, size.width)),
            UInt32(max(1, size.height))
        )
        presentGPUFrame()
    }

    public func refreshGpuInfo() {
        guard let renderer else { return }
        if let cstr = prezent_render_backend_name(renderer) {
            backendName = String(cString: cstr)
        }
        var active = PrezentGpuAdapterInfo()
        if prezent_render_get_active_gpu_info(renderer, &active) == PREZENT_OK {
            activeGpu = mapGpuInfo(active)
        }
        var buf = [PrezentGpuAdapterInfo](repeating: PrezentGpuAdapterInfo(), count: 16)
        let n = OperatorSafety.clampedCount(prezent_render_list_gpu_adapters(renderer, &buf, Int32(buf.count)), capacity: buf.count)
        gpuAdapters = (0..<n).map { mapGpuInfo(buf[$0]) }
    }

    public func selectGpuAdapter(_ index: Int) {
        guard let renderer else { return }
        if prezent_render_select_gpu_adapter(renderer, Int32(index)) == PREZENT_OK {
            refreshGpuInfo()
            presentGPUFrame()
            if let gpu = activeGpu {
                statusBanner = "Switched GPU to \(gpu.name) (\(gpu.backend))."
            }
        }
    }

    private func mapGpuInfo(_ g: PrezentGpuAdapterInfo) -> GpuAdapterModel {
        GpuAdapterModel(
            adapterIndex: Int(g.adapter_index),
            vendorId: g.vendor_id,
            deviceId: g.device_id,
            dedicatedVramMb: g.dedicated_vram_mb,
            sharedMemoryMb: g.shared_memory_mb,
            isHardwareAccelerated: g.is_hardware_accelerated != 0,
            isUnifiedMemory: g.is_unified_memory != 0,
            isHighPerformance: g.is_high_performance != 0,
            supportsHwVideoDecode: g.supports_hw_video_decode != 0,
            supportsHwVideoEncode: g.supports_hw_video_encode != 0,
            supportsBcHapTextures: g.supports_bc_hap_textures != 0,
            supportsNv12ZeroCopy: g.supports_nv12_zero_copy != 0,
            isActive: g.is_active != 0,
            name: cTupleToString(g.name, capacity: 128),
            vendor: cTupleToString(g.vendor, capacity: 32),
            backend: cTupleToString(g.backend, capacity: 32),
            gpuFamily: cTupleToString(g.gpu_family, capacity: 64)
        )
    }

    public func setWorkspaceMode(_ mode: WorkspaceMode) {
        guard let core else { return }
        let cMode = mode == .classic ? PREZENT_WORKSPACE_CLASSIC : PREZENT_WORKSPACE_STUDIO
        if prezent_set_workspace_mode(core, cMode) == PREZENT_OK {
            workspaceMode = mode
        }
    }

    public func selectScheduleItem(_ itemId: String) {
        selectedItemId = itemId
        selectedSlides = fetchEffectiveSlides(for: itemId)
        refreshArrangementsForSelectedItem()
        if let core, !itemId.isEmpty {
            var buf = [CChar](repeating: 0, count: 64)
            if prezent_get_item_theme_id(core, itemId, &buf, buf.count) == PREZENT_OK {
                selectedItemThemeId = String(cString: buf)
            } else {
                selectedItemThemeId = ""
            }
        } else {
            selectedItemThemeId = ""
        }
        if workspaceMode == .classic, let core, !selectedSlides.isEmpty {
            _ = prezent_select_preview(core, itemId, 0)
            syncSnapshot()
        }
    }

    /// Double-click on a schedule row: select the item and put its first slide live.
    public func fireScheduleItemLive(_ itemId: String) {
        selectScheduleItem(itemId)
        guard let first = selectedSlides.first else { return }
        fireSlideLive(itemId: first.itemId, slideIndex: first.index)
    }

    public func addLibraryItemToSchedule(_ itemId: String, at index: Int = -1) {
        guard let core else { return }
        if prezent_add_item_to_schedule(core, itemId, Int32(index)) == PREZENT_OK {
            refreshSchedule()
            selectScheduleItem(itemId)
        } else {
            // Every library now has a default schedule, so a failure here is a real storage error.
            operatorNotice = "The item could not be added to the \(workspaceMode.scheduleLabel.lowercased())."
        }
    }

    public func moveScheduleItem(from: Int, to: Int) {
        guard let core else { return }
        if prezent_reorder_schedule_item(core, Int32(from), Int32(to)) == PREZENT_OK {
            refreshSchedule()
        }
    }

    public func removeScheduleItem(at index: Int) {
        guard let core else { return }
        if prezent_remove_schedule_item(core, Int32(index)) == PREZENT_OK {
            refreshSchedule()
        }
    }

    public func handleScheduleDrop(payloads: [PrezentDragPayload], fileUrls: [URL], insertAt slot: Int) {
        var nextSlot = max(0, min(slot, scheduleItems.count))
        for payload in payloads {
            switch payload {
            case let .scheduleRow(fromIndex, _):
                if let target = PrezentDragCoordinator.targetReorderIndex(
                    from: fromIndex,
                    insertionSlot: nextSlot,
                    count: scheduleItems.count
                ) {
                    withAnimation(.easeInOut(duration: 0.14)) {
                        moveScheduleItem(from: fromIndex, to: target)
                    }
                }
            case let .libraryItem(itemId):
                withAnimation(.easeInOut(duration: 0.14)) {
                    addLibraryItemToSchedule(itemId, at: nextSlot)
                }
                nextSlot += 1
            case let .scripture(abbrev, query):
                scriptureTranslation = abbrev
                withAnimation(.easeInOut(duration: 0.14)) {
                    addScriptureToSchedule(query: query, at: nextSlot)
                }
                nextSlot += 1
            case let .mediaFile(path):
                setActiveMediaBackground(path)
            case .theme:
                break
            }
        }
        for url in fileUrls {
            handleDroppedFileUrl(url, preferAudioBus: nil, insertScheduleAt: nextSlot)
            nextSlot = min(nextSlot + 1, scheduleItems.count)
        }
    }

    public func handleDroppedFileUrl(_ url: URL, preferAudioBus: String?, insertScheduleAt slot: Int?) {
        let ext = url.pathExtension.lowercased()
        let videoAndImageExts: Set<String> = [
            "mp4", "mov", "m4v", "mxf", "ts", "webm", "mkv", "avi", "hap",
            "png", "jpg", "jpeg", "webp", "heic", "heif", "gif", "bmp", "tif", "tiff",
            "dng", "cr2", "nef", "arw"
        ]
        let audioExts: Set<String> = ["wav", "mp3", "m4a", "aac", "aiff", "flac", "ogg"]
        let bibleExts: Set<String> = ["usfm", "sfm", "osis", "zefania"]

        if videoAndImageExts.contains(ext) {
            setActiveMediaBackground(url.path)
            let sizeHint = activeMediaFileSizeText.isEmpty ? "" : " (\(activeMediaFileSizeText))"
            statusBanner = "Streaming background: \(url.lastPathComponent)\(sizeHint)"
        } else if audioExts.contains(ext) {
            let title = url.deletingPathExtension().lastPathComponent
            addAudioTrack(title: title, filePath: url.path, busId: preferAudioBus ?? "bus_foh", loopEnabled: false)
            statusBanner = "Audio track added: \(url.lastPathComponent)"
        } else if ext == "pztpkg" {
            importServiceBundle(from: url.path)
        } else if ext == "pztsched" {
            importScheduleFile(from: url.path)
        } else if ext == "pztbackup" {
            promptRestoreBackup(preselectedPath: url.path)
        } else if bibleExts.contains(ext) {
            importBibleFile(path: url.path)
        } else {
            importEcosystemFile(path: url.path, insertAt: slot)
        }
    }

    public func createSong(title: String, author: String, lyrics: String) {
        guard let core else { return }
        var idBuf = [CChar](repeating: 0, count: 64)
        if prezent_create_song_from_text(core, title, author, lyrics, &idBuf, idBuf.count) == PREZENT_OK {
            let newId = String(cString: idBuf)
            refreshLibrary()
            addLibraryItemToSchedule(newId)
        }
    }

    public func handleSlideClick(itemId: String, slideIndex: Int) {
        guard let core else { return }
        if workspaceMode == .studio {
            _ = prezent_fire_slide_live(core, itemId, Int32(slideIndex))
        } else {
            _ = prezent_select_preview(core, itemId, Int32(slideIndex))
        }
        syncSnapshot()
        presentGPUFrame()
    }

    public func goLiveFromPreview() {
        guard let core else { return }
        let stagedItemId = selectedItemId
        _ = prezent_go_live_from_preview(core)
        syncSnapshot()
        presentGPUFrame()
        if advanceScheduleAfterGoLive,
           let idx = scheduleItems.firstIndex(where: { $0.itemId == stagedItemId }),
           idx + 1 < scheduleItems.count {
            selectScheduleItem(scheduleItems[idx + 1].itemId)
        }
    }

    public func completeOnboarding(selectedMode: WorkspaceMode, preventSleep: Bool? = nil) {
        setWorkspaceMode(selectedMode)
        if let preventSleep {
            preventSleepWhileOpen = preventSleep
        } else {
            applySleepPreventionSetting()
        }
        hasCompletedOnboarding = true
        telemetryNoticeShown = true   // the onboarding screen showed the usage-statistics choice
        showOnboarding = false
    }

    public func openAlerts(tab: ClassicAlertTab = .nursery) {
        activeAlertTab = tab
        showClassicAlerts = true
    }

    public func selectNextScheduleItem() {
        guard !scheduleItems.isEmpty else { return }
        if let idx = scheduleItems.firstIndex(where: { $0.itemId == selectedItemId }), idx + 1 < scheduleItems.count {
            selectScheduleItem(scheduleItems[idx + 1].itemId)
        } else {
            selectScheduleItem(scheduleItems[0].itemId)
        }
    }

    public func selectPreviousScheduleItem() {
        guard !scheduleItems.isEmpty else { return }
        if let idx = scheduleItems.firstIndex(where: { $0.itemId == selectedItemId }), idx > 0 {
            selectScheduleItem(scheduleItems[idx - 1].itemId)
        }
    }

    /// EasyWorship Instant Live Jump (e.g. "V2", "C1", "C", "B", or "3")
    @discardableResult
    public func jumpToLiveSlide(command raw: String) -> Bool {
        let cmd = raw.trimmingCharacters(in: .whitespacesAndNewlines).uppercased()
        guard !cmd.isEmpty, !liveSlides.isEmpty else { return false }

        if let num = Int(cmd), num >= 1, num <= liveSlides.count {
            let slide = liveSlides[num - 1]
            fireSlideLive(itemId: slide.itemId, slideIndex: slide.index)
            liveJumpFeedback = "Slide #\(num)"
            return true
        }

        let prefixMap: [String: String] = ["V": "VERSE", "C": "CHORUS", "B": "BRIDGE", "P": "PRE-CHORUS", "T": "TAG", "I": "INTRO", "O": "OUTRO"]
        let letter = String(cmd.prefix(1))
        let rest = String(cmd.dropFirst()).trimmingCharacters(in: .whitespaces)
        if let targetPrefix = prefixMap[letter] {
            let exactTarget = rest.isEmpty ? targetPrefix : "\(targetPrefix) \(rest)"
            if let match = liveSlides.first(where: { $0.groupLabel.uppercased() == exactTarget })
                ?? liveSlides.first(where: { $0.groupLabel.uppercased().hasPrefix(exactTarget) })
                ?? liveSlides.first(where: { $0.groupLabel.uppercased().hasPrefix(targetPrefix) }) {
                fireSlideLive(itemId: match.itemId, slideIndex: match.index)
                liveJumpFeedback = match.groupLabel
                return true
            }
        }
        return false
    }

    public func applyWorshipAutoCapitalizationToEditor() {
        let words = autoCapitalizeWorshipWords
            .split(separator: ",")
            .map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
            .filter { !$0.isEmpty }
        var lines = editorLyrics.components(separatedBy: "\n")
        for i in lines.indices {
            var line = lines[i]
            if autoCapitalizeFirstWord, let first = line.first, first.isLowercase, !line.hasPrefix("[") {
                line = first.uppercased() + line.dropFirst()
            }
            for word in words {
                let pattern = "\\b\(NSRegularExpression.escapedPattern(for: word))\\b"
                if let rx = try? NSRegularExpression(pattern: pattern, options: [.caseInsensitive]) {
                    let range = NSRange(line.startIndex..., in: line)
                    line = rx.stringByReplacingMatches(in: line, range: range, withTemplate: word)
                }
            }
            lines[i] = line
        }
        editorLyrics = lines.joined(separator: "\n")
        editorStatusMessage = "Applied worship auto-capitalization rules."
    }

    public func fireSlideLive(itemId: String, slideIndex: Int) {
        guard let core else { return }
        _ = prezent_fire_slide_live(core, itemId, Int32(slideIndex))
        syncSnapshot()
        presentGPUFrame()
    }

    public func setActiveMediaBackground(_ path: String) {
        guard let core else { return }
        _ = prezent_set_active_media_background(core, path)
        syncSnapshot()
        presentGPUFrame()
    }

    public func clearLayers(_ mask: UInt32) {
        guard let core else { return }
        _ = prezent_clear_layers(core, mask)
        syncSnapshot()
        presentGPUFrame()
    }

    public func toggleBlackout() {
        guard let core else { return }
        // Toggle from the core's state, not a cached flag: MIDI / the LAN remote may have changed it.
        syncSnapshot()
        _ = prezent_set_blackout(core, !isBlackout)
        syncSnapshot()
        presentGPUFrame()
    }

    public func toggleLogo() {
        guard let core else { return }
        syncSnapshot()
        _ = prezent_set_logo(core, !isLogoActive)
        syncSnapshot()
        presentGPUFrame()
    }

    public func toggleAudienceOutput() {
        guard let renderer else {
            // Remember the request: the output opens as soon as the renderer retry succeeds.
            audienceOutputWanted = true
            operatorNotice = "The graphics engine has not started yet — the audience output will open on the external display as soon as it does."
            return
        }
        startupAudienceOpenFailed = false
        refreshAudienceOutputStatus()
        if isAudienceOutputOpen {
            _ = prezent_render_close_audience_output(renderer)
            refreshAudienceOutputStatus()
        } else {
            openAudienceOutput(atStartup: false)
        }
    }

    public struct AttachedDisplay: Identifiable, Hashable {
        public let id: UInt32          // CGDirectDisplayID
        public let index: Int          // position in NSScreen.screens == the renderer's display_index
        public let name: String
        public let localizedName: String
        public let isPrimary: Bool
        public let cgBounds: CGRect    // global top-left-origin rect in points (matches CGConfigureDisplayOrigin)
        public let pixelWidth: Int
        public let pixelHeight: Int
        public let scaleFactor: CGFloat
        public let refreshRateHz: Int

        public var resolutionLabel: String {
            "\(Int(cgBounds.width))×\(Int(cgBounds.height))"
        }

        public var specsLabel: String {
            refreshRateHz > 0 ? "\(resolutionLabel) · \(refreshRateHz)Hz" : resolutionLabel
        }

        public static func == (lhs: AttachedDisplay, rhs: AttachedDisplay) -> Bool {
            lhs.id == rhs.id
                && lhs.index == rhs.index
                && lhs.name == rhs.name
                && lhs.localizedName == rhs.localizedName
                && lhs.isPrimary == rhs.isPrimary
                && lhs.cgBounds == rhs.cgBounds
                && lhs.pixelWidth == rhs.pixelWidth
                && lhs.pixelHeight == rhs.pixelHeight
                && lhs.scaleFactor == rhs.scaleFactor
                && lhs.refreshRateHz == rhs.refreshRateHz
        }

        public func hash(into hasher: inout Hasher) {
            hasher.combine(id)
            hasher.combine(index)
            hasher.combine(name)
            hasher.combine(isPrimary)
            hasher.combine(Int(cgBounds.origin.x.rounded()))
            hasher.combine(Int(cgBounds.origin.y.rounded()))
            hasher.combine(Int(cgBounds.size.width.rounded()))
            hasher.combine(Int(cgBounds.size.height.rounded()))
            hasher.combine(refreshRateHz)
        }
    }

    /// Displays the audience output can target, in the renderer's index order (NSScreen.screens; 0 = this Mac's main display).
    public func attachedDisplays() -> [AttachedDisplay] {
        let screens = NSScreen.screens
        let primaryHeight = screens.first?.frame.height ?? 1080
        return screens.enumerated().map { index, screen in
            let number = screen.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber
            let displayID = number?.uint32Value ?? 0
            let cgRect: CGRect
            if displayID != 0 {
                let raw = CGDisplayBounds(displayID)
                cgRect = (raw.width > 0 && raw.height > 0)
                    ? raw
                    : CGRect(x: screen.frame.minX, y: primaryHeight - screen.frame.maxY, width: screen.frame.width, height: screen.frame.height)
            } else {
                cgRect = CGRect(x: screen.frame.minX, y: primaryHeight - screen.frame.maxY, width: screen.frame.width, height: screen.frame.height)
            }
            let scale = max(1.0, screen.backingScaleFactor)
            var hz = screen.maximumFramesPerSecond
            if displayID != 0, let mode = CGDisplayCopyDisplayMode(displayID), mode.refreshRate > 0 {
                hz = Int(mode.refreshRate.rounded())
            }
            let pixelW = Int((cgRect.width * scale).rounded())
            let pixelH = Int((cgRect.height * scale).rounded())
            let cleanName = screen.localizedName.isEmpty ? "Display \(index + 1)" : screen.localizedName
            return AttachedDisplay(
                id: displayID,
                index: index,
                name: "\(cleanName) (\(Int(cgRect.width))×\(Int(cgRect.height)))",
                localizedName: cleanName,
                isPrimary: index == 0,
                cgBounds: cgRect,
                pixelWidth: pixelW,
                pixelHeight: pixelH,
                scaleFactor: scale,
                refreshRateHz: hz
            )
        }
    }

    public func refreshConnectedDisplays() {
        let updated = attachedDisplays()
        if updated != connectedDisplays {
            connectedDisplays = updated
        }
    }

    private func installDisplayParametersObserver() {
        if let existing = screenParamsObserver {
            NotificationCenter.default.removeObserver(existing)
        }
        screenParamsObserver = NotificationCenter.default.addObserver(
            forName: NSApplication.didChangeScreenParametersNotification,
            object: nil,
            queue: .main
        ) { [weak self] _ in
            Task { @MainActor [weak self] in
                guard let self, !self.didShutDown else { return }
                self.refreshConnectedDisplays()
                self.refreshAudienceOutputStatus()
            }
        }
    }

    /// Assigns the target physical display for audience output.
    /// If audience output is already open and the newly chosen display is an external screen (or automatic with an external screen available),
    /// moves the live output there immediately without interrupting the operator's main console.
    public func selectAudienceDisplay(_ displayID: UInt32, switchIfLive: Bool = true) {
        let previous = audienceDisplayID
        audienceDisplayID = displayID
        refreshConnectedDisplays()

        guard switchIfLive, isAudienceOutputOpen, renderer != nil, displayID != previous else {
            return
        }
        if displayID == 0 {
            if connectedDisplays.contains(where: { !$0.isPrimary }) {
                openAudienceOutput(atStartup: false)
            }
        } else if let target = connectedDisplays.first(where: { $0.id == displayID }), !target.isPrimary {
            openAudienceOutput(atStartup: false)
        } else {
            statusBanner = "Audience target set to main display. Toggle Audience (⌘1) to confirm covering this screen."
        }
    }

    /// Applies updated global display origins to macOS via CoreGraphics display configuration.
    @discardableResult
    public func applyDisplayArrangement(_ originsById: [UInt32: CGPoint]) -> Bool {
        let displays = attachedDisplays()
        let movable = displays.filter { !$0.isPrimary && $0.id != 0 }
        guard !movable.isEmpty else { return false }

        var configRef: CGDisplayConfigRef?
        guard CGBeginDisplayConfiguration(&configRef) == .success, let config = configRef else {
            operatorNotice = "Could not start macOS display reconfiguration."
            return false
        }

        var changedCount = 0
        for display in movable {
            guard let targetOrigin = originsById[display.id] else { continue }
            let x = Int32(targetOrigin.x.rounded())
            let y = Int32(targetOrigin.y.rounded())
            if abs(CGFloat(x) - display.cgBounds.origin.x) >= 1 || abs(CGFloat(y) - display.cgBounds.origin.y) >= 1 {
                let err = CGConfigureDisplayOrigin(config, display.id, x, y)
                if err != .success {
                    CGCancelDisplayConfiguration(config)
                    operatorNotice = "macOS rejected the display coordinates (error \(err.rawValue))."
                    return false
                }
                changedCount += 1
            }
        }

        guard changedCount > 0 else {
            CGCancelDisplayConfiguration(config)
            return true
        }

        let finishErr = CGCompleteDisplayConfiguration(config, .permanently)
        guard finishErr == .success else {
            operatorNotice = "Could not apply display arrangement (error \(finishErr.rawValue))."
            return false
        }

        refreshConnectedDisplays()
        refreshAudienceOutputStatus()
        statusBanner = "Updated macOS display arrangement."
        return true
    }

    /// Displays translucent, non-activating HUD overlays centered on every physical monitor for ~2.4 seconds.
    public func identifyPhysicalScreens() {
        dismissIdentifyPanels(animated: false)
        refreshConnectedDisplays()

        let screens = NSScreen.screens
        guard !screens.isEmpty else { return }

        let displays = connectedDisplays
        let effectiveTargetID: UInt32 = {
            if audienceDisplayID != 0 { return audienceDisplayID }
            return displays.first(where: { !$0.isPrimary })?.id ?? 0
        }()

        var created: [NSPanel] = []
        for (idx, screen) in screens.enumerated() {
            let info = idx < displays.count ? displays[idx] : nil
            let displayID = info?.id ?? 0
            let isLiveHere = audienceOutputStatus.isOpen && audienceOutputStatus.displayID == displayID && displayID != 0
            let isTargeted = (displayID != 0 && displayID == effectiveTargetID)

            let roleLabel: String
            let accent: Color
            if isLiveHere {
                roleLabel = "AUDIENCE LIVE"
                accent = BrandTokens.Semantic.tallyPreview.swiftUIColor
            } else if isTargeted {
                roleLabel = "AUDIENCE TARGET"
                accent = BrandTokens.BrandAccents.prismCyan.swiftUIColor
            } else if idx == 0 {
                roleLabel = "MAIN CONSOLE"
                accent = BrandTokens.BrandAccents.prismIndigo.swiftUIColor
            } else {
                roleLabel = "EXTERNAL DISPLAY"
                accent = BrandTokens.Semantic.scriptureAmber.swiftUIColor
            }

            let panelSize = NSSize(width: 360, height: 196)
            let frame = NSRect(
                x: screen.frame.midX - panelSize.width * 0.5,
                y: screen.frame.midY - panelSize.height * 0.5,
                width: panelSize.width,
                height: panelSize.height
            )

            let panel = NSPanel(
                contentRect: frame,
                styleMask: [.borderless, .nonactivatingPanel],
                backing: .buffered,
                defer: false
            )
            panel.isOpaque = false
            panel.backgroundColor = .clear
            panel.hasShadow = true
            panel.ignoresMouseEvents = true
            panel.level = .screenSaver
            panel.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .ignoresCycle]
            panel.alphaValue = 0.0

            let hud = ScreenIdentifyHudView(
                displayNumber: idx + 1,
                displayName: info?.localizedName ?? screen.localizedName,
                specsText: info?.specsLabel ?? "\(Int(screen.frame.width))×\(Int(screen.frame.height))",
                roleLabel: roleLabel,
                accentColor: accent
            )
            panel.contentView = NSHostingView(rootView: hud)
            panel.orderFrontRegardless()
            created.append(panel)
        }

        identifyPanels = created
        isIdentifyingScreens = true

        NSAnimationContext.runAnimationGroup { ctx in
            ctx.duration = 0.22
            ctx.timingFunction = CAMediaTimingFunction(name: .easeOut)
            for p in created { p.animator().alphaValue = 1.0 }
        }

        identifyDismissTask = Task { @MainActor [weak self] in
            try? await Task.sleep(nanoseconds: 2_300_000_000)
            guard !Task.isCancelled, let self else { return }
            self.dismissIdentifyPanels(animated: true)
        }
    }

    public func dismissIdentifyPanels(animated: Bool) {
        identifyDismissTask?.cancel()
        identifyDismissTask = nil
        let panels = identifyPanels
        identifyPanels = []
        isIdentifyingScreens = false
        guard !panels.isEmpty else { return }
        if animated {
            NSAnimationContext.runAnimationGroup({ ctx in
                ctx.duration = 0.32
                ctx.timingFunction = CAMediaTimingFunction(name: .easeIn)
                for p in panels { p.animator().alphaValue = 0.0 }
            }, completionHandler: {
                Task { @MainActor in
                    for p in panels { p.orderOut(nil) }
                }
            })
        } else {
            for p in panels { p.orderOut(nil) }
        }
    }

    private func openAudienceOutput(atStartup: Bool) {
        guard let renderer else {
            audienceOutputWanted = true   // opened by the renderer retry (scheduleRendererRetry)
            return
        }
        var targetIndex: Int32 = -1   // automatic: first external display
        if audienceDisplayID != 0 {
            if let chosen = attachedDisplays().first(where: { $0.id == audienceDisplayID }) {
                if !chosen.isPrimary {
                    targetIndex = Int32(chosen.index)
                } else if !atStartup {
                    // Covering the operator's own screen is only ever done on a confirmed request;
                    // an unattended startup keeps to external displays (targetIndex stays -1).
                    guard confirmOutputOnMainDisplay(chosen.name) else { return }
                    targetIndex = Int32(chosen.index)
                }
            } else {
                operatorNotice = "The display chosen for the audience output is not connected — using the first external display instead."
            }
        }
        let rc = prezent_render_open_audience_output(renderer, targetIndex)
        if rc == PREZENT_OK {
            presentGPUFrame()
        } else if atStartup {
            startupAudienceOpenFailed = true   // shown as a persistent banner until the output opens
        } else if rc == PREZENT_ERR_NOT_FOUND {
            operatorNotice = "Audience output not opened: no second display is connected. Connect the projector and press ⌘1, or pick a display in Screens ▸ Configure Screens."
        } else {
            operatorNotice = "Audience output could not be opened (error \(rc.rawValue))."
        }
        refreshAudienceOutputStatus()
    }

    private func confirmOutputOnMainDisplay(_ name: String) -> Bool {
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Show the audience output on this Mac’s main display?"
        alert.informativeText = "\(name) is the screen you are working on. The audience output will cover it completely. Press ⌘1 to close it again."
        alert.addButton(withTitle: "Cancel")
        alert.addButton(withTitle: "Cover This Display")
        return alert.runModal() == .alertSecondButtonReturn
    }

    /// The renderer is the source of truth for the projector window: it can be closed, or lose its
    /// display, without any action in this UI.
    public func refreshAudienceOutputStatus() {
        guard let renderer else { return }
        var st = PrezentRenderOutputStatus()
        guard prezent_render_get_output_status(renderer, &st) == PREZENT_OK else { return }
        var status = AudienceOutputStatusModel()
        status.isOpen = st.is_open != 0
        status.displayConnected = st.display_connected != 0
        status.isOnPrimary = st.is_on_primary != 0
        status.displayCount = Int(st.display_count)
        status.displayID = st.display_id
        status.displayName = cTupleToString(st.display_name, capacity: 128)
        if status != audienceOutputStatus { audienceOutputStatus = status }
        if status.isOpen != isAudienceOutputOpen { isAudienceOutputOpen = status.isOpen }
        if status.isOpen { startupAudienceOpenFailed = false }
        let warning = OperatorSafety.audienceOutputWarning(status: status, startupOpenFailed: startupAudienceOpenFailed)
        if warning != audienceOutputWarning { audienceOutputWarning = warning }
        refreshActiveScreenOutputs()
    }

    // ProPresenter F1–F7 Clear Group & Screen Actions
    public func clearAllLayers() {
        clearLayers(UInt32(PREZENT_LAYER_ALL.rawValue))
        stopAudio()
    }

    public func clearSlideLayer() {
        clearLayers(UInt32(PREZENT_LAYER_SLIDE.rawValue))
    }

    public func clearMediaLayer() {
        clearLayers(UInt32(PREZENT_LAYER_MEDIA.rawValue | PREZENT_LAYER_VIDEO_INPUT.rawValue))
    }

    public func clearPropsLayer() {
        clearLayers(UInt32(PREZENT_LAYER_PROPS.rawValue))
        refreshPhase2Controls()
    }

    public func clearAudioLayer() {
        stopAudio()
    }

    public func clearMessageLayer() {
        clearMessage()
        clearLayers(UInt32(PREZENT_LAYER_MESSAGES.rawValue))
    }

    public func clearAnnouncementsLayer() {
        setAnnouncementText("")
        clearLayers(UInt32(PREZENT_LAYER_ANNOUNCEMENTS.rawValue))
    }

    public func clearToLogo() {
        clearLayers(UInt32(PREZENT_LAYER_ALL.rawValue))
        if let core {
            _ = prezent_set_logo(core, true)
            syncSnapshot()
            presentGPUFrame()
        }
    }

    public func setStageOnlyMode(_ enabled: Bool) {
        guard let core else { return }
        if prezent_set_stage_only_mode(core, enabled) == PREZENT_OK {
            syncSnapshot()
            presentGPUFrame()
        }
    }

    public func toggleStageOutput() {
        toggleStageServer()
    }

    public func openSettings(tab: PrezentSettingsTab = .general) {
        selectedSettingsTab = tab
        showSettingsSheet = true
    }

    /// Whether the running renderer really implements a PREZENT_RENDER_CAP_* feature.
    public func rendererSupports(_ capability: UInt32) -> Bool {
        rendererCapabilities & capability != 0
    }

    public var canStreamRtmp: Bool { rendererSupports(UInt32(PREZENT_RENDER_CAP_RTMP_STREAM)) }
    public var canRecordProgram: Bool { rendererSupports(UInt32(PREZENT_RENDER_CAP_PROGRAM_RECORDING)) }
    public var canUseLiveCamera: Bool { rendererSupports(UInt32(PREZENT_RENDER_CAP_LIVE_CAMERA)) }
    public var canPlayAudio: Bool { rendererSupports(UInt32(PREZENT_RENDER_CAP_AUDIO_PLAYBACK)) }

    /// Tooltip for a control that is disabled because the renderer does not implement it.
    public func unavailableReason(_ feature: String) -> String {
        rendererCapabilities == 0 && !rendererWarning.isEmpty
            ? "\(feature) is unavailable until the graphics engine has started."
            : "\(feature) is not available in this version of Prezent on this Mac."
    }

    public func toggleCaptureFromSettings() {
        if captureDestination == "rtmp" && !canStreamRtmp && !productionStatus.isStreamingRtmp {
            // Never "start" a stream nothing implements; a running recording can still be stopped.
            if productionStatus.isRecording {
                toggleProgramRecording()
            } else {
                operatorNotice = unavailableReason("RTMP streaming") + " Nothing was started — record to disk instead."
            }
            return
        }
        if captureDestination == "rtmp" {
            let fullUrl = captureRtmpKey.isEmpty ? captureRtmpUrl : "\(captureRtmpUrl)/\(captureRtmpKey)"
            toggleRtmpStream(url: fullUrl)
            if captureSaveLocalCopy && productionStatus.isStreamingRtmp && !productionStatus.isRecording {
                toggleProgramRecording()
            } else if !productionStatus.isStreamingRtmp && productionStatus.isRecording {
                toggleProgramRecording()
            }
        } else {
            toggleProgramRecording()
        }
    }

    public func sendTestOsc(address: String = "/prezent/cue", value: Int32 = 1) {
        _ = prezent_send_osc_int(oscTargetHost, UInt16(clamping: oscTargetPort), address, value)
        statusBanner = "Sent OSC \(address)=\(value) → \(oscTargetHost):\(oscTargetPort)"
    }

    public func sendTestDmx(channel: UInt16 = 1, value: UInt8 = 255) {
        _ = prezent_send_artnet_dmx_channel(dmxTargetHost, UInt16(clamping: dmxUniverse), channel, value)
        statusBanner = "Sent Art-Net DMX U\(dmxUniverse) Ch \(channel)=\(value) → \(dmxTargetHost)"
    }

    public func buildPcoLoginUrl() -> String {
        guard !pcoClientId.isEmpty else {
            pcoStatusMessage = "Enter your Planning Center OAuth Client ID first."
            return ""
        }
        var buf = [CChar](repeating: 0, count: 1024)
        let st = prezent_build_pco_oauth_url(
            pcoClientId,
            "prezent://pco-callback",
            "prezent_pkce_challenge",
            "prezent_state",
            &buf,
            buf.count
        )
        if st == PREZENT_OK {
            let url = String(cString: buf)
            pcoStatusMessage = "OAuth PKCE URL ready"
            return url
        }
        pcoStatusMessage = "Failed to build PCO OAuth URL."
        return ""
    }

    public func lookLayerEnabled(lookId: String, screenId: String, flag: UInt32) -> Bool {
        let key = "\(lookId)_\(screenId)"
        let mask = lookLayerMatrix[key] ?? 0xEF
        return (mask & flag) != 0
    }

    public func toggleLookLayer(lookId: String, screenId: String, flag: UInt32) {
        let key = "\(lookId)_\(screenId)"
        let current = lookLayerMatrix[key] ?? 0xEF
        lookLayerMatrix[key] = (current & flag) != 0 ? (current & ~flag) : (current | flag)
    }

    public func autoMapAudioRouting() {
        var m: [String: Bool] = [:]
        for ch in 1...max(1, audioChannelCount) {
            m["\(ch)_\(ch)"] = true
        }
        audioRoutingMatrix = m
    }

    public func clearAudioRouting() {
        audioRoutingMatrix = [:]
    }

    // Phase 2 Show Control actions
    public func setActivePreviewScreen(_ screenId: String) {
        guard let core else { return }
        if prezent_set_active_preview_screen(core, screenId) == PREZENT_OK {
            activePreviewScreenId = screenId
            refreshScreenWarp(for: screenId)
            syncSnapshot()
            presentGPUFrame()
        }
    }

    public func setActiveLook(_ lookId: String) {
        guard let core else { return }
        if prezent_set_active_look(core, lookId) == PREZENT_OK {
            refreshPhase2Controls()
            syncSnapshot()
            presentGPUFrame()
        }
    }

    public func setMaskEnabled(_ enabled: Bool) {
        guard let core else { return }
        if prezent_set_mask_enabled(core, enabled) == PREZENT_OK {
            isMaskEnabled = enabled
            syncSnapshot()
            presentGPUFrame()
        }
    }

    public func setAnnouncementText(_ text: String) {
        guard let core else { return }
        _ = prezent_set_announcement_text(core, text)
        syncSnapshot()
        presentGPUFrame()
    }

    public func controlTimer(_ timerId: String, state: PrezentTimerState) {
        guard let core else { return }
        _ = prezent_timer_control(core, timerId, state)
        refreshTimers()
        presentGPUFrame()
    }

    public func resetTimer(_ timerId: String) {
        guard let core else { return }
        _ = prezent_timer_reset(core, timerId, -1)
        refreshTimers()
        presentGPUFrame()
    }

    public func setPropActive(_ propId: String, active: Bool) {
        guard let core else { return }
        _ = prezent_set_prop_active(core, propId, active)
        refreshPhase2Controls()
        syncSnapshot()
        presentGPUFrame()
    }

    public func fireMessage(_ text: String, autoClearSeconds: Int32) {
        guard let core else { return }
        _ = prezent_fire_message(core, text, autoClearSeconds)
        syncSnapshot()
        presentGPUFrame()
    }

    public func clearMessage() {
        guard let core else { return }
        _ = prezent_clear_message(core)
        syncSnapshot()
        presentGPUFrame()
    }

    public func setStageMessage(_ msg: String) {
        guard let core else { return }
        _ = prezent_set_stage_message(core, msg)
    }

    public func toggleStageServer() {
        guard core != nil, !stageServerBusy else { return }
        let stopping = stageServerRunning
        stageServerBusy = true
        Task { @MainActor [weak self] in
            // Off the main thread: stopping joins the listener thread and can take a few hundred ms.
            let result = await self?.runCoreJob { ptr -> (ok: Bool, port: UInt16, token: String, host: String) in
                if stopping {
                    return (prezent_stop_stage_server(ptr) == PREZENT_OK, 0, "", "")
                }
                var bound: UInt16 = 0
                guard prezent_start_stage_server(ptr, 50050, &bound) == PREZENT_OK else { return (false, 0, "", "") }
                var tokenBuf = [CChar](repeating: 0, count: 256)
                _ = prezent_get_remote_access_token(ptr, &tokenBuf, tokenBuf.count)
                return (true, bound, String(cString: tokenBuf), EngineStore.primaryLanAddress())
            }
            guard let self else { return }
            self.stageServerBusy = false
            guard let result else { return }
            if stopping {
                if result.ok {
                    self.stageServerRunning = false
                    self.isStageOutputEnabled = false
                    self.stageServerPort = 0
                    self.firewallDiagnosis = .unchecked
                } else {
                    self.operatorNotice = "The LAN stage / remote server could not be stopped."
                }
            } else if result.ok {
                self.stageServerRunning = true
                self.isStageOutputEnabled = true
                self.stageServerPort = result.port
                self.stageServerHost = result.host
                self.remoteAccessToken = result.token
                self.refreshFirewallStatus()
            } else {
                self.stageServerRunning = false
                self.isStageOutputEnabled = false
                self.firewallDiagnosis = .unchecked
                self.operatorNotice = "The LAN stage / remote server could not be started (is the port in use by another copy of Prezent?)."
            }
        }
    }

    public func refreshFirewallStatus() {
        guard stageServerRunning else {
            firewallDiagnosis = .unchecked
            return
        }
        guard !isCheckingFirewall else { return }
        let host = stageServerHost
        let port = stageServerPort
        isCheckingFirewall = true
        Task { @MainActor [weak self] in
            let diag = await LocalFirewallManager.inspect(lanHost: host, port: port)
            guard let self else { return }
            self.isCheckingFirewall = false
            guard self.stageServerRunning else {
                self.firewallDiagnosis = .unchecked
                return
            }
            self.firewallDiagnosis = diag
        }
    }

    public func fixFirewallForPhoneRemote() {
        guard stageServerRunning, !isFixingFirewall else { return }
        let diag = firewallDiagnosis
        isFixingFirewall = true
        Task { @MainActor [weak self] in
            let result = await LocalFirewallManager.applyFix(for: diag)
            guard let self else { return }
            self.isFixingFirewall = false
            switch result {
            case .applied:
                self.statusBanner = "Updated macOS Firewall to allow Prezent Phone Remote."
                self.refreshFirewallStatus()
            case .cancelled:
                self.statusBanner = "macOS Firewall update cancelled."
            case .failed(let msg):
                self.operatorNotice = "Could not update macOS Firewall automatically: \(msg)"
                self.refreshFirewallStatus()
            }
        }
    }

    public func openSystemFirewallSettings() {
        LocalFirewallManager.openSystemFirewallSettings()
    }

    public var stageDisplayURL: String {
        OperatorSafety.stageDisplayURL(host: stageServerHost.isEmpty ? "localhost" : stageServerHost, port: stageServerPort)
    }

    public var musicianChordsURL: String {
        "\(stageDisplayURL)?mode=chords"
    }

    public var liveCaptionsURL: String {
        let host = stageServerHost.isEmpty ? "localhost" : stageServerHost
        return "http://\(host):\(stageServerPort)/captions"
    }

    /// Full phone-remote link including the access code; empty until the server is running and the code is known.
    public var remoteControlURL: String {
        guard stageServerRunning, !remoteAccessToken.isEmpty else { return "" }
        return OperatorSafety.remoteControlURL(
            host: stageServerHost.isEmpty ? "localhost" : stageServerHost,
            port: stageServerPort,
            token: remoteAccessToken
        )
    }

    public func copyToClipboard(_ text: String) {
        guard !text.isEmpty else { return }
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(text, forType: .string)
    }

    /// Asks first: a new code immediately locks out every phone / Companion remote using the old one.
    public func confirmAndRegenerateRemoteAccessToken() {
        guard core != nil, !stageServerBusy else { return }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Generate a new remote access code?"
        alert.informativeText = "Every phone remote and Stream Deck / Companion connection using the current code will be disconnected and must be given the new link."
        alert.addButton(withTitle: "Cancel")
        alert.addButton(withTitle: "Generate New Code")
        guard alert.runModal() == .alertSecondButtonReturn else { return }
        stageServerBusy = true
        Task { @MainActor [weak self] in
            let token = await self?.runCoreJob { ptr -> String in
                var buf = [CChar](repeating: 0, count: 256)
                guard prezent_regenerate_remote_access_token(ptr, &buf, buf.count) == PREZENT_OK else { return "" }
                return String(cString: buf)
            }
            guard let self else { return }
            self.stageServerBusy = false
            if let token, !token.isEmpty {
                self.remoteAccessToken = token
            } else {
                self.operatorNotice = "A new remote access code could not be generated; the previous code is still in effect."
            }
        }
    }

    /// First non-loopback IPv4 address of an active interface, for links typed into a phone.
    nonisolated static func primaryLanAddress() -> String {
        var list: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&list) == 0, let first = list else { return "" }
        defer { freeifaddrs(list) }
        var fallback = ""
        var cursor: UnsafeMutablePointer<ifaddrs>? = first
        while let entry = cursor {
            defer { cursor = entry.pointee.ifa_next }
            let flags = Int32(entry.pointee.ifa_flags)
            guard let addr = entry.pointee.ifa_addr, addr.pointee.sa_family == sa_family_t(AF_INET),
                  flags & IFF_UP != 0, flags & IFF_RUNNING != 0, flags & IFF_LOOPBACK == 0 else { continue }
            var host = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            guard getnameinfo(addr, socklen_t(addr.pointee.sa_len), &host, socklen_t(host.count), nil, 0, NI_NUMERICHOST) == 0 else { continue }
            let ip = String(cString: host)
            // Prefer built-in Ethernet / Wi-Fi (en*) over VPN and virtual interfaces.
            if String(cString: entry.pointee.ifa_name).hasPrefix("en") { return ip }
            if fallback.isEmpty { fallback = ip }
        }
        return fallback
    }

    /// Runs blocking core work off the main actor and counts it, so quitting never frees the
    /// engine underneath a job that is still inside it (see shutDownForTermination).
    private func runCoreJob<T: Sendable>(_ work: @escaping @Sendable (OpaquePointer) -> T) async -> T? {
        guard let core, !didShutDown else { return nil }
        let coreAddr = UInt(bitPattern: core)
        let jobs = coreJobs
        jobs.enter()
        return await Task.detached(priority: .userInitiated) { () -> T? in
            // Left on this thread the moment the core call returns: shutdown may be blocking the
            // main thread, so it cannot wait for main-actor code to report the job as finished.
            defer { jobs.leave() }
            guard let ptr = OpaquePointer(bitPattern: coreAddr) else { return nil }
            return work(ptr)
        }.value
    }

    /// Reports how an import / export ended. A "successful" result that left content out is never
    /// shown as a plain success (see OperatorSafety.importOutcome).
    @discardableResult
    private func reportImportResult(what: String, ok: Bool, message: String, warningsCount: Int = 0, itemsImported: Int? = nil) -> String {
        let outcome = OperatorSafety.importOutcome(ok: ok, message: message, warningsCount: warningsCount, itemsImported: itemsImported)
        let text = OperatorSafety.importNotice(what: what, outcome: outcome, message: message, warningsCount: warningsCount)
        statusBanner = text
        operatorNotice = text
        return text
    }

    // Phase 3 Slide Navigation, Macros, Audio & Broadcast controls
    public func nextSlide() {
        guard let core else { return }
        if prezent_next_slide(core) == PREZENT_OK {
            refreshPhase2Controls()
            refreshPhase3Controls()
            syncSnapshot()
            presentGPUFrame()
        }
    }

    public func previousSlide() {
        guard let core else { return }
        if prezent_previous_slide(core) == PREZENT_OK {
            refreshPhase2Controls()
            refreshPhase3Controls()
            syncSnapshot()
            presentGPUFrame()
        }
    }

    public func triggerMacro(_ macroId: String) {
        guard let core else { return }
        if prezent_trigger_macro(core, macroId) == PREZENT_OK {
            refreshPhase2Controls()
            refreshPhase3Controls()
            syncSnapshot()
            presentGPUFrame()
        }
    }

    public func attachMacroToSlide(itemId: String, slideIndex: Int, macroId: String) {
        guard let core else { return }
        _ = prezent_attach_macro_to_slide(core, itemId, Int32(slideIndex), macroId)
        statusBanner = "Attached macro to slide #\(slideIndex + 1)"
    }

    public func addAudioTrack(title: String, filePath: String, busId: String, loopEnabled: Bool = false) {
        guard let core else { return }
        var idBuf = [CChar](repeating: 0, count: 64)
        if prezent_add_audio_track(core, title, filePath, busId, loopEnabled, &idBuf, idBuf.count) == PREZENT_OK {
            refreshPhase3Controls()
        }
    }

    public func playAudioTrack(_ trackId: String) {
        guard let core else { return }
        if prezent_play_audio_track(core, trackId) == PREZENT_OK {
            refreshPhase3Controls()
            presentGPUFrame()
        }
    }

    public func stopAudio() {
        guard let core else { return }
        _ = prezent_stop_audio(core)
        refreshPhase3Controls()
        presentGPUFrame()
    }

    public func toggleNdiOutput(sourceName: String = "Prezent Output") {
        guard let core else { return }
        refreshPhase3Controls()   // toggle from the core's state, not a stale copy
        let target = !broadcastStatus.ndiSenderActive
        let rc = prezent_set_ndi_enabled(core, target, sourceName)
        if rc != PREZENT_OK && target {
            statusBanner = "NDI runtime not detected — install free NDI Tools Runtime to stream NDI."
        }
        refreshPhase3Controls()
        presentGPUFrame()
    }

    public func toggleLiveVideoInput() {
        guard let core else { return }
        refreshPhase3Controls()   // toggle from the core's state, not a stale copy
        _ = prezent_set_live_video_input_enabled(core, !broadcastStatus.liveVideoInputEnabled)
        refreshPhase3Controls()
        syncSnapshot()
        presentGPUFrame()
    }

    // Phase 4: Ecosystem Formats, .pztpkg Bundles, CCLI Reporting, PCO Sync & BYOK Bible APIs
    // Streaming multi-GB .pptx and .pztpkg operations run off @MainActor (ShowEngine releases mu_ during disk I/O!)
    public func importEcosystemFile(path: String, insertAt slot: Int? = nil) {
        guard core != nil else { return }
        let fileName = URL(fileURLWithPath: path).lastPathComponent
        beginMediaJob()
        statusBanner = "Importing \(fileName)…"
        Task { @MainActor [weak self] in
            let result = await self?.runCoreJob { ptr -> PrezentFormatImportResult in
                var res = PrezentFormatImportResult()
                _ = prezent_import_format_file(ptr, path, &res)
                return res
            }
            guard let self else { return }
            self.endMediaJob()
            guard let finalRes = result else { return }
            let msg = self.cTupleToString(finalRes.message, capacity: 256)
            self.reportImportResult(what: "Import of “\(fileName)”", ok: finalRes.ok != 0, message: msg, itemsImported: Int(finalRes.items_imported))
            if finalRes.ok != 0 {
                self.refreshLibrary()
                let firstId = self.cTupleToString(finalRes.first_item_id, capacity: 64)
                if !firstId.isEmpty {
                    self.addLibraryItemToSchedule(firstId, at: slot ?? -1)
                    self.selectScheduleItem(firstId)
                }
            }
        }
    }

    public func exportServiceBundle(to path: String, includeMedia: Bool = true) {
        guard core != nil else { return }
        let fileName = URL(fileURLWithPath: path).lastPathComponent
        beginMediaJob()
        statusBanner = "Streaming ZIP64 service bundle to \(fileName)…"
        Task { @MainActor [weak self] in
            let result = await self?.runCoreJob { ptr -> PrezentBundleResult in
                var res = PrezentBundleResult()
                _ = prezent_export_pztpkg(ptr, path, includeMedia, &res)
                return res
            }
            guard let self else { return }
            self.endMediaJob()
            guard let finalRes = result else { return }
            // A bundle that silently lacks media is found out on Sunday morning on another machine.
            self.reportImportResult(
                what: "Export of service bundle “\(fileName)”",
                ok: finalRes.ok != 0,
                message: self.cTupleToString(finalRes.message, capacity: 256)
            )
        }
    }

    public func importServiceBundle(from path: String) {
        guard let core else { return }
        // Bundle media must outlive the session: the system temp directory is purged by macOS.
        // One folder per import, so two bundles carrying the same file name cannot overwrite each other.
        var dirBuf = [CChar](repeating: 0, count: 2048)
        let storageDir = prezent_get_media_storage_dir(core, &dirBuf, dirBuf.count) == PREZENT_OK ? String(cString: dirBuf) : ""
        guard !storageDir.isEmpty else {
            operatorNotice = "Service bundle not imported: Prezent has no durable media folder to unpack it into."
            return
        }
        let mediaDir = URL(fileURLWithPath: storageDir, isDirectory: true)
            .appendingPathComponent("Bundles", isDirectory: true)
            .appendingPathComponent(OperatorSafety.bundleMediaFolderName(bundlePath: path, date: Date()), isDirectory: true)
            .path
        let fileName = URL(fileURLWithPath: path).lastPathComponent
        beginMediaJob()
        statusBanner = "Unpacking ZIP64 service bundle \(fileName)…"
        Task { @MainActor [weak self] in
            let result = await self?.runCoreJob { ptr -> PrezentBundleResult in
                var res = PrezentBundleResult()
                _ = prezent_import_pztpkg(ptr, path, mediaDir, &res)
                return res
            }
            guard let self else { return }
            self.endMediaJob()
            guard let finalRes = result else { return }
            self.reportImportResult(
                what: "Import of service bundle “\(fileName)”",
                ok: finalRes.ok != 0,
                message: self.cTupleToString(finalRes.message, capacity: 256),
                itemsImported: Int(finalRes.items_count)
            )
            if finalRes.ok != 0 {
                self.refreshLibrary()
                self.refreshSchedule()
            }
        }
    }

    // MARK: - Full Configuration Backups (.pztbackup) & Portable Schedule Files (.pztsched / .pztpkg)

    public struct BackupSummaryModel: Equatable, Sendable {
        public let ok: Bool
        public let includesMedia: Bool
        public let itemsCount: Int
        public let schedulesCount: Int
        public let screensCount: Int
        public let themesCount: Int
        public let macrosCount: Int
        public let mediaFilesCount: Int
        public let totalBytes: UInt64
        public let createdAt: String
        public let message: String

        public var formattedSize: String {
            ByteCountFormatter.string(fromByteCount: Int64(min(totalBytes, UInt64(Int64.max))), countStyle: .file)
        }
    }

    private struct BackupUiPreferencesPayload: Codable {
        var platform: String = "macos"
        var appearanceMode: String?
        var lowLightDimLevel: Double?
        var lowLightWarmFilter: Bool?
        var preventSleepWhileOpen: Bool?
        var slideTransitionMs: Int?
        var advanceScheduleAfterGoLive: Bool?
        var showLiveScreenOnStartup: Bool?
        var lockBackgroundDuringTransition: Bool?
        var normalizeTextSizeAcrossSlides: Bool?
        var autoCapitalizeFirstWord: Bool?
        var autoCapitalizeWorshipWords: String?
        var showVerseChorusLabelOnScreen: Bool?
        var showHouseOfWorship: Bool?
        var enableCopyrightDisplay: Bool?
        var ccliLicenseNumber: String?
        var copyrightSlideTarget: String?
        var bibleAbbreviateBookNames: Bool?
        var bibleShowCompletePassage: Bool?
        var bibleShowReferenceOnly: Bool?
        var bibleMinFontSize: Int?
        var bibleShowVerseNumbers: Bool?
        var bibleBreakOnNewVerse: Bool?
        var bibleReferenceMode: String?
        var bibleParallelTranslation: String?
        var bgScalingMode: String?
        var fgScalingMode: String?
        var defaultImageLayer: String?
        var defaultVideoPlayback: String?
        var defaultAudioPlayback: String?
        var manageMediaAutomatically: Bool?
        var audioChannelCount: Int?
        var audioMainOutputDelayMs: Int?
        var audioSdiNdiEnabled: Bool?
        var audioInspectorListenOnMain: Bool?
        var audioInputMode: String?
        var audioInputDelayMs: Int?
        var alphaKeyMode: String?
        var pcoClientId: String?
        var captureRtmpUrl: String?
        var audienceDisplayID: UInt32?
        var groupLabels: [GroupLabelModel]?
        var keyMappings: [KeyMappingEntry]?
    }

    public func exportUiPreferencesJson() -> String {
        let payload = BackupUiPreferencesPayload(
            platform: "macos",
            appearanceMode: appearanceMode.rawValue,
            lowLightDimLevel: lowLightDimLevel,
            lowLightWarmFilter: lowLightWarmFilter,
            preventSleepWhileOpen: preventSleepWhileOpen,
            slideTransitionMs: slideTransitionMs,
            advanceScheduleAfterGoLive: advanceScheduleAfterGoLive,
            showLiveScreenOnStartup: showLiveScreenOnStartup,
            lockBackgroundDuringTransition: lockBackgroundDuringTransition,
            normalizeTextSizeAcrossSlides: normalizeTextSizeAcrossSlides,
            autoCapitalizeFirstWord: autoCapitalizeFirstWord,
            autoCapitalizeWorshipWords: autoCapitalizeWorshipWords,
            showVerseChorusLabelOnScreen: showVerseChorusLabelOnScreen,
            showHouseOfWorship: showHouseOfWorshipIntegrations,
            enableCopyrightDisplay: enableCopyrightDisplay,
            ccliLicenseNumber: ccliLicenseNumber,
            copyrightSlideTarget: copyrightSlideTarget,
            bibleAbbreviateBookNames: bibleAbbreviateBookNames,
            bibleShowCompletePassage: bibleShowCompletePassage,
            bibleShowReferenceOnly: bibleShowReferenceOnly,
            bibleMinFontSize: bibleMinFontSize,
            bibleShowVerseNumbers: bibleShowVerseNumbers,
            bibleBreakOnNewVerse: bibleBreakOnNewVerse,
            bibleReferenceMode: bibleReferenceMode,
            bibleParallelTranslation: bibleParallelTranslation,
            bgScalingMode: bgScalingMode,
            fgScalingMode: fgScalingMode,
            defaultImageLayer: defaultImageLayer,
            defaultVideoPlayback: defaultVideoPlayback,
            defaultAudioPlayback: defaultAudioPlayback,
            manageMediaAutomatically: manageMediaAutomatically,
            audioChannelCount: audioChannelCount,
            audioMainOutputDelayMs: audioMainOutputDelayMs,
            audioSdiNdiEnabled: audioSdiNdiEnabled,
            audioInspectorListenOnMain: audioInspectorListenOnMain,
            audioInputMode: audioInputMode,
            audioInputDelayMs: audioInputDelayMs,
            alphaKeyMode: alphaKeyMode,
            pcoClientId: pcoClientId,
            captureRtmpUrl: captureRtmpUrl,
            audienceDisplayID: audienceDisplayID,
            groupLabels: groupLabels,
            keyMappings: keyMappings
        )
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        guard let data = try? encoder.encode(payload),
              let str = String(data: data, encoding: .utf8) else {
            return "{}"
        }
        return str
    }

    public func applyUiPreferencesJson(_ json: String) {
        let trimmed = json.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty,
              let data = trimmed.data(using: .utf8),
              let p = try? JSONDecoder().decode(BackupUiPreferencesPayload.self, from: data) else {
            return
        }
        if let m = p.appearanceMode, let mode = PrezentAppearanceMode(rawValue: m) { setAppearanceMode(mode) }
        if let v = p.lowLightDimLevel { lowLightDimLevel = min(max(v, 0.15), 0.78) }
        if let v = p.lowLightWarmFilter { lowLightWarmFilter = v }
        if let v = p.preventSleepWhileOpen { preventSleepWhileOpen = v }
        if let v = p.slideTransitionMs { slideTransitionMs = min(max(v, 0), 5000) }
        if let v = p.advanceScheduleAfterGoLive { advanceScheduleAfterGoLive = v }
        if let v = p.showLiveScreenOnStartup { showLiveScreenOnStartup = v }
        if let v = p.lockBackgroundDuringTransition { lockBackgroundDuringTransition = v }
        if let v = p.normalizeTextSizeAcrossSlides { normalizeTextSizeAcrossSlides = v }
        if let v = p.autoCapitalizeFirstWord { autoCapitalizeFirstWord = v }
        if let v = p.autoCapitalizeWorshipWords { autoCapitalizeWorshipWords = v }
        if let v = p.showVerseChorusLabelOnScreen { showVerseChorusLabelOnScreen = v }
        if let v = p.showHouseOfWorship { showHouseOfWorshipIntegrations = v }
        if let v = p.enableCopyrightDisplay { enableCopyrightDisplay = v }
        if let v = p.ccliLicenseNumber { ccliLicenseNumber = v }
        if let v = p.copyrightSlideTarget { copyrightSlideTarget = v }
        if let v = p.bibleAbbreviateBookNames { bibleAbbreviateBookNames = v }
        if let v = p.bibleShowCompletePassage { bibleShowCompletePassage = v }
        if let v = p.bibleShowReferenceOnly { bibleShowReferenceOnly = v }
        if let v = p.bibleMinFontSize { bibleMinFontSize = v }
        if let v = p.bibleShowVerseNumbers { bibleShowVerseNumbers = v }
        if let v = p.bibleBreakOnNewVerse { bibleBreakOnNewVerse = v }
        if let v = p.bibleReferenceMode { bibleReferenceMode = v }
        if let v = p.bibleParallelTranslation { bibleParallelTranslation = v }
        if let v = p.bgScalingMode { bgScalingMode = v }
        if let v = p.fgScalingMode { fgScalingMode = v }
        if let v = p.defaultImageLayer { defaultImageLayer = v }
        if let v = p.defaultVideoPlayback { defaultVideoPlayback = v }
        if let v = p.defaultAudioPlayback { defaultAudioPlayback = v }
        if let v = p.manageMediaAutomatically { manageMediaAutomatically = v }
        if let v = p.audioChannelCount { audioChannelCount = OperatorSafety.clampedAudioChannelCount(v) }
        if let v = p.audioMainOutputDelayMs { audioMainOutputDelayMs = v }
        if let v = p.audioSdiNdiEnabled { audioSdiNdiEnabled = v }
        if let v = p.audioInspectorListenOnMain { audioInspectorListenOnMain = v }
        if let v = p.audioInputMode { audioInputMode = v }
        if let v = p.audioInputDelayMs { audioInputDelayMs = v }
        if let v = p.alphaKeyMode { alphaKeyMode = v }
        if let v = p.pcoClientId { pcoClientId = v }
        if let v = p.captureRtmpUrl { captureRtmpUrl = v }
        if let v = p.audienceDisplayID { audienceDisplayID = v }
        if let v = p.groupLabels, !v.isEmpty { groupLabels = v }
        if let v = p.keyMappings, !v.isEmpty { keyMappings = v }
    }

    private func mapBackupResult(_ r: PrezentBackupResult) -> BackupSummaryModel {
        BackupSummaryModel(
            ok: r.ok != 0,
            includesMedia: r.includes_media != 0,
            itemsCount: Int(r.items_count),
            schedulesCount: Int(r.schedules_count),
            screensCount: Int(r.screens_count),
            themesCount: Int(r.themes_count),
            macrosCount: Int(r.macros_count),
            mediaFilesCount: Int(r.media_files_count),
            totalBytes: r.total_bytes,
            createdAt: cTupleToString(r.created_at, capacity: 64),
            message: cTupleToString(r.message, capacity: 256)
        )
    }

    public func inspectBackup(at path: String) -> BackupSummaryModel {
        var res = PrezentBackupResult()
        _ = prezent_inspect_backup(path, &res)
        return mapBackupResult(res)
    }

    public func createFullBackup(to path: String, includeMedia: Bool = false) {
        guard core != nil else { return }
        let fileName = URL(fileURLWithPath: path).lastPathComponent
        let prefsJson = exportUiPreferencesJson()
        let startedAt = CFAbsoluteTimeGetCurrent()
        isBackupInProgress = true
        beginMediaJob()
        statusBanner = "Creating full configuration backup (\(fileName))…"

        Task { @MainActor [weak self] in
            let rawResult = await self?.runCoreJob { ptr -> PrezentBackupResult in
                var res = PrezentBackupResult()
                _ = prezent_create_backup(ptr, path, prefsJson, includeMedia, &res)
                return res
            }
            guard let self else { return }
            self.isBackupInProgress = false
            self.endMediaJob()
            guard let rawResult else { return }
            let summary = self.mapBackupResult(rawResult)
            let elapsedMs = max(1, Int(((CFAbsoluteTimeGetCurrent() - startedAt) * 1000.0).rounded()))
            if summary.ok {
                let desc = "\(summary.itemsCount) items · \(summary.screensCount) screens · \(summary.formattedSize) · \(elapsedMs) ms"
                self.lastBackupPath = path
                self.lastBackupSummary = "\(fileName) (\(desc))"
                self.statusBanner = "Backed up full configuration to \(fileName) (\(desc))"
                self.pendingNoticeRevealPath = path
                self.operatorNotice = "Full configuration backup saved to \(fileName) (\(desc))."
            } else {
                self.statusBanner = "Backup failed: \(summary.message)"
                self.operatorNotice = "Full configuration backup failed: \(summary.message)"
            }
        }
    }

    public func restoreFullBackup(from path: String) {
        guard let core else { return }
        var dirBuf = [CChar](repeating: 0, count: 2048)
        let mediaDir = prezent_get_media_storage_dir(core, &dirBuf, dirBuf.count) == PREZENT_OK ? String(cString: dirBuf) : ""
        let fileName = URL(fileURLWithPath: path).lastPathComponent
        let startedAt = CFAbsoluteTimeGetCurrent()
        isBackupInProgress = true
        beginMediaJob()
        statusBanner = "Restoring full configuration backup (\(fileName))…"

        Task { @MainActor [weak self] in
            let tuple = await self?.runCoreJob { ptr -> (PrezentBackupResult, String) in
                var res = PrezentBackupResult()
                var prefsBuf = [CChar](repeating: 0, count: 256 * 1024)
                _ = prezent_restore_backup(ptr, path, mediaDir.isEmpty ? nil : mediaDir, &prefsBuf, prefsBuf.count, &res)
                return (res, String(cString: prefsBuf))
            }
            guard let self else { return }
            self.isBackupInProgress = false
            self.endMediaJob()
            guard let (rawRes, restoredPrefs) = tuple else { return }
            let summary = self.mapBackupResult(rawRes)
            let elapsedMs = max(1, Int(((CFAbsoluteTimeGetCurrent() - startedAt) * 1000.0).rounded()))
            if summary.ok {
                if !restoredPrefs.isEmpty {
                    self.applyUiPreferencesJson(restoredPrefs)
                }
                self.currentScheduleFilePath = ""
                self.currentScheduleDisplayName = "Current Service"
                self.selectedItemId = ""
                self.selectedSlides = []
                self.refreshAll()
                self.refreshScreenWarp(for: self.activePreviewScreenId)
                self.refreshConnectedDisplays()
                self.refreshMidi()
                self.refreshBlackmagic()
                self.refreshCcliUsage()
                self.lookupScripture(allowAutoFetch: false)
                self.presentGPUFrame()
                self.statusBanner = "Restored backup “\(fileName)” in \(elapsedMs) ms (\(summary.itemsCount) items, \(summary.screensCount) screens)."
                self.operatorNotice = self.statusBanner
            } else {
                self.statusBanner = "Backup restore failed: \(summary.message)"
                self.operatorNotice = "Could not restore backup “\(fileName)”: \(summary.message)"
            }
        }
    }

    public func saveScheduleFile(to path: String, scheduleName: String? = nil, includeMedia: Bool = false) {
        guard core != nil else { return }
        let url = URL(fileURLWithPath: path)
        let fileName = url.lastPathComponent
        let nameToUse = scheduleName ?? url.deletingPathExtension().lastPathComponent
        let isBundle = url.pathExtension.lowercased() == "pztpkg"
        beginMediaJob()
        statusBanner = isBundle ? "Exporting schedule bundle \(fileName)…" : "Saving schedule \(fileName)…"

        Task { @MainActor [weak self] in
            let res = await self?.runCoreJob { ptr -> PrezentScheduleFileResult in
                var out = PrezentScheduleFileResult()
                _ = prezent_save_schedule_file(ptr, path, nameToUse, includeMedia, &out)
                return out
            }
            guard let self else { return }
            self.endMediaJob()
            guard let res else { return }
            let msg = self.cTupleToString(res.message, capacity: 256)
            if res.ok != 0 {
                if !isBundle {
                    self.currentScheduleFilePath = path
                    let savedName = self.cTupleToString(res.schedule_name, capacity: 128)
                    if !savedName.isEmpty { self.currentScheduleDisplayName = savedName }
                }
                self.statusBanner = msg
                self.pendingNoticeRevealPath = path
                self.operatorNotice = msg
            } else {
                self.statusBanner = "Save schedule failed: \(msg)"
                self.operatorNotice = "Could not save schedule “\(fileName)”: \(msg)"
            }
        }
    }

    public func loadScheduleFile(from path: String, replaceExisting: Bool) {
        guard let core else { return }
        var dirBuf = [CChar](repeating: 0, count: 2048)
        let mediaDir = prezent_get_media_storage_dir(core, &dirBuf, dirBuf.count) == PREZENT_OK ? String(cString: dirBuf) : ""
        let url = URL(fileURLWithPath: path)
        let fileName = url.lastPathComponent
        let isPztsched = url.pathExtension.lowercased() == "pztsched"
        beginMediaJob()
        statusBanner = (replaceExisting ? "Opening schedule " : "Importing schedule ") + fileName + "…"

        Task { @MainActor [weak self] in
            let res = await self?.runCoreJob { ptr -> PrezentScheduleFileResult in
                var out = PrezentScheduleFileResult()
                _ = prezent_load_schedule_file(ptr, path, mediaDir.isEmpty ? nil : mediaDir, replaceExisting, &out)
                return out
            }
            guard let self else { return }
            self.endMediaJob()
            guard let res else { return }
            let msg = self.cTupleToString(res.message, capacity: 256)
            if res.ok != 0 {
                if replaceExisting && isPztsched {
                    self.currentScheduleFilePath = path
                    let loadedName = self.cTupleToString(res.schedule_name, capacity: 128)
                    if !loadedName.isEmpty { self.currentScheduleDisplayName = loadedName }
                }
                self.refreshLibrary()
                self.refreshSchedule()
                if let first = self.scheduleItems.first {
                    self.selectScheduleItem(first.itemId)
                }
                self.statusBanner = msg
            } else {
                self.statusBanner = "Schedule load failed: \(msg)"
                self.operatorNotice = "Could not load schedule “\(fileName)”: \(msg)"
            }
        }
    }

    public func openScheduleFile(from path: String) {
        loadScheduleFile(from: path, replaceExisting: true)
    }

    public func importScheduleFile(from path: String) {
        loadScheduleFile(from: path, replaceExisting: false)
    }

    public func clearSchedule() {
        guard let core else { return }
        if prezent_clear_schedule(core) == PREZENT_OK {
            currentScheduleFilePath = ""
            refreshSchedule()
            selectedSlides = []
            selectedItemId = ""
            statusBanner = "Cleared active schedule."
        }
    }

    // Native macOS File Dialog helpers shared by File menu, Settings → Backups, and Schedule header
    public func saveCurrentScheduleOrPrompt() {
        if !currentScheduleFilePath.isEmpty {
            saveScheduleFile(to: currentScheduleFilePath, includeMedia: false)
        } else {
            promptSaveScheduleAs()
        }
    }

    public func promptSaveScheduleAs() {
        let panel = NSSavePanel()
        panel.title = "Save Schedule"
        panel.nameFieldStringValue = "\(sanitizedFilenameStem(currentScheduleDisplayName, fallback: "SundayService")).pztsched"
        if let schedType = UTType(filenameExtension: "pztsched") {
            panel.allowedContentTypes = [schedType]
        }
        panel.allowsOtherFileTypes = true
        if panel.runModal() == .OK, let url = panel.url {
            let finalPath = url.pathExtension.isEmpty ? url.path + ".pztsched" : url.path
            saveScheduleFile(to: finalPath, includeMedia: false)
        }
    }

    public func promptExportScheduleBundle() {
        let panel = NSSavePanel()
        panel.title = "Export Portable Schedule Bundle"
        panel.nameFieldStringValue = "\(sanitizedFilenameStem(currentScheduleDisplayName, fallback: "SundayService")).pztpkg"
        if let pkgType = UTType(filenameExtension: "pztpkg") {
            panel.allowedContentTypes = [pkgType]
        }
        panel.allowsOtherFileTypes = true
        if panel.runModal() == .OK, let url = panel.url {
            let finalPath = url.pathExtension.isEmpty ? url.path + ".pztpkg" : url.path
            saveScheduleFile(to: finalPath, includeMedia: true)
        }
    }

    public func promptOpenSchedule() {
        let panel = NSOpenPanel()
        panel.title = "Open Schedule (Replaces Current Schedule)"
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        let types = ["pztsched", "pztpkg"].compactMap { UTType(filenameExtension: $0) }
        if !types.isEmpty { panel.allowedContentTypes = types }
        if panel.runModal() == .OK, let url = panel.url {
            openScheduleFile(from: url.path)
        }
    }

    public func promptImportSchedule() {
        let panel = NSOpenPanel()
        panel.title = "Import Schedule (Append to Current Schedule)"
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        let types = ["pztsched", "pztpkg"].compactMap { UTType(filenameExtension: $0) }
        if !types.isEmpty { panel.allowedContentTypes = types }
        if panel.runModal() == .OK, let url = panel.url {
            importScheduleFile(from: url.path)
        }
    }

    public func promptCreateBackup(includeMedia: Bool? = nil) {
        let df = DateFormatter()
        df.dateFormat = "yyyy-MM-dd"
        let panel = NSSavePanel()
        panel.title = "Back Up Full Prezent Configuration"
        panel.nameFieldStringValue = "Prezent_Backup_\(df.string(from: Date())).pztbackup"
        if let bkType = UTType(filenameExtension: "pztbackup") {
            panel.allowedContentTypes = [bkType]
        }
        panel.allowsOtherFileTypes = true
        if panel.runModal() == .OK, let url = panel.url {
            let finalPath = url.pathExtension.isEmpty ? url.path + ".pztbackup" : url.path
            createFullBackup(to: finalPath, includeMedia: includeMedia ?? backupIncludeMedia)
        }
    }

    public func promptRestoreBackup(preselectedPath: String? = nil) {
        let chosenPath: String
        if let preselectedPath {
            chosenPath = preselectedPath
        } else {
            let panel = NSOpenPanel()
            panel.title = "Select Prezent Backup (.pztbackup) to Restore"
            panel.canChooseFiles = true
            panel.canChooseDirectories = false
            if let bkType = UTType(filenameExtension: "pztbackup") {
                panel.allowedContentTypes = [bkType]
            }
            guard panel.runModal() == .OK, let url = panel.url else { return }
            chosenPath = url.path
        }

        let info = inspectBackup(at: chosenPath)
        guard info.ok else {
            operatorNotice = "Invalid backup file: \(info.message)"
            return
        }

        let fileName = URL(fileURLWithPath: chosenPath).lastPathComponent
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Restore full configuration from “\(fileName)”?"
        let dateStr = info.createdAt.isEmpty ? "Unknown date" : info.createdAt.replacingOccurrences(of: "T", with: " ").replacingOccurrences(of: "Z", with: " UTC")
        let mediaNote = info.mediaFilesCount > 0 ? " · \(info.mediaFilesCount) media file(s)" : ""
        alert.informativeText =
            "Created: \(dateStr)\n" +
            "Contents: \(info.itemsCount) library items · \(info.schedulesCount) schedule(s) · \(info.screensCount) screen(s) · \(info.themesCount) theme(s) · \(info.macrosCount) macro(s)\(mediaNote) (\(info.formattedSize))\n\n" +
            "Restoring replaces your current Prezent library, screen geometry, looks, schedules, and settings immediately."
        alert.addButton(withTitle: "Restore Backup")
        alert.addButton(withTitle: "Cancel")
        if alert.runModal() == .alertFirstButtonReturn {
            restoreFullBackup(from: chosenPath)
        }
    }

    private func sanitizedFilenameStem(_ raw: String, fallback: String) -> String {
        let cleaned = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            .replacingOccurrences(of: "/", with: "-")
            .replacingOccurrences(of: ":", with: "-")
        return cleaned.isEmpty ? fallback : cleaned
    }

    public func refreshCcliUsage() {
        guard let core else { return }
        var buf = [PrezentCcliEntry](repeating: PrezentCcliEntry(), count: 128)
        let n = OperatorSafety.clampedCount(prezent_list_ccli_usage(core, &buf, Int32(buf.count)), capacity: buf.count)
        ccliEntries = (0..<n).map { i in
            let title = cTupleToString(buf[i].song_title, capacity: 256)
            let date = cTupleToString(buf[i].service_date, capacity: 16)
            return CcliUsageModel(
                id: "\(date)_\(title)_\(i)",
                songTitle: title,
                author: cTupleToString(buf[i].author, capacity: 128),
                ccliNumber: cTupleToString(buf[i].ccli_number, capacity: 32),
                serviceDate: date,
                displayCount: Int(buf[i].display_count)
            )
        }
    }

    public func exportCcliReport(to path: String, format: String = "csv") {
        guard core != nil else { return }
        let fileName = URL(fileURLWithPath: path).lastPathComponent
        beginMediaJob()
        statusBanner = "Exporting CCLI usage report (\(format.uppercased()))…"
        Task { @MainActor [weak self] in
            let rc = await self?.runCoreJob { ptr -> PrezentStatus in
                prezent_export_ccli_report(ptr, path, format)
            }
            guard let self else { return }
            self.endMediaJob()
            guard let rc else { return }
            if rc == PREZENT_OK {
                self.statusBanner = "Exported CCLI usage report (\(format.uppercased())) to \(fileName)"
            } else {
                self.statusBanner = "Failed to export CCLI report."
                self.operatorNotice = "CCLI report could not be written to “\(fileName)”."
            }
        }
    }

    public var activeBibleTranslation: BibleTranslationModel? {
        bibleTranslations.first { $0.abbreviation.caseInsensitiveCompare(scriptureTranslation) == .orderedSame }
    }

    public func refreshBibleTranslations() {
        guard let core else { return }
        var buf = [PrezentBibleTranslationSummary](repeating: PrezentBibleTranslationSummary(), count: 64)
        let n = OperatorSafety.clampedCount(prezent_list_bible_translations(core, &buf, Int32(buf.count)), capacity: buf.count)
        bibleTranslations = (0..<n).map { i in
            let b = buf[i]
            return BibleTranslationModel(
                abbreviation: cTupleToString(b.abbreviation, capacity: 16),
                name: cTupleToString(b.name, capacity: 128),
                provider: cTupleToString(b.provider, capacity: 24),
                defaultApiBibleId: cTupleToString(b.default_api_bible_id, capacity: 64),
                copyrightNotice: cTupleToString(b.copyright_notice, capacity: 256),
                isPublicDomain: b.is_public_domain != 0,
                requiresApiKey: b.requires_api_key != 0,
                cachedVerseCount: Int(b.cached_verse_count)
            )
        }
    }

    public func fetchSelectedOnlineScripture() {
        guard let meta = activeBibleTranslation else { return }
        let trimmedQuery = scriptureQuery.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmedQuery.isEmpty else { return }
        switch meta.provider {
        case "nlt":
            let key = nltApiKey.trimmingCharacters(in: .whitespacesAndNewlines)
            fetchByokBiblePassage(
                provider: "nlt",
                apiKey: key.isEmpty ? "TEST" : key,
                bibleId: key.isEmpty ? "TEST" : key,
                abbrev: meta.abbreviation,
                query: trimmedQuery
            )
        case "esv":
            let key = esvApiKey.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !key.isEmpty else {
                statusBanner = "Enter your free Crossway ESV API key (api.esv.org) in Keys / Paste."
                return
            }
            fetchByokBiblePassage(provider: "esv", apiKey: key, bibleId: "esv", abbrev: meta.abbreviation, query: trimmedQuery)
        case "api_bible":
            let key = apiBibleKey.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !key.isEmpty else {
                statusBanner = "Enter your API.Bible key in Keys / Paste to fetch \(meta.abbreviation) live."
                return
            }
            let targetId = meta.defaultApiBibleId.isEmpty ? meta.abbreviation : meta.defaultApiBibleId
            fetchByokBiblePassage(provider: "api_bible", apiKey: key, bibleId: targetId, abbrev: meta.abbreviation, query: trimmedQuery)
        default:
            statusBanner = "\(meta.abbreviation) is an offline local translation."
        }
    }

    public func fetchByokBiblePassage(provider: String, apiKey: String, bibleId: String, abbrev: String, query: String) {
        guard core != nil else { return }
        let effectiveBibleId = (provider == "nlt") ? (apiKey.isEmpty ? "TEST" : apiKey) : bibleId
        var urlBuf = [CChar](repeating: 0, count: 1024)
        guard prezent_build_byok_bible_url(provider, effectiveBibleId, query, &urlBuf, urlBuf.count) == PREZENT_OK,
              let url = URL(string: String(cString: urlBuf)) else {
            statusBanner = "Invalid Bible API URL parameters for \(abbrev)."
            return
        }
        var req = URLRequest(url: url)
        req.timeoutInterval = 12
        if provider == "esv" {
            req.setValue("Token \(apiKey)", forHTTPHeaderField: "Authorization")
        } else if provider == "api_bible" {
            req.setValue(apiKey, forHTTPHeaderField: "api-key")
        }
        // Latest request wins: drop the previous fetch, and never let an old response touch the
        // search field the operator has kept typing in.
        scriptureFetchTask?.cancel()
        scriptureFetchGeneration += 1
        let generation = scriptureFetchGeneration
        let requestedQuery = scriptureQuery
        let requestedTranslation = scriptureTranslation
        scriptureFetchInProgress = true
        statusBanner = "Fetching \(query) (\(abbrev.uppercased())) via \(provider.uppercased())…"
        scriptureFetchTask = Task { @MainActor [weak self] in
            var outcome: (ok: Bool, message: String)?
            var failureText = ""
            do {
                let (data, response) = try await BoundedHTTPFetch.data(for: req, maxBytes: OperatorSafety.downloadBodyLimitBytes)
                if let http = response as? HTTPURLResponse, http.statusCode >= 400 {
                    failureText = "\(abbrev.uppercased()) API returned HTTP \(http.statusCode) — check API key in Keys / Paste."
                } else if let self {
                    // JSON parsing + SQLite caching happen in the core, off the main thread.
                    outcome = await self.runCoreJob { ptr -> (ok: Bool, message: String) in
                        let body = String(data: data, encoding: .utf8) ?? ""
                        var res = PrezentBibleImportResult()
                        _ = body.withCString { cstr in
                            prezent_ingest_byok_bible_json(ptr, provider, abbrev, cstr, body.utf8.count, &res)
                        }
                        let message = withUnsafePointer(to: res.message) {
                            $0.withMemoryRebound(to: CChar.self, capacity: 256) { String(cString: $0) }
                        }
                        return (res.ok != 0, message)
                    }
                }
            } catch {
                failureText = "\(abbrev.uppercased()) fetch error: \(error.localizedDescription)"
            }
            guard let self else { return }
            let isLatest = (generation == self.scriptureFetchGeneration)
            if isLatest { self.scriptureFetchInProgress = false }
            if let outcome, outcome.ok {
                self.refreshBibleTranslations()   // the passage is cached now, whoever asked for it
            }
            // Superseded, cancelled, or the operator moved on: leave the field and preview alone.
            guard isLatest, !Task.isCancelled,
                  self.scriptureQuery == requestedQuery, self.scriptureTranslation == requestedTranslation else { return }
            if let outcome {
                self.statusBanner = outcome.message
                if outcome.ok {
                    self.scriptureTranslation = abbrev.uppercased()
                    self.scriptureQuery = query
                    self.lookupScripture(allowAutoFetch: false)
                } else {
                    self.scripturePreviewText = outcome.message
                }
            } else if !failureText.isEmpty {
                self.statusBanner = failureText
                self.scripturePreviewText = failureText + " You can also paste or import the passage offline."
            }
        }
    }

    @discardableResult
    public func ingestScripturePaste(abbrev: String, referenceHint: String, rawText: String) -> Bool {
        guard let core else { return false }
        var res = PrezentBibleImportResult()
        _ = rawText.withCString { cstr in
            prezent_ingest_scripture_paste(core, abbrev, referenceHint, cstr, rawText.utf8.count, &res)
        }
        let msg = cTupleToString(res.message, capacity: 256)
        statusBanner = res.ok != 0 ? "Cached \(abbrev.uppercased()): \(msg)" : "Paste failed: \(msg)"
        if res.ok != 0 {
            refreshBibleTranslations()
            scriptureTranslation = abbrev.uppercased()
            let trimmedRef = referenceHint.trimmingCharacters(in: .whitespacesAndNewlines)
            if !trimmedRef.isEmpty { scriptureQuery = trimmedRef }
            lookupScripture(allowAutoFetch: false)
            return true
        }
        return false
    }

    // Phase 5: Edge Blend/Warp, Hardware Recording/RTMP, Live Captions, RTL/i18n & C ABI Plugins
    public func loadScreenWarp(for screenId: String) -> ScreenWarpModel {
        guard let core else { return .identity }
        var cfg = PrezentScreenWarpConfig()
        guard prezent_get_screen_warp(core, screenId, &cfg) == PREZENT_OK else {
            return .identity
        }
        return ScreenWarpModel(cConfig: cfg)
    }

    public func refreshScreenWarp(for screenId: String? = nil) {
        let sid = screenId ?? activePreviewScreenId
        let loaded = loadScreenWarp(for: sid)
        screenWarp = loaded
        blendLeft = loaded.blendLeft
        blendRight = loaded.blendRight
        screenWarpRevision &+= 1
    }

    public func applyScreenWarp(_ warp: ScreenWarpModel, for screenId: String? = nil) {
        guard let core else { return }
        let sid = screenId ?? activePreviewScreenId
        let sanitized = warp.sanitized()
        var cfg = sanitized.toCConfig(screenId: sid)
        if prezent_set_screen_warp(core, &cfg) == PREZENT_OK {
            if sid == activePreviewScreenId {
                screenWarp = sanitized
                blendLeft = sanitized.blendLeft
                blendRight = sanitized.blendRight
            }
            presentGPUFrame()
        }
    }

    public func applyEdgeBlend(left: Double, right: Double) {
        var next = loadScreenWarp(for: activePreviewScreenId)
        next.blendLeft = left
        next.blendRight = right
        applyScreenWarp(next, for: activePreviewScreenId)
    }

    public func resetScreenWarp(for screenId: String? = nil) {
        guard let core else { return }
        let sid = screenId ?? activePreviewScreenId
        _ = prezent_reset_screen_warp(core, sid)
        if sid == activePreviewScreenId {
            screenWarp = .identity
            blendLeft = 0.0
            blendRight = 0.0
            screenWarpRevision &+= 1
        }
        presentGPUFrame()
    }

    public func toggleProgramRecording(outputPath: String? = nil) {
        guard let core else { return }
        refreshPhase5Production()   // toggle from the core's state, not a stale copy
        let stopping = productionStatus.isRecording
        if stopping {
            recordingExpected = false
            _ = prezent_stop_program_recording(core)
            statusBanner = "Stopped local program recording."
        } else {
            guard canRecordProgram else {
                operatorNotice = unavailableReason("Program recording") + " Nothing is being recorded."
                return
            }
            let dest: String
            if let outputPath {
                dest = outputPath
            } else {
                // A new file per recording in ~/Movies/Prezent: the temp directory is purged by
                // macOS and a fixed name overwrote the previous service.
                guard let movies = FileManager.default.urls(for: .moviesDirectory, in: .userDomainMask).first else {
                    operatorNotice = "Recording not started: the Movies folder could not be located."
                    return
                }
                let folder = movies.appendingPathComponent("Prezent", isDirectory: true)
                do {
                    try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
                } catch {
                    operatorNotice = "Recording not started: could not create \(folder.path) (\(error.localizedDescription))."
                    return
                }
                dest = folder.appendingPathComponent(OperatorSafety.programRecordingFileName(date: Date())).path
            }
            // The recorder writes H.264 or HEVC MP4; say so rather than silently ignoring another choice.
            let useHevc = (captureCodec == "hevc")
            let bitrate = UInt32(max(500, min(100_000, captureBitrateKbps)))
            let rc = prezent_start_program_recording(core, dest, bitrate, useHevc)
            guard rc == PREZENT_OK else {
                operatorNotice = "Recording could not be started (error \(rc.rawValue))."
                refreshPhase5Production()
                return
            }
            lastRecordingPath = dest
            recordingExpected = true
            let codecNote = (captureCodec == "hevc" || captureCodec == "h264") ? "" : " (the selected codec is not available for disk recording; using H.264)"
            statusBanner = "Recording \(useHevc ? "HEVC" : "H.264") program to \(URL(fileURLWithPath: dest).lastPathComponent)"
            if !codecNote.isEmpty { operatorNotice = statusBanner + codecNote }
        }
        refreshPhase5Production()
        // The renderer starts / finalises its recorder when it next presents a frame; on a static
        // slide nothing else would trigger one.
        presentGPUFrame()
        if stopping {
            postRecordingNotice("Recording stopped — finalizing")
        }
    }

    /// The file the renderer really wrote: it never overwrites, so the name can differ from the
    /// one that was requested. Falls back to the requested path while the renderer reports none.
    private func actualRecordingPath() -> String {
        if let renderer {
            var buf = [CChar](repeating: 0, count: 2048)
            if prezent_render_get_recording_path(renderer, &buf, buf.count) == PREZENT_OK {
                let path = String(cString: buf)
                if !path.isEmpty { return path }
            }
        }
        return lastRecordingPath
    }

    private func postRecordingNotice(_ headline: String) {
        let path = actualRecordingPath()
        guard !path.isEmpty else {
            operatorNotice = headline
            return
        }
        let url = URL(fileURLWithPath: path)
        pendingNoticeRevealPath = path   // consumed by operatorNotice.didSet
        operatorNotice = "\(headline) “\(url.lastPathComponent)” in \(url.deletingLastPathComponent().path)."
    }

    /// "Reveal in Finder" for a finished recording; falls back to its folder if the file is gone.
    public func revealInFinder(_ path: String) {
        guard !path.isEmpty else { return }
        let url = URL(fileURLWithPath: path)
        if FileManager.default.fileExists(atPath: path) {
            NSWorkspace.shared.activateFileViewerSelecting([url])
        } else {
            NSWorkspace.shared.open(url.deletingLastPathComponent())
        }
    }

    public func toggleRtmpStream(url: String) {
        guard let core else { return }
        refreshPhase5Production()
        let target = !productionStatus.isStreamingRtmp
        guard !target || canStreamRtmp else {
            operatorNotice = unavailableReason("RTMP streaming") + " Nothing is being streamed."
            return
        }
        let rc = prezent_set_rtmp_stream(core, target, url, UInt32(max(500, min(100_000, captureBitrateKbps))))
        if rc != PREZENT_OK && target {
            statusBanner = "Invalid RTMP URL (must start with rtmp:// or rtmps://)."
            operatorNotice = statusBanner
        }
        refreshPhase5Production()
    }

    public func setLiveCaptionsEnabled(_ enabled: Bool) {
        guard let core else { return }
        _ = prezent_set_live_captions_enabled(core, enabled)
        refreshPhase5Production()
        syncSnapshot()
        presentGPUFrame()
    }

    public func pushLiveCaption(_ text: String, isFinal: Bool = true) {
        guard let core else { return }
        _ = prezent_push_live_caption(core, text, isFinal)
        refreshPhase5Production()
        syncSnapshot()
        presentGPUFrame()
    }

    public func setLocale(_ code: String) {
        guard let core else { return }
        _ = prezent_set_locale(core, code)
        refreshPhase5Production()
    }

    public func translateUiKey(_ key: String) -> String {
        guard let core else { return key }
        var buf = [CChar](repeating: 0, count: 128)
        if prezent_translate_ui_key(core, key, &buf, buf.count) == PREZENT_OK {
            return String(cString: buf)
        }
        return key
    }

    public func loadPlugin(path: String) {
        guard core != nil else { return }
        let fileName = URL(fileURLWithPath: path).lastPathComponent
        beginMediaJob()
        statusBanner = "Loading plugin \(fileName)…"
        Task { @MainActor [weak self] in
            let rc = await self?.runCoreJob { ptr -> PrezentStatus in
                prezent_load_plugin(ptr, path)
            }
            guard let self else { return }
            self.endMediaJob()
            guard let rc else { return }
            if rc == PREZENT_OK {
                self.statusBanner = "Loaded C ABI plugin: \(fileName)"
            } else {
                self.statusBanner = "Failed to load plugin \(fileName)."
                self.operatorNotice = "Plugin “\(fileName)” could not be loaded."
            }
            self.refreshPhase5Production()
        }
    }

    public func refreshPhase5Production() {
        guard let core else { return }
        var st = PrezentProductionStatus()
        if prezent_get_production_status(core, &st) == PREZENT_OK {
            let status = ProductionStatusModel(
                isRecording: st.is_recording != 0,
                isStreamingRtmp: st.is_streaming_rtmp != 0,
                liveCaptionsEnabled: st.live_captions_enabled != 0,
                localeIsRtl: st.locale_is_rtl != 0,
                recordedFrames: st.recorded_frames,
                loadedPluginsCount: Int(st.loaded_plugins_count),
                activeLocale: cTupleToString(st.active_locale, capacity: 16),
                activeCaptionText: cTupleToString(st.active_caption_text, capacity: 512)
            )
            if status != productionStatus { productionStatus = status }
            if recordingExpected && !status.isRecording {
                recordingExpected = false
                postRecordingNotice("PROGRAM RECORDING HAS STOPPED — it was not stopped from this window (recorder error, disk full, or a remote). Check the file.")
            }
        }
        var pBuf = [PrezentPluginSummary](repeating: PrezentPluginSummary(), count: 16)
        let pn = prezent_list_plugins(core, &pBuf, Int32(pBuf.count))
        let plugins = (0..<OperatorSafety.clampedCount(pn, capacity: pBuf.count)).map { i in
            PluginSummaryModel(
                id: cTupleToString(pBuf[i].id, capacity: 64),
                name: cTupleToString(pBuf[i].name, capacity: 128),
                version: cTupleToString(pBuf[i].version, capacity: 32),
                author: cTupleToString(pBuf[i].author, capacity: 128),
                eventsReceived: pBuf[i].events_received,
                failures: pBuf[i].failures,
                disabled: pBuf[i].disabled != 0
            )
        }
        if plugins != loadedPlugins {
            // A plugin the core just switched off mid-service must not go unnoticed.
            let alreadyDisabled = Set(loadedPlugins.filter(\.disabled).map(\.id))
            let newlyDisabled = plugins.filter { $0.disabled && !alreadyDisabled.contains($0.id) }
            loadedPlugins = plugins
            if let plugin = newlyDisabled.first {
                operatorNotice = "Plugin “\(plugin.name.isEmpty ? plugin.id : plugin.name)” was disabled after an error (\(plugin.failures) failure\(plugin.failures == 1 ? "" : "s")). The show continues without it."
            }
        }
    }

    // SongSelect Drop-In: Smart Clipboard/Paste, LRCLIB/Hymnary Live Search & Offline Public-Domain Hymnal
    public func inspectSmartPaste(_ rawText: String) -> SmartPastePreviewModel {
        var preview = PrezentSmartPastePreview()
        _ = rawText.withCString { cstr in
            prezent_inspect_smart_paste(cstr, rawText.utf8.count, &preview)
        }
        return SmartPastePreviewModel(
            detected: preview.detected != 0,
            formatKind: cTupleToString(preview.format_kind, capacity: 32),
            title: cTupleToString(preview.title, capacity: 256),
            author: cTupleToString(preview.author, capacity: 128),
            ccliNumber: cTupleToString(preview.ccli_number, capacity: 32),
            estimatedSlides: Int(preview.estimated_slides)
        )
    }

    public func pollClipboardForSongSelect() {
        let pb = NSPasteboard.general
        guard pb.changeCount != lastClipboardChangeCount else { return }
        lastClipboardChangeCount = pb.changeCount
        guard let text = pb.string(forType: .string), text.count >= 20 else { return }
        let preview = inspectSmartPaste(text)
        if preview.detected && (preview.formatKind.contains("SongSelect") || preview.formatKind == "ChordPro" || preview.estimatedSlides >= 2) {
            detectedClipboardSong = preview
            detectedClipboardRaw = text
        }
    }

    public func dismissDetectedClipboardSong() {
        detectedClipboardSong = nil
        detectedClipboardRaw = ""
    }

    public func importSmartPaste(_ rawText: String, addToSchedule: Bool) {
        guard let core else { return }
        var res = PrezentFormatImportResult()
        _ = rawText.withCString { cstr in
            prezent_import_smart_paste(core, cstr, rawText.utf8.count, addToSchedule, &res)
        }
        statusBanner = cTupleToString(res.message, capacity: 256)
        if res.ok != 0 {
            refreshLibrary()
            if addToSchedule { refreshSchedule() }
            let newId = cTupleToString(res.first_item_id, capacity: 64)
            if !newId.isEmpty { selectScheduleItem(newId) }
            dismissDetectedClipboardSong()
        }
    }

    public func searchOnlineSongs(provider: String, query: String) {
        let trimmed = query.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        var urlBuf = [CChar](repeating: 0, count: 1024)
        guard prezent_build_online_song_search_url(provider, trimmed, &urlBuf, urlBuf.count) == PREZENT_OK,
              let url = URL(string: String(cString: urlBuf)) else {
            statusBanner = "Invalid online song query."
            return
        }
        guard !onlineSearchLoading else { return }
        onlineSearchLoading = true
        var req = URLRequest(url: url)
        req.timeoutInterval = 15
        req.setValue("Prezent/1.1.0 (https://github.com/zachwilke/prezent)", forHTTPHeaderField: "User-Agent")
        Task { @MainActor [weak self] in
            var hits: [OnlineSongHitModel] = []
            var failureText = ""
            do {
                let (data, _) = try await BoundedHTTPFetch.data(for: req, maxBytes: OperatorSafety.downloadBodyLimitBytes)
                // Pure parser (no engine handle): run it off the main thread.
                hits = await Task.detached(priority: .userInitiated) {
                    EngineStore.parseOnlineSongHits(provider: provider, data: data)
                }.value
            } catch {
                failureText = "Online search error: \(error.localizedDescription)"
            }
            guard let self else { return }
            self.onlineSearchLoading = false
            if failureText.isEmpty {
                self.onlineSongHits = hits
                self.statusBanner = hits.isEmpty ? "No online matches found for '\(trimmed)'." : "Found \(hits.count) online song(s)."
            } else {
                self.statusBanner = failureText
            }
        }
    }

    nonisolated private static func parseOnlineSongHits(provider: String, data: Data) -> [OnlineSongHitModel] {
        func text<T>(_ tuple: T, _ capacity: Int) -> String {
            withUnsafePointer(to: tuple) {
                $0.withMemoryRebound(to: CChar.self, capacity: capacity) { String(cString: $0) }
            }
        }
        let body = String(data: data, encoding: .utf8) ?? ""
        var buf = [PrezentOnlineSongHit](repeating: PrezentOnlineSongHit(), count: 24)
        let count = body.withCString { cstr in
            prezent_parse_online_song_search_json(provider, cstr, body.utf8.count, &buf, Int32(buf.count))
        }
        return (0..<OperatorSafety.clampedCount(count, capacity: buf.count)).map { i in
            let h = buf[i]
            let extId = text(h.external_id, 64)
            let title = text(h.title, 256)
            return OnlineSongHitModel(
                id: "\(provider)_\(extId)_\(i)_\(title)",
                provider: text(h.provider, 24),
                externalId: extId,
                title: title,
                author: text(h.author, 128),
                ccliNumber: text(h.ccli_number, 32),
                copyright: text(h.copyright, 256),
                isPublicDomain: h.is_public_domain != 0,
                previewLyrics: text(h.preview_lyrics, 4096)
            )
        }
    }

    public func importOnlineSongHit(_ hit: OnlineSongHitModel, ccliOverride: String = "", addToSchedule: Bool = true) {
        guard let core else { return }
        var cHit = PrezentOnlineSongHit()
        copyStringToTuple(hit.provider, into: &cHit.provider, capacity: 24)
        copyStringToTuple(hit.externalId, into: &cHit.external_id, capacity: 64)
        copyStringToTuple(hit.title, into: &cHit.title, capacity: 256)
        copyStringToTuple(hit.author, into: &cHit.author, capacity: 128)
        copyStringToTuple(ccliOverride.isEmpty ? hit.ccliNumber : ccliOverride, into: &cHit.ccli_number, capacity: 32)
        copyStringToTuple(hit.copyright, into: &cHit.copyright, capacity: 256)
        cHit.is_public_domain = hit.isPublicDomain ? 1 : 0
        copyStringToTuple(hit.previewLyrics, into: &cHit.preview_lyrics, capacity: 4096)

        var idBuf = [CChar](repeating: 0, count: 64)
        if prezent_import_online_song_hit(core, &cHit, addToSchedule, &idBuf, idBuf.count) == PREZENT_OK {
            let newId = String(cString: idBuf)
            refreshLibrary()
            if addToSchedule { refreshSchedule() }
            selectScheduleItem(newId)
            statusBanner = "Imported '\(hit.title)' into library\(addToSchedule ? " & schedule" : "")."
        }
    }

    public func seedPublicDomainHymnal() {
        guard let core else { return }
        var added: Int32 = 0
        if prezent_seed_public_domain_hymnal(core, &added) == PREZENT_OK {
            refreshLibrary()
            statusBanner = added > 0
                ? "Loaded \(added) Public Domain hymns into offline FTS5 library."
                : "Offline Public Domain Hymnal is already loaded."
        }
    }

    // Web URL Lyric Importer & Interactive Lyric Editor (ABI v9)
    public func openLyricEditor(
        url: String = "",
        title: String = "",
        author: String = "",
        ccli: String = "",
        copyright: String = "",
        sourceOrigin: String = "web_editor",
        lyrics: String = ""
    ) {
        editorUrlInput = url
        editorTitle = title
        editorAuthor = author
        editorCcliNumber = ccli
        editorCopyright = copyright
        editorSourceOrigin = sourceOrigin
        editorLyrics = lyrics
        editorStatusMessage = lyrics.isEmpty
            ? "Paste a public website URL containing song lyrics, or type/paste lyrics directly to edit."
            : "Loaded '\(title.isEmpty ? "Song" : title)' into Lyric Editor."
        editorBlockedByCaptcha = false
        showLyricEditor = true
    }

    public func openExistingSongInLyricEditor(itemId: String, item: LibraryItemModel? = nil) {
        let slides = fetchSlides(for: itemId)
        // A search hit may lie outside the listed page; without its metadata the song would be
        // re-saved as "Edited Song" with no author / CCLI number.
        let meta = item ?? libraryItems.first { $0.id == itemId }
        var lines: [String] = []
        var lastLabel = ""
        for sl in slides {
            if !sl.groupLabel.isEmpty && sl.groupLabel != lastLabel && !sl.groupLabel.hasSuffix("(cont.)") {
                lines.append(sl.groupLabel)
                lastLabel = sl.groupLabel
            }
            lines.append(sl.text)
            lines.append("")
        }
        openLyricEditor(
            title: meta?.title ?? "Edited Song",
            author: meta?.author ?? "",
            ccli: meta?.ccliNumber ?? "",
            sourceOrigin: meta?.sourceOrigin ?? "web_editor",
            lyrics: lines.joined(separator: "\n").trimmingCharacters(in: .whitespacesAndNewlines)
        )
    }

    /// Pure (no engine handle), so it may run on any thread.
    nonisolated public static func extractLyricsFromHtml(url: String, htmlOrText: String) -> ExtractedWebLyricsModel {
        func text<T>(_ tuple: T, _ capacity: Int) -> String {
            withUnsafePointer(to: tuple) {
                $0.withMemoryRebound(to: CChar.self, capacity: capacity) { String(cString: $0) }
            }
        }
        var res = PrezentExtractedWebLyrics()
        // The core truncates to the buffer without reporting it; extracted lyrics are never
        // longer than the page they came from.
        var lyricsBuf = [CChar](repeating: 0, count: htmlOrText.utf8.count + 4096)
        _ = htmlOrText.withCString { cHtml in
            prezent_extract_lyrics_from_web_html(url, cHtml, htmlOrText.utf8.count, &res, &lyricsBuf, lyricsBuf.count)
        }
        return ExtractedWebLyricsModel(
            ok: res.ok != 0,
            blockedByCaptcha: res.blocked_by_captcha != 0,
            title: text(res.title, 256),
            author: text(res.author, 128),
            ccliNumber: text(res.ccli_number, 32),
            copyright: text(res.copyright, 256),
            sourceHost: text(res.source_host, 128),
            extractionMethod: text(res.extraction_method, 48),
            message: text(res.message, 256),
            lyrics: String(cString: lyricsBuf)
        )
    }

    /// Pure URL check from the core; also used to vet every redirect hop of a lyric fetch.
    nonisolated private static func validatedPublicURL(_ raw: String) -> URL? {
        // Sized from the input so a long URL is never silently cut into a different address.
        var normBuf = [CChar](repeating: 0, count: raw.utf8.count * 3 + 64)
        guard prezent_validate_public_url(raw, &normBuf, normBuf.count) == PREZENT_OK else { return nil }
        return URL(string: String(cString: normBuf))
    }

    public func fetchLyricsFromUrl(_ rawUrl: String) {
        guard !editorFetchingUrl else { return }
        let trimmed = rawUrl.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else {
            editorStatusMessage = "Enter a public http:// or https:// website URL."
            return
        }
        guard let url = Self.validatedPublicURL(trimmed) else {
            editorStatusMessage = "Invalid or non-public URL. Enter a public http:// or https:// webpage."
            return
        }

        editorUrlInput = url.absoluteString
        editorFetchingUrl = true
        editorBlockedByCaptcha = false
        editorStatusMessage = "Fetching \(url.host ?? url.absoluteString)…"
        let lyricsAtRequest = editorLyrics

        var req = URLRequest(url: url)
        req.timeoutInterval = 15
        req.setValue("text/html,application/xhtml+xml,text/plain;q=0.9,*/*;q=0.8", forHTTPHeaderField: "Accept")
        req.setValue("en-US,en;q=0.9", forHTTPHeaderField: "Accept-Language")
        req.setValue("Mozilla/5.0 (Macintosh; Intel Mac OS X 14_0) AppleWebKit/605.1.15 (KHTML, like Gecko) Prezent/1.3", forHTTPHeaderField: "User-Agent")

        Task { @MainActor [weak self] in
            var extracted: ExtractedWebLyricsModel?
            var httpStatus = 0
            var failureText = ""
            do {
                // A public page may redirect to a LAN / loopback address: vet every hop.
                let (data, response) = try await BoundedHTTPFetch.data(
                    for: req,
                    maxBytes: OperatorSafety.downloadBodyLimitBytes,
                    allowRedirect: { target in EngineStore.validatedPublicURL(target.absoluteString) != nil }
                )
                if let http = response as? HTTPURLResponse, http.statusCode >= 400 {
                    httpStatus = http.statusCode
                } else {
                    extracted = await Task.detached(priority: .userInitiated) {
                        let rawBody = String(data: data, encoding: .utf8)
                            ?? String(data: data, encoding: .isoLatin1)
                            ?? ""
                        return EngineStore.extractLyricsFromHtml(url: url.absoluteString, htmlOrText: rawBody)
                    }.value
                }
            } catch {
                failureText = "Could not fetch URL: \(error.localizedDescription)"
            }
            guard let self else { return }
            self.editorFetchingUrl = false
            if httpStatus != 0 {
                self.editorBlockedByCaptcha = (httpStatus == 403 || httpStatus == 429)
                self.editorStatusMessage = "Website returned HTTP \(httpStatus). If it blocks direct fetching, open the page in your browser, copy the lyrics, and paste them below."
                return
            }
            guard let extracted else {
                self.editorStatusMessage = failureText
                return
            }
            self.editorBlockedByCaptcha = extracted.blockedByCaptcha
            self.editorStatusMessage = extracted.message
            guard extracted.ok else { return }
            // The page arrived late: never replace lyrics the operator typed or loaded meanwhile.
            guard self.editorLyrics == lyricsAtRequest, self.editorUrlInput == url.absoluteString else {
                self.editorStatusMessage = "Fetched lyrics were not applied because the editor text changed while the page was loading. Fetch again to replace it."
                return
            }
            self.editorTitle = extracted.title
            self.editorAuthor = extracted.author
            self.editorCcliNumber = extracted.ccliNumber
            self.editorCopyright = extracted.copyright
            self.editorSourceOrigin = extracted.sourceHost.isEmpty ? "web_url" : extracted.sourceHost
            self.editorLyrics = extracted.lyrics
            self.statusBanner = extracted.message
        }
    }

    public func applyLyricFormatting(flags: UInt32) {
        let raw = editorLyrics
        guard !raw.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { return }
        // prezent_format_lyrics returns OK even when it truncates to the buffer, and the result
        // replaces the editor text — so the buffer must always be big enough for the whole song.
        var outBuf = [CChar](repeating: 0, count: raw.utf8.count * 2 + 4096)
        let rc = raw.withCString { cstr in
            prezent_format_lyrics(cstr, raw.utf8.count, flags, Int32(editorMaxLinesPerSlide), &outBuf, outBuf.count)
        }
        guard rc == PREZENT_OK else {
            editorStatusMessage = "Formatting failed; your lyrics were left unchanged."
            return
        }
        let formatted = String(cString: outBuf)
        // A full buffer means the output was cut: keep the operator's text rather than a shortened song.
        guard formatted.utf8.count < outBuf.count - 1 else {
            editorStatusMessage = "Formatting was skipped because the result would have been truncated; your lyrics were left unchanged."
            return
        }
        editorLyrics = formatted
        editorStatusMessage = "Formatted lyrics for projection (\(editorMaxLinesPerSlide) lines/slide)."
    }

    @discardableResult
    public func saveEditedSong(addToSchedule: Bool) -> Bool {
        guard let core else {
            // Reachable from the menu while the library-failure screen is up: say why, keep the text.
            editorStatusMessage = "No library is open yet — choose how to continue in the main window, then save again."
            return false
        }
        let trimmedLyrics = editorLyrics.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmedLyrics.isEmpty else {
            editorStatusMessage = "Add or fetch some lyrics before saving."
            return false
        }
        let title = editorTitle.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty ? "Untitled Song" : editorTitle
        var idBuf = [CChar](repeating: 0, count: 64)
        let rc = prezent_save_edited_song(
            core,
            title,
            editorAuthor,
            editorCopyright,
            editorCcliNumber,
            editorSourceOrigin,
            trimmedLyrics,
            Int32(editorMaxLinesPerSlide),
            addToSchedule,
            &idBuf,
            idBuf.count
        )
        if rc == PREZENT_OK {
            let newId = String(cString: idBuf)
            refreshLibrary()
            if addToSchedule { refreshSchedule() }
            if !newId.isEmpty { selectScheduleItem(newId) }
            statusBanner = "Saved '\(title)' to Library\(addToSchedule ? " & \(workspaceMode.scheduleLabel)" : "")."
            editorStatusMessage = statusBanner
            return true
        }
        editorStatusMessage = "Failed to save song — make sure lyrics contain at least one slide."
        return false
    }

    private func copyStringToTuple<T>(_ value: String, into tuple: inout T, capacity: Int) {
        withUnsafeMutablePointer(to: &tuple) { ptr in
            ptr.withMemoryRebound(to: CChar.self, capacity: capacity) { cPtr in
                let utf8 = Array(value.utf8)
                let n = min(capacity - 1, utf8.count)
                for i in 0..<n { cPtr[i] = CChar(bitPattern: utf8[i]) }
                cPtr[n] = 0
            }
        }
    }

    public func refreshPhase3Controls() {
        guard let core else { return }
        var mBuf = [PrezentMacroSummary](repeating: PrezentMacroSummary(), count: 32)
        let mn = OperatorSafety.clampedCount(prezent_list_macros(core, &mBuf, Int32(mBuf.count)), capacity: mBuf.count)
        macros = (0..<mn).map { i in
            MacroModel(
                id: cTupleToString(mBuf[i].id, capacity: 64),
                name: cTupleToString(mBuf[i].name, capacity: 128),
                colorHex: cTupleToString(mBuf[i].color, capacity: 16),
                actionCount: Int(mBuf[i].action_count)
            )
        }

        var bBuf = [PrezentAudioBusSummary](repeating: PrezentAudioBusSummary(), count: 16)
        let bn = OperatorSafety.clampedCount(prezent_list_audio_buses(core, &bBuf, Int32(bBuf.count)), capacity: bBuf.count)
        audioBuses = (0..<bn).map { i in
            AudioBusModel(
                id: cTupleToString(bBuf[i].id, capacity: 64),
                name: cTupleToString(bBuf[i].name, capacity: 128),
                channelStart: Int(bBuf[i].channel_start),
                channelCount: Int(bBuf[i].channel_count),
                gainDb: bBuf[i].gain_db,
                muted: bBuf[i].muted != 0
            )
        }

        var tBuf = [PrezentAudioTrackSummary](repeating: PrezentAudioTrackSummary(), count: 64)
        let tn = OperatorSafety.clampedCount(prezent_list_audio_tracks(core, &tBuf, Int32(tBuf.count)), capacity: tBuf.count)
        audioTracks = (0..<tn).map { i in
            AudioTrackModel(
                id: cTupleToString(tBuf[i].id, capacity: 64),
                playlistName: cTupleToString(tBuf[i].playlist_name, capacity: 128),
                title: cTupleToString(tBuf[i].title, capacity: 128),
                filePath: cTupleToString(tBuf[i].file_path, capacity: 512),
                busId: cTupleToString(tBuf[i].bus_id, capacity: 64),
                loopEnabled: tBuf[i].loop_enabled != 0,
                isPlaying: tBuf[i].is_playing != 0
            )
        }

        var st = PrezentBroadcastStatus()
        if prezent_get_broadcast_status(core, &st) == PREZENT_OK {
            broadcastStatus = BroadcastStatusModel(
                ndiRuntimeAvailable: st.ndi_runtime_available != 0,
                ndiSenderActive: st.ndi_sender_active != 0,
                deckLinkRuntimeAvailable: st.decklink_runtime_available != 0,
                liveVideoInputEnabled: st.live_video_input_enabled != 0,
                ndiSourceName: cTupleToString(st.ndi_source_name, capacity: 128),
                activeAudioTrackPath: cTupleToString(st.active_audio_track_path, capacity: 512),
                activeAudioBusId: cTupleToString(st.active_audio_bus_id, capacity: 64),
                activeAudioChannelStart: Int(st.active_audio_channel_start)
            )
        }
    }

    public func refreshTimers() {
        guard let core else { return }
        var buf = [PrezentTimerSummary](repeating: PrezentTimerSummary(), count: 16)
        let n = prezent_list_timers(core, &buf, Int32(buf.count))
        let list = (0..<OperatorSafety.clampedCount(n, capacity: buf.count)).map { i in
            let t = buf[i]
            return TimerModel(
                id: cTupleToString(t.id, capacity: 64),
                name: cTupleToString(t.name, capacity: 128),
                isRunning: t.state == PREZENT_TIMER_RUNNING,
                isOverrun: t.is_overrun != 0,
                formattedTime: cTupleToString(t.formatted_time, capacity: 32)
            )
        }
        // Polled at 3 Hz while a timer runs; the text only changes once a second.
        if list != timers { timers = list }
    }

    public func refreshPhase2Controls() {
        guard let core else { return }
        var sBuf = [PrezentScreenSummary](repeating: PrezentScreenSummary(), count: 16)
        let sn = OperatorSafety.clampedCount(prezent_list_screens(core, &sBuf, Int32(sBuf.count)), capacity: sBuf.count)
        screens = (0..<sn).map { i in
            ScreenModel(
                id: cTupleToString(sBuf[i].id, capacity: 64),
                name: cTupleToString(sBuf[i].name, capacity: 128),
                role: cTupleToString(sBuf[i].role, capacity: 32)
            )
        }

        var lBuf = [PrezentLookSummary](repeating: PrezentLookSummary(), count: 16)
        let ln = OperatorSafety.clampedCount(prezent_list_looks(core, &lBuf, Int32(lBuf.count)), capacity: lBuf.count)
        looks = (0..<ln).map { i in
            LookModel(
                id: cTupleToString(lBuf[i].id, capacity: 64),
                name: cTupleToString(lBuf[i].name, capacity: 128),
                isActive: lBuf[i].is_active != 0
            )
        }

        var pBuf = [PrezentPropSummary](repeating: PrezentPropSummary(), count: 32)
        let pn = OperatorSafety.clampedCount(prezent_list_props(core, &pBuf, Int32(pBuf.count)), capacity: pBuf.count)
        props = (0..<pn).map { i in
            PropModel(
                id: cTupleToString(pBuf[i].id, capacity: 64),
                name: cTupleToString(pBuf[i].name, capacity: 128),
                textContent: cTupleToString(pBuf[i].text_content, capacity: 256),
                position: cTupleToString(pBuf[i].position, capacity: 32),
                isActive: pBuf[i].is_active != 0
            )
        }
        refreshTimers()
    }

    public func refreshScriptureSuggestions() {
        guard let core else { return }
        var buf = [PrezentScriptureSuggestion](repeating: PrezentScriptureSuggestion(), count: 16)
        let count = OperatorSafety.clampedCount(prezent_suggest_scripture(core, scriptureTranslation, scriptureQuery, &buf, Int32(buf.count)), capacity: buf.count)
        var out: [ScriptureSuggestionModel] = []
        out.reserveCapacity(Int(count))
        for i in 0..<count {
            let s = buf[i]
            let kind = ScriptureSuggestionKind(rawValue: Int(s.kind)) ?? .verse
            let abb = cTupleToString(s.bible_abbrev, capacity: 16)
            let comp = cTupleToString(s.completion, capacity: 96)
            let disp = cTupleToString(s.display_ref, capacity: 96)
            let hint = cTupleToString(s.match_hint, capacity: 64)
            let snip = cTupleToString(s.snippet, capacity: 384)
            out.append(ScriptureSuggestionModel(
                id: "\(kind.rawValue)_\(abb)_\(disp)_\(i)",
                kind: kind,
                bookNum: Int(s.book_num),
                chapter: Int(s.chapter),
                verseStart: Int(s.verse_start),
                verseEnd: Int(s.verse_end),
                chapterCount: Int(s.chapter_count),
                score: Int(s.score),
                cachedInActive: s.cached_in_active != 0,
                bibleAbbrev: abb,
                completion: comp,
                displayRef: disp,
                matchHint: hint,
                snippet: snip
            ))
        }
        scriptureSuggestions = out
    }

    public func applyScriptureSuggestion(_ suggestion: ScriptureSuggestionModel) {
        scriptureQuery = suggestion.completion
        switch suggestion.kind {
        case .book:
            lookupScripture(allowAutoFetch: false)
        case .reference, .verse:
            lookupScripture(allowAutoFetch: true)
        }
    }

    public func lookupScripture(allowAutoFetch: Bool = true) {
        guard let core else { return }
        scriptureAutoFetchTask?.cancel()
        scriptureAutoFetchTask = nil

        // Always update fuzzy book, reference, and verse autocomplete suggestions in < 1 ms
        refreshScriptureSuggestions()

        var refBuf = [CChar](repeating: 0, count: 256)
        // Large enough for a whole chapter: a 2 KB buffer silently cut long passages in the preview.
        var textBuf = [CChar](repeating: 0, count: 65536)
        let status = prezent_lookup_scripture_text(
            core,
            scriptureTranslation,
            scriptureQuery,
            &refBuf, refBuf.count,
            &textBuf, textBuf.count
        )
        if status == PREZENT_OK {
            scripturePreviewRef = String(cString: refBuf)
            scripturePreviewText = String(cString: textBuf)
            scriptureKeywordHits = []
            return
        }

        scripturePreviewRef = ""
        // Check if query parses as a valid scripture reference for online BYOK auto-fetch (NLT / ESV / NIV / NASB)
        var parsedRef = PrezentScriptureRef()
        let isValidRef = prezent_parse_scripture_ref(scriptureQuery, &parsedRef) == PREZENT_OK
        if isValidRef, let meta = activeBibleTranslation, meta.provider != "offline" {
            scriptureKeywordHits = []
            let canAutoFetch: Bool = {
                switch meta.provider {
                case "nlt": return true // Tyndale NLT works out-of-the-box with key=TEST or user key
                case "esv": return !esvApiKey.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
                case "api_bible": return !apiBibleKey.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
                default: return false
                }
            }()

            if allowAutoFetch && canAutoFetch {
                scripturePreviewText = "Fetching \(scriptureQuery) (\(meta.abbreviation)) from \(meta.provider.uppercased()) and caching locally…"
                scriptureAutoFetchTask = Task { [weak self] in
                    try? await Task.sleep(nanoseconds: 350_000_000)
                    guard !Task.isCancelled, let self else { return }
                    self.fetchSelectedOnlineScripture()
                }
            } else if !canAutoFetch {
                if meta.provider == "esv" {
                    scripturePreviewText = "ESV is ready — click \"Keys / Paste\" to enter your free Crossway ESV API key (api.esv.org) or paste/import \(scriptureQuery) to cache offline."
                } else {
                    scripturePreviewText = "\(meta.abbreviation) is ready (ID pre-wired) — click \"Keys / Paste\" to enter your API.Bible key (scripture.api.bible) or paste/import \(scriptureQuery) to cache offline."
                }
            } else {
                scripturePreviewText = "No verses returned for '\(scriptureQuery)' in \(meta.abbreviation). Check your reference or use Keys / Paste."
            }
            return
        }

        // Mirror verse hits from fuzzy suggestions into scriptureKeywordHits for backwards compatibility
        let verseSuggs = scriptureSuggestions.filter { $0.kind == .verse }
        scriptureKeywordHits = verseSuggs.map {
            ScriptureSearchHitModel(id: $0.id, bibleAbbrev: $0.bibleAbbrev, reference: $0.displayRef, text: $0.snippet)
        }
        if !scriptureSuggestions.isEmpty {
            scripturePreviewText = "Found \(scriptureSuggestions.count) suggestion(s) — Tab to autocomplete, ↑↓ to pick, or click/drag any verse."
        } else {
            scripturePreviewText = "Type a book (\"john\"), ref (\"jn 3:16-17\"), book + words (\"psalm shepherd\"), or any fuzzy phrase (\"god so lovd wrld\")."
        }
    }

    @discardableResult
    public func addScriptureToSchedule(query: String? = nil, translation: String? = nil, at index: Int = -1) -> Bool {
        guard let core else { return false }
        let q = query ?? scriptureQuery
        let abbrev = translation ?? scriptureTranslation
        var idBuf = [CChar](repeating: 0, count: 64)
        let status = prezent_add_scripture_to_schedule(core, abbrev, q, Int32(index), &idBuf, idBuf.count)
        if status == PREZENT_OK {
            let newId = String(cString: idBuf)
            refreshSchedule()
            refreshLibrary()
            selectScheduleItem(newId)
            return true
        }
        return false
    }

    public func importBibleFile(path: String) {
        guard core != nil else { return }
        guard !bibleImportInProgress else {
            statusBanner = "A Bible import is already running — please wait for it to finish."
            return
        }
        let fileName = URL(fileURLWithPath: path).lastPathComponent
        bibleImportInProgress = true
        statusBanner = "Importing Bible \(fileName)…"
        Task { @MainActor [weak self] in
            // A full Bible is ~31,000 verses of parsing and inserts: never on the main thread.
            let res = await self?.runCoreJob { ptr -> PrezentBibleImportResult in
                var res = PrezentBibleImportResult()
                _ = prezent_import_bible_file(ptr, path, nil, nil, &res)
                return res
            }
            guard let self else { return }
            self.bibleImportInProgress = false
            guard let res else { return }
            let msg = self.cTupleToString(res.message, capacity: 256)
            let abbrev = self.cTupleToString(res.abbreviation, capacity: 32)
            self.statusBanner = res.ok != 0 ? "Bible imported (\(abbrev)): \(msg)" : "Bible import failed: \(msg)"
            if res.ok == 0 {
                self.operatorNotice = "Bible import failed (\(fileName)): \(msg)"
            }
            if res.ok != 0 && !abbrev.isEmpty {
                self.refreshBibleTranslations()
                self.scriptureTranslation = abbrev
                self.lookupScripture(allowAutoFetch: false)
            }
        }
    }

    public func scanMigrationFolder(source: String, path: String) {
        // One scan at a time, newest request wins: flipping the source picker must not queue up
        // a pile of recursive folder walks, and a slow old scan must not overwrite a newer result.
        if migrationScanInProgress {
            pendingMigrationScan = (source, path)
            return
        }
        migrationScanInProgress = true
        Task { @MainActor [weak self] in
            // Pure functions (no engine handle): safe on any thread.
            let scan = await Task.detached(priority: .userInitiated) { () -> PrezentMigrationScan in
                var scan = PrezentMigrationScan()
                if source == "propresenter" {
                    _ = prezent_scan_propresenter_workspace(path, &scan)
                } else {
                    _ = prezent_scan_easyworship_workspace(path, &scan)
                }
                return scan
            }.value
            guard let self else { return }
            self.migrationScanInProgress = false
            if let next = self.pendingMigrationScan {
                self.pendingMigrationScan = nil
                self.scanMigrationFolder(source: next.source, path: next.path)
                return
            }
            self.migrationScan = MigrationScanModel(
                found: scan.found != 0,
                sourceKind: self.cTupleToString(scan.source_kind, capacity: 32),
                presentations: Int(scan.presentations_count),
                libraries: Int(scan.libraries_count),
                playlists: Int(scan.playlists_count),
                themes: Int(scan.themes_count),
                media: Int(scan.media_count),
                summary: self.cTupleToString(scan.summary, capacity: 512)
            )
        }
    }

    public func runMigrationImport(source: String, path: String) {
        guard core != nil, !migrationImportInProgress else { return }
        migrationImportInProgress = true
        migrationStatusMessage = "Importing… large libraries can take a few minutes. Prezent stays usable meanwhile."
        Task { @MainActor [weak self] in
            let res = await self?.runCoreJob { ptr -> PrezentMigrationResult in
                var res = PrezentMigrationResult()
                if source == "propresenter" {
                    _ = prezent_import_propresenter_workspace(ptr, path, &res)
                } else {
                    _ = prezent_import_easyworship_workspace(ptr, path, &res)
                }
                return res
            }
            guard let self else { return }
            self.migrationImportInProgress = false
            guard let res else {
                self.migrationStatusMessage = "Import could not be started."
                return
            }
            // Also as a notice: the wizard may have been closed while the import ran.
            self.migrationStatusMessage = self.reportImportResult(
                what: source == "propresenter" ? "ProPresenter import" : "EasyWorship import",
                ok: res.ok != 0,
                message: self.cTupleToString(res.message, capacity: 512),
                warningsCount: Int(res.warnings_count),
                itemsImported: Int(res.items_imported)
            )
            if res.ok != 0 {
                self.refreshLibrary()
                self.refreshSchedule()
            }
        }
    }

    public func presentGPUFrame() {
        guard let renderer else { return }
        if let core { lastPresentedStateRevision = prezent_get_state_revision(core) }
        _ = prezent_render_present_frame(renderer)
        ensureContinuousLoopIfNeeded()
    }

    public func refreshLibrary() {
        guard core != nil else { return }
        let rows = searchLibraryItems(librarySearchQuery, limit: Self.libraryPageSize)
        libraryItems = rows
        let truncated = rows.count >= Self.libraryPageSize
        if truncated != libraryListIsTruncated { libraryListIsTruncated = truncated }
    }

    /// Debounced refresh for search-as-you-type fields (one FTS query per pause, not per keystroke).
    public func librarySearchQueryChanged() {
        librarySearchDebounce?.cancel()
        librarySearchDebounce = Task { @MainActor [weak self] in
            try? await Task.sleep(nanoseconds: 180_000_000)
            guard !Task.isCancelled else { return }
            self?.refreshLibrary()
        }
    }

    /// Searches the whole library in the core (SQLite FTS), not just the rows currently listed.
    public func searchLibraryItems(_ query: String, limit: Int) -> [LibraryItemModel] {
        guard let core, limit > 0 else { return [] }
        var buf = [PrezentLibraryItemSummary](repeating: PrezentLibraryItemSummary(), count: limit)
        let n = prezent_search_library_items(core, query, &buf, Int32(buf.count))
        let count = OperatorSafety.clampedCount(n, capacity: buf.count)
        var list: [LibraryItemModel] = []
        list.reserveCapacity(count)
        for i in 0..<count {
            let item = buf[i]
            list.append(LibraryItemModel(
                id: cTupleToString(item.item_id, capacity: 64),
                libraryName: cTupleToString(item.library_name, capacity: 64),
                kind: cTupleToString(item.kind, capacity: 24),
                title: cTupleToString(item.title, capacity: 256),
                author: cTupleToString(item.author, capacity: 128),
                ccliNumber: cTupleToString(item.ccli_number, capacity: 32),
                sourceOrigin: cTupleToString(item.source_origin, capacity: 32)
            ))
        }
        return list
    }

    private func refreshAll() {
        guard let core else { return }
        workspaceMode = prezent_get_workspace_mode(core) == PREZENT_WORKSPACE_CLASSIC ? .classic : .studio
        refreshSchedule()
        refreshLibrary()
        refreshBibleTranslations()
        refreshPhase2Controls()
        refreshPhase3Controls()
        refreshCcliUsage()
        refreshPhase5Production()
        refreshThemesAndCopyright()
        syncSnapshot()
        if selectedItemId.isEmpty, let first = scheduleItems.first {
            selectScheduleItem(first.itemId)
        } else if !selectedItemId.isEmpty {
            selectedSlides = fetchEffectiveSlides(for: selectedItemId)
            refreshArrangementsForSelectedItem()
        }
    }

    private func refreshSchedule() {
        guard let core else { return }
        let count = max(0, prezent_get_schedule_item_count(core))
        var list: [ScheduleItemModel] = []
        list.reserveCapacity(Int(count))
        var seenCount: [String: Int] = [:]
        for i in 0..<count {
            var idBuf = [CChar](repeating: 0, count: 64)
            var titleBuf = [CChar](repeating: 0, count: 256)
            var kindBuf = [CChar](repeating: 0, count: 32)
            if prezent_get_schedule_item_summary(
                core, i, &idBuf, idBuf.count, &titleBuf, titleBuf.count, &kindBuf, kindBuf.count
            ) == PREZENT_OK {
                let itemId = String(cString: idBuf)
                let occ = seenCount[itemId, default: 0]
                seenCount[itemId] = occ + 1
                list.append(ScheduleItemModel(
                    id: "\(itemId)#\(occ)",
                    index: Int(i),
                    itemId: itemId,
                    title: String(cString: titleBuf),
                    kind: String(cString: kindBuf)
                ))
            }
        }
        scheduleItems = list
    }

    private func fetchEffectiveSlides(for itemId: String) -> [SlideModel] {
        guard let core, !itemId.isEmpty else { return [] }
        var buf = [PrezentEffectiveSlideInfo](repeating: PrezentEffectiveSlideInfo(), count: 256)
        let n = Int(prezent_list_effective_slides(core, itemId, &buf, Int32(buf.count)))
        if n <= 0 {
            return fetchSlides(for: itemId)
        }
        var slides: [SlideModel] = []
        slides.reserveCapacity(n)
        for i in 0..<n {
            let s = buf[i]
            let effIdx = Int(s.effective_index)
            let masterIdx = Int(s.master_slide_index)
            slides.append(SlideModel(
                id: "\(itemId)_e\(effIdx)_m\(masterIdx)",
                itemId: itemId,
                index: effIdx,
                masterIndex: masterIdx,
                groupLabel: cTupleToString(s.group_label, capacity: 64),
                groupColorHex: cTupleToString(s.group_color, capacity: 16),
                text: cTupleToString(s.text, capacity: 2048),
                mediaPath: cTupleToString(s.background_media_path, capacity: 512),
                notes: cTupleToString(s.notes, capacity: 512),
                secondaryText: cTupleToString(s.secondary_text, capacity: 2048),
                chordsText: cTupleToString(s.chords_text, capacity: 2048),
                transitionKind: Int(s.transition_kind),
                hasTransitionOverride: s.has_transition_override != 0,
                transitionDurationMs: Int(s.transition_duration_ms)
            ))
        }
        return slides
    }

    private func fetchSlides(for itemId: String) -> [SlideModel] {
        guard let core, !itemId.isEmpty else { return [] }
        let count = max(0, prezent_get_item_slide_count(core, itemId))
        var slides: [SlideModel] = []
        slides.reserveCapacity(Int(count))
        for i in 0..<count {
            var labelBuf = [CChar](repeating: 0, count: 64)
            var colorBuf = [CChar](repeating: 0, count: 16)
            // The core truncates to the buffer without saying so, and this text is what the Lyric
            // Editor re-saves: grow until the slide fits instead of silently cutting a long slide.
            var textCap = 4096
            var text = ""
            var found = false
            while true {
                var textBuf = [CChar](repeating: 0, count: textCap)
                found = prezent_get_item_slide_summary(
                    core, itemId, i,
                    &labelBuf, labelBuf.count,
                    &colorBuf, colorBuf.count,
                    &textBuf, textBuf.count
                ) == PREZENT_OK
                text = String(cString: textBuf)
                if !found || text.utf8.count < textCap - 1 || textCap >= 1 << 20 { break }
                textCap *= 4
            }
            if found {
                var mediaBuf = [CChar](repeating: 0, count: 2048)
                var notesBuf = [CChar](repeating: 0, count: 8192)
                _ = prezent_get_item_slide_media_and_notes(
                    core, itemId, i,
                    &mediaBuf, mediaBuf.count,
                    &notesBuf, notesBuf.count
                )
                slides.append(SlideModel(
                    id: "\(itemId)_\(i)",
                    itemId: itemId,
                    index: Int(i),
                    groupLabel: String(cString: labelBuf),
                    groupColorHex: String(cString: colorBuf),
                    text: text,
                    mediaPath: String(cString: mediaBuf),
                    notes: String(cString: notesBuf)
                ))
            }
        }
        return slides
    }

    private func syncSnapshot() {
        guard let core else { return }
        var snap = PrezentRenderSnapshot()
        if prezent_get_render_snapshot(core, &snap) == PREZENT_OK {
            let newLiveItemId = cTupleToString(snap.live_item_id, capacity: 64)
            let liveItemChanged = (newLiveItemId != liveItemId)
            if liveItemChanged { liveItemId = newLiveItemId }
            let newLiveIdx = Int(snap.live_slide_index)
            if newLiveIdx != liveSlideIndex { liveSlideIndex = newLiveIdx }
            let newLiveText = cTupleToString(snap.live_slide_text, capacity: 2048)
            if newLiveText != liveSlideText { liveSlideText = newLiveText }
            let newLiveRef = cTupleToString(snap.live_reference, capacity: 128)
            if newLiveRef != liveReference { liveReference = newLiveRef }
            let newMediaPath = cTupleToString(snap.active_media_path, capacity: 512)
            if newMediaPath != activeMediaPath {
                activeMediaPath = newMediaPath
                activeMediaFileSizeText = ""
                mediaStatGeneration &+= 1
                let gen = mediaStatGeneration
                if !newMediaPath.isEmpty {
                    // Never stat media paths synchronously on @MainActor (dead SMB/NFS shares can stall 30–60 s).
                    mediaStatQueue.async { [weak self] in
                        var formatted = ""
                        if let attrs = try? FileManager.default.attributesOfItem(atPath: newMediaPath),
                           let sz = (attrs[.size] as? NSNumber)?.int64Value, sz > 0 {
                            formatted = ByteCountFormatter.string(fromByteCount: sz, countStyle: .file)
                        }
                        Task { @MainActor [weak self] in
                            guard let self, self.mediaStatGeneration == gen, self.activeMediaPath == newMediaPath else { return }
                            self.activeMediaFileSizeText = formatted
                        }
                    }
                }
            }
            let coreStageOnly = prezent_get_stage_only_mode(core)
            if coreStageOnly != slideDestinationStageOnly {
                syncingStageOnlyFromCore = true
                slideDestinationStageOnly = coreStageOnly
                syncingStageOnlyFromCore = false
            }
            let newPreviewItemId = cTupleToString(snap.preview_item_id, capacity: 64)
            if newPreviewItemId != previewItemId { previewItemId = newPreviewItemId }
            let newPreviewIdx = Int(snap.preview_slide_index)
            if newPreviewIdx != previewSlideIndex { previewSlideIndex = newPreviewIdx }
            let newPreviewText = cTupleToString(snap.preview_slide_text, capacity: 2048)
            if newPreviewText != previewSlideText { previewSlideText = newPreviewText }
            if snap.is_blackout != isBlackout { isBlackout = snap.is_blackout }
            if snap.is_logo_active != isLogoActive { isLogoActive = snap.is_logo_active }
            if snap.mask_enabled != isMaskEnabled { isMaskEnabled = snap.mask_enabled }
            let advSec = Int(snap.live_auto_advance_seconds)
            if advSec != liveAutoAdvanceSeconds { liveAutoAdvanceSeconds = advSec }
            let newSecText = cTupleToString(snap.live_secondary_text, capacity: 2048)
            if newSecText != liveSecondaryText { liveSecondaryText = newSecText }
            if liveItemChanged || liveSlides.isEmpty {
                let slides = fetchEffectiveSlides(for: liveItemId)
                if slides != liveSlides { liveSlides = slides }
            }
            refreshUndoRedoState()
        }
    }

    // MARK: - PowerPoint Import, High-Refresh Video Engine, ProPresenter MIDI & Blackmagic Design (ABI v10)
    public func importPowerPoint(path: String, addToSchedule: Bool = true) {
        guard core != nil else { return }
        let fileName = URL(fileURLWithPath: path).lastPathComponent
        beginMediaJob()
        statusBanner = "Importing PowerPoint \(fileName)…"
        Task { @MainActor [weak self] in
            let result = await self?.runCoreJob { ptr -> PrezentFormatImportResult in
                var res = PrezentFormatImportResult()
                _ = prezent_import_format_file(ptr, path, &res)
                return res
            }
            guard let self else { return }
            self.endMediaJob()
            guard let finalRes = result else { return }
            let msg = self.cTupleToString(finalRes.message, capacity: 256)
            self.reportImportResult(what: "PowerPoint import of “\(fileName)”", ok: finalRes.ok != 0, message: msg, itemsImported: Int(finalRes.items_imported))
            if finalRes.ok != 0 {
                let itemId = self.cTupleToString(finalRes.first_item_id, capacity: 64)
                self.refreshLibrary()
                if addToSchedule && !itemId.isEmpty {
                    self.addLibraryItemToSchedule(itemId, at: -1)
                    self.selectScheduleItem(itemId)
                }
            }
        }
    }

    public func refreshVideoTelemetry() {
        guard let renderer else { return }
        var cfg = PrezentVideoPlaybackConfig()
        if prezent_render_get_video_config(renderer, &cfg) == PREZENT_OK {
            let config = VideoPlaybackConfigModel(
                targetRefreshHz: Int(cfg.target_refresh_hz),
                highQuality10Bit: cfg.high_quality_10bit != 0,
                vsyncEnabled: cfg.vsync_enabled != 0,
                hwVideoDecode: cfg.hw_video_decode != 0,
                lowLatencyTripleBuffer: cfg.low_latency_triple_buffer != 0
            )
            if config != videoConfig { videoConfig = config }
        }
        var t = PrezentPlaybackTelemetry()
        if prezent_render_get_playback_telemetry(renderer, &t) == PREZENT_OK {
            var telemetry = PlaybackTelemetryModel(
                displayRefreshHz: OperatorSafety.finiteOrZero(t.display_refresh_hz),
                targetRefreshHz: OperatorSafety.finiteOrZero(t.target_refresh_hz),
                // Shown with one decimal; rounding here keeps frame-to-frame jitter from publishing.
                measuredFps: (OperatorSafety.finiteOrZero(t.measured_fps) * 10).rounded() / 10,
                videoFps: OperatorSafety.finiteOrZero(t.video_fps),
                videoWidth: Int(t.video_width),
                videoHeight: Int(t.video_height),
                totalFrames: playbackTelemetry.totalFrames,
                droppedFrames: t.dropped_frames,
                vsyncLocked: t.vsync_locked != 0,
                is10BitPipeline: t.is_10bit_pipeline != 0,
                hwDecodeActive: t.hw_decode_active != 0,
                pixelFormat: cTupleToString(t.pixel_format, capacity: 32),
                pacerMode: cTupleToString(t.pacer_mode, capacity: 48)
            )
            // This runs at 3 Hz during playback and every publish re-evaluates the whole window:
            // publish only when something an operator can see changed. The ever-increasing frame
            // counter (never displayed) rides along with the next visible change.
            if telemetry != playbackTelemetry {
                telemetry.totalFrames = t.total_frames
                playbackTelemetry = telemetry
            }
        }
    }

    public func updateVideoConfig(_ newCfg: VideoPlaybackConfigModel) {
        videoConfig = newCfg
        guard let renderer else { return }
        var c = PrezentVideoPlaybackConfig(
            target_refresh_hz: UInt32(max(0, newCfg.targetRefreshHz)),
            high_quality_10bit: newCfg.highQuality10Bit ? 1 : 0,
            vsync_enabled: newCfg.vsyncEnabled ? 1 : 0,
            hw_video_decode: newCfg.hwVideoDecode ? 1 : 0,
            low_latency_triple_buffer: newCfg.lowLatencyTripleBuffer ? 1 : 0
        )
        _ = prezent_render_set_video_config(renderer, &c)
        if isContinuousLoopRunning {
            startRenderLoop()
        }
        refreshVideoTelemetry()
    }

    public func refreshMidi() {
        guard let core else { return }
        var devBuf = [PrezentMidiDeviceInfo](repeating: PrezentMidiDeviceInfo(), count: 64)
        let dn = OperatorSafety.clampedCount(prezent_midi_list_devices(core, &devBuf, Int32(devBuf.count)), capacity: devBuf.count)
        midiDevices = (0..<dn).map { i in
            MidiDeviceModel(
                index: Int(devBuf[i].index),
                isInput: devBuf[i].is_input != 0,
                isVirtual: devBuf[i].is_virtual != 0,
                isConnected: devBuf[i].is_connected != 0,
                name: cTupleToString(devBuf[i].name, capacity: 128)
            )
        }

        var cfg = PrezentMidiConfig()
        if prezent_midi_get_config(core, &cfg) == PREZENT_OK {
            midiConfig = MidiConfigModel(
                enabled: cfg.enabled != 0,
                autoReconnect: cfg.auto_reconnect != 0,
                osBackendActive: cfg.os_backend_active != 0,
                inputChannel: Int(cfg.input_channel),
                noteOffset: Int(cfg.note_offset),
                inputDeviceIndex: Int(cfg.input_device_index),
                outputDeviceIndex: Int(cfg.output_device_index)
            )
        }

        var mapBuf = [PrezentMidiMappingInfo](repeating: PrezentMidiMappingInfo(), count: 64)
        let mn = OperatorSafety.clampedCount(prezent_midi_list_mappings(core, &mapBuf, Int32(mapBuf.count)), capacity: mapBuf.count)
        midiMappings = (0..<mn).map { i in
            MidiMappingModel(
                noteOrCC: Int(mapBuf[i].note_or_cc),
                messageKind: Int(mapBuf[i].message_kind),
                actionId: cTupleToString(mapBuf[i].action_id, capacity: 64),
                label: cTupleToString(mapBuf[i].label, capacity: 128)
            )
        }

        var learnBuf = [CChar](repeating: 0, count: 64)
        if prezent_midi_get_armed_learn(core, &learnBuf, learnBuf.count) == PREZENT_OK {
            armedMidiLearnAction = String(cString: learnBuf)
        }
        pollLiveMidiUpdates()
    }

    private func pollLiveMidiUpdates() {
        guard let core else { return }
        var logBuf = [PrezentMidiLogItem](repeating: PrezentMidiLogItem(), count: 64)
        let ln = OperatorSafety.clampedCount(prezent_midi_list_log(core, &logBuf, Int32(logBuf.count)), capacity: logBuf.count)
        let latestSeq = ln > 0 ? logBuf[ln - 1].sequence : 0
        if latestSeq != lastMidiLogSeq {
            lastMidiLogSeq = latestSeq
            midiLog = (0..<ln).reversed().map { i in
                MidiLogModel(
                    sequence: logBuf[i].sequence,
                    isOutbound: logBuf[i].is_outbound != 0,
                    channel: Int(logBuf[i].channel),
                    messageKind: Int(logBuf[i].message_kind),
                    data1: Int(logBuf[i].data1),
                    data2: Int(logBuf[i].data2),
                    resolvedAction: cTupleToString(logBuf[i].resolved_action, capacity: 96)
                )
            }
            var learnBuf = [CChar](repeating: 0, count: 64)
            if prezent_midi_get_armed_learn(core, &learnBuf, learnBuf.count) == PREZENT_OK {
                armedMidiLearnAction = String(cString: learnBuf)
            }
            syncSnapshot()
        }
    }

    public func updateMidiConfig(_ newCfg: MidiConfigModel) {
        midiConfig = newCfg
        guard let core else { return }
        var c = PrezentMidiConfig(
            enabled: newCfg.enabled ? 1 : 0,
            auto_reconnect: newCfg.autoReconnect ? 1 : 0,
            os_backend_active: 0,
            input_channel: Int32(newCfg.inputChannel),
            note_offset: Int32(newCfg.noteOffset),
            input_device_index: Int32(newCfg.inputDeviceIndex),
            output_device_index: Int32(newCfg.outputDeviceIndex)
        )
        _ = prezent_midi_set_config(core, &c)
        refreshMidi()
    }

    public func armMidiLearn(actionId: String) {
        guard let core else { return }
        _ = prezent_midi_arm_learn(core, actionId)
        armedMidiLearnAction = actionId
    }

    public func resetMidiDefaults() {
        guard let core else { return }
        _ = prezent_midi_reset_default_map(core)
        refreshMidi()
    }

    public func sendMidiTestCue(kind: UInt8 = 0, channel: UInt8 = 1, data1: UInt8 = 60, data2: UInt8 = 127) {
        guard let core else { return }
        _ = prezent_midi_send_message(core, kind, channel, data1, data2)
        pollLiveMidiUpdates()
    }

    public func simulateIncomingMidi(status: UInt8, data1: UInt8, data2: UInt8) {
        guard let core else { return }
        _ = prezent_midi_process_incoming(core, status, data1, data2)
        refreshMidi()
        syncSnapshot()
        presentGPUFrame()
    }

    public func refreshBlackmagic() {
        guard let core else { return }
        var devBuf = [PrezentDeckLinkDeviceInfo](repeating: PrezentDeckLinkDeviceInfo(), count: 16)
        let dn = OperatorSafety.clampedCount(prezent_decklink_list_devices(core, &devBuf, Int32(devBuf.count)), capacity: devBuf.count)
        deckLinkDevices = (0..<dn).map { i in
            DeckLinkDeviceModel(
                deviceIndex: Int(devBuf[i].device_index),
                modelName: cTupleToString(devBuf[i].model_name, capacity: 128),
                displayName: cTupleToString(devBuf[i].display_name, capacity: 128),
                supportsOutput: devBuf[i].supports_output != 0,
                supportsInput: devBuf[i].supports_input != 0,
                supportsExternalKeying: devBuf[i].supports_external_keying != 0,
                supportsInternalKeying: devBuf[i].supports_internal_keying != 0,
                isActiveOutput: devBuf[i].is_active_output != 0
            )
        }

        var dl = PrezentDeckLinkConfig()
        if prezent_decklink_get_config(core, &dl) == PREZENT_OK {
            deckLinkConfig = DeckLinkConfigModel(
                enabled: dl.enabled != 0,
                runtimeAvailable: dl.runtime_available != 0,
                outputDeviceIndex: Int(dl.output_device_index),
                inputDeviceIndex: Int(dl.input_device_index),
                videoMode: cTupleToString(dl.video_mode, capacity: 32),
                pixelFormat: Int(dl.pixel_format),
                keyingMode: Int(dl.keying_mode),
                keyLevel: Int(dl.key_level),
                premultipliedAlpha: dl.premultiplied_alpha != 0,
                referenceSyncEnabled: dl.reference_sync_enabled != 0,
                framesSubmitted: dl.frames_submitted,
                libraryPath: cTupleToString(dl.library_path, capacity: 256)
            )
        }

        var at = PrezentAtemConfig()
        if prezent_atem_get_config(core, &at) == PREZENT_OK {
            atemConfig = AtemConfigModel(
                enabled: at.enabled != 0,
                ipAddress: cTupleToString(at.ip_address, capacity: 64),
                port: Int(at.port),
                lastProgramInput: Int(at.last_program_input),
                lastPreviewInput: Int(at.last_preview_input),
                dsk1OnAir: at.dsk1_on_air != 0,
                dsk2OnAir: at.dsk2_on_air != 0,
                commandsSent: at.commands_sent,
                lastStatus: cTupleToString(at.last_status, capacity: 128),
                connected: at.connected != 0,
                sessionId: at.session_id
            )
        }
    }

    public func updateDeckLinkConfig(_ newCfg: DeckLinkConfigModel) {
        deckLinkConfig = newCfg
        guard let core else { return }
        var c = PrezentDeckLinkConfig()
        c.enabled = newCfg.enabled ? 1 : 0
        c.output_device_index = Int32(newCfg.outputDeviceIndex)
        c.input_device_index = Int32(newCfg.inputDeviceIndex)
        c.pixel_format = UInt8(clamping: newCfg.pixelFormat)
        c.keying_mode = UInt8(clamping: newCfg.keyingMode)
        c.key_level = UInt8(clamping: newCfg.keyLevel)
        c.premultiplied_alpha = newCfg.premultipliedAlpha ? 1 : 0
        c.reference_sync_enabled = newCfg.referenceSyncEnabled ? 1 : 0
        withUnsafeMutableBytes(of: &c.video_mode) { raw in
            let bytes = Array(newCfg.videoMode.utf8.prefix(31))
            for (i, b) in bytes.enumerated() { raw[i] = b }
        }
        _ = prezent_decklink_set_config(core, &c)
        refreshBlackmagic()
    }

    public func updateAtemConfig(_ newCfg: AtemConfigModel) {
        atemConfig = newCfg
        guard let core else { return }
        var c = PrezentAtemConfig()
        c.enabled = newCfg.enabled ? 1 : 0
        c.port = UInt16(clamping: newCfg.port)
        c.last_program_input = Int32(newCfg.lastProgramInput)
        c.last_preview_input = Int32(newCfg.lastPreviewInput)
        c.dsk1_on_air = newCfg.dsk1OnAir ? 1 : 0
        c.dsk2_on_air = newCfg.dsk2OnAir ? 1 : 0
        withUnsafeMutableBytes(of: &c.ip_address) { raw in
            let bytes = Array(newCfg.ipAddress.utf8.prefix(63))
            for (i, b) in bytes.enumerated() { raw[i] = b }
        }
        _ = prezent_atem_set_config(core, &c)
        refreshBlackmagic()
    }

    public func sendAtemCommand(_ kind: String, param: Int = 0) {
        guard let core else { return }
        _ = prezent_atem_send_command(core, kind, Int32(param))
        refreshBlackmagic()
    }

    public func connectAtem() {
        guard let core else { return }
        let rc = prezent_atem_connect(core)
        refreshBlackmagic()
        if rc == PREZENT_OK {
            statusBanner = "Connected to ATEM Switcher (\(atemConfig.lastStatus))"
        } else {
            operatorNotice = atemConfig.lastStatus
        }
    }

    public func disconnectAtem() {
        guard let core else { return }
        _ = prezent_atem_disconnect(core)
        refreshBlackmagic()
    }

    // MARK: - Phase A (ABI v13): Visual Theme Designer, Legal Copyright Overlay, Song Arrangements & Quick Slide Edit

    public func refreshThemesAndCopyright() {
        guard let core else { return }
        var buf = [PrezentThemeConfig](repeating: PrezentThemeConfig(), count: 64)
        let n = Int(prezent_list_theme_configs(core, &buf, Int32(buf.count)))
        var loaded: [ThemeConfigModel] = []
        loaded.reserveCapacity(max(0, n))
        for i in 0..<max(0, n) {
            loaded.append(themeModel(from: buf[i]))
        }
        themeConfigs = loaded

        var fontBuf = [CChar](repeating: 0, count: 4096)
        if prezent_list_available_fonts(core, &fontBuf, fontBuf.count) == PREZENT_OK {
            let names = String(cString: fontBuf)
                .split(separator: "\n")
                .map { String($0) }
                .filter { !$0.isEmpty }
            if !names.isEmpty { availableFonts = names }
        }

        var cc = PrezentCopyrightConfig()
        if prezent_get_copyright_config(core, &cc) == PREZENT_OK {
            var model = CopyrightConfigModel()
            model.mode = Int(cc.mode.rawValue)
            model.fontSizeRatio = cc.font_size_ratio
            model.showTitle = cc.show_title != 0
            model.showAuthor = cc.show_author != 0
            model.showCopyright = cc.show_copyright != 0
            model.showCcli = cc.show_ccli != 0
            model.ccliLicenseNumber = cTupleToString(cc.ccli_license_number, capacity: 32)
            copyrightConfig = model

            syncingCopyrightFromCore = true
            enableCopyrightDisplay = model.mode != 0
            if !model.ccliLicenseNumber.isEmpty || ccliLicenseNumber.isEmpty {
                ccliLicenseNumber = model.ccliLicenseNumber
            }
            switch model.mode {
            case 2: copyrightSlideTarget = "last"
            case 3: copyrightSlideTarget = "first_and_last"
            case 4: copyrightSlideTarget = "all"
            default: copyrightSlideTarget = "first"
            }
            syncingCopyrightFromCore = false
        }
        loadScreenDisplayAssignments()
        loadPhaseCState()
    }

    private func syncLegacyCopyrightPrefsToCore() {
        var cfg = copyrightConfig
        if !enableCopyrightDisplay {
            cfg.mode = 0
        } else {
            switch copyrightSlideTarget {
            case "last": cfg.mode = 2
            case "first_and_last": cfg.mode = 3
            case "all": cfg.mode = 4
            default: cfg.mode = 1
            }
        }
        cfg.ccliLicenseNumber = ccliLicenseNumber
        updateCopyrightConfig(cfg)
    }

    public func updateCopyrightConfig(_ cfg: CopyrightConfigModel) {
        copyrightConfig = cfg
        syncingCopyrightFromCore = true
        enableCopyrightDisplay = cfg.mode != 0
        ccliLicenseNumber = cfg.ccliLicenseNumber
        switch cfg.mode {
        case 2: copyrightSlideTarget = "last"
        case 3: copyrightSlideTarget = "first_and_last"
        case 4: copyrightSlideTarget = "all"
        default: copyrightSlideTarget = "first"
        }
        syncingCopyrightFromCore = false

        guard let core else { return }
        var c = PrezentCopyrightConfig()
        c.mode = PrezentCopyrightDisplayMode(rawValue: UInt32(max(0, min(4, cfg.mode))))
        c.font_size_ratio = cfg.fontSizeRatio
        c.show_title = cfg.showTitle ? 1 : 0
        c.show_author = cfg.showAuthor ? 1 : 0
        c.show_copyright = cfg.showCopyright ? 1 : 0
        c.show_ccli = cfg.showCcli ? 1 : 0
        writeString(cfg.ccliLicenseNumber, toTuple: &c.ccli_license_number, capacity: 32)
        _ = prezent_set_copyright_config(core, &c)
        syncSnapshot()
    }

    @discardableResult
    public func saveThemeConfig(_ theme: ThemeConfigModel) -> String? {
        guard let core else { return nil }
        var c = cThemeConfig(from: theme)
        var outId = [CChar](repeating: 0, count: 64)
        if prezent_save_theme_config(core, &c, &outId, outId.count) == PREZENT_OK {
            let savedId = String(cString: outId)
            refreshThemesAndCopyright()
            syncSnapshot()
            statusBanner = "Saved theme “\(theme.name)”"
            return savedId
        }
        return nil
    }

    public func deleteThemeConfig(_ themeId: String) {
        guard let core, !themeId.isEmpty else { return }
        if prezent_delete_theme(core, themeId) == PREZENT_OK {
            if selectedItemThemeId == themeId { selectedItemThemeId = "" }
            refreshThemesAndCopyright()
            syncSnapshot()
            statusBanner = "Deleted theme"
        }
    }

    public func applyThemeToCurrentItem(_ themeId: String) {
        guard let core, !selectedItemId.isEmpty else { return }
        if prezent_apply_theme_to_item(core, selectedItemId, themeId) == PREZENT_OK {
            selectedItemThemeId = themeId
            syncSnapshot()
            let themeName = themeConfigs.first(where: { $0.id == themeId })?.name ?? "Default Theme"
            statusBanner = "Applied “\(themeName)” to current song"
        }
    }

    public func applyThemeToSchedule(_ themeId: String) {
        guard let core else { return }
        if prezent_apply_theme_to_schedule(core, themeId) == PREZENT_OK {
            selectedItemThemeId = themeId
            syncSnapshot()
            let themeName = themeConfigs.first(where: { $0.id == themeId })?.name ?? "Default Theme"
            statusBanner = "Applied “\(themeName)” to entire schedule"
        }
    }

    public func renderThemePreviewImage(
        theme: ThemeConfigModel,
        sampleText: String,
        copyrightText: String,
        width: Int = 640,
        height: Int = 360
    ) -> NSImage? {
        guard let core, width > 0, height > 0 else { return nil }
        var c = cThemeConfig(from: theme)
        let byteCount = width * height * 4
        var rgba = [UInt8](repeating: 0, count: byteCount)
        let status = prezent_render_theme_preview_rgba(
            core, &c, sampleText, copyrightText, UInt32(width), UInt32(height), &rgba, byteCount
        )
        guard status == PREZENT_OK else { return nil }
        let colorSpace = CGColorSpaceCreateDeviceRGB()
        let bitmapInfo = CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue)
        guard let provider = CGDataProvider(data: Data(rgba) as CFData),
              let cgImage = CGImage(
                width: width,
                height: height,
                bitsPerComponent: 8,
                bitsPerPixel: 32,
                bytesPerRow: width * 4,
                space: colorSpace,
                bitmapInfo: bitmapInfo,
                provider: provider,
                decode: nil,
                shouldInterpolate: true,
                intent: .defaultIntent
              ) else {
            return nil
        }
        return NSImage(cgImage: cgImage, size: NSSize(width: width, height: height))
    }

    public func refreshArrangementsForSelectedItem() {
        guard let core, !selectedItemId.isEmpty else {
            selectedItemArrangements = []
            selectedItemMasterGroups = []
            activeArrangementId = ""
            return
        }
        let masters = fetchSlides(for: selectedItemId)
        var groups: [MasterSectionGroup] = []
        var seen: [String: Int] = [:]
        for sl in masters {
            let lbl = sl.groupLabel.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !lbl.isEmpty else { continue }
            let key = lbl.lowercased()
            if let idx = seen[key] {
                let old = groups[idx]
                groups[idx] = MasterSectionGroup(label: old.label, colorHex: old.colorHex, slideCount: old.slideCount + 1)
            } else {
                seen[key] = groups.count
                groups.append(MasterSectionGroup(label: lbl, colorHex: sl.groupColorHex, slideCount: 1))
            }
        }
        selectedItemMasterGroups = groups

        var arrBuf = [PrezentArrangementInfo](repeating: PrezentArrangementInfo(), count: 32)
        let n = Int(prezent_list_item_arrangements(core, selectedItemId, &arrBuf, Int32(arrBuf.count)))
        var loaded: [SongArrangementModel] = []
        for i in 0..<max(0, n) {
            let a = arrBuf[i]
            let csv = cTupleToString(a.group_sequence_csv, capacity: 1024)
            let seq = csv.split(separator: ",").map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }.filter { !$0.isEmpty }
            loaded.append(SongArrangementModel(
                id: cTupleToString(a.id, capacity: 64),
                itemId: cTupleToString(a.item_id, capacity: 64),
                name: cTupleToString(a.name, capacity: 128),
                groups: seq,
                isDefault: a.is_default != 0,
                effectiveSlideCount: Int(a.effective_slide_count)
            ))
        }
        selectedItemArrangements = loaded

        var activeBuf = [CChar](repeating: 0, count: 64)
        if prezent_get_active_item_arrangement(core, selectedItemId, &activeBuf, activeBuf.count) == PREZENT_OK {
            activeArrangementId = String(cString: activeBuf)
        } else {
            activeArrangementId = ""
        }
    }

    public func saveArrangement(id: String, name: String, groups: [String], setAsDefault: Bool = true) {
        guard let core, !selectedItemId.isEmpty else { return }
        let cleanName = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !cleanName.isEmpty else { return }
        let csv = groups.joined(separator: ",")
        var outId = [CChar](repeating: 0, count: 64)
        if prezent_save_item_arrangement(core, selectedItemId, id, cleanName, csv, setAsDefault, &outId, outId.count) == PREZENT_OK {
            selectedSlides = fetchEffectiveSlides(for: selectedItemId)
            if liveItemId == selectedItemId { liveSlides = selectedSlides }
            refreshArrangementsForSelectedItem()
            syncSnapshot()
            statusBanner = "Saved arrangement “\(cleanName)”"
        }
    }

    public func deleteArrangement(_ arrangementId: String) {
        guard let core, !arrangementId.isEmpty else { return }
        if prezent_delete_item_arrangement(core, arrangementId) == PREZENT_OK {
            selectedSlides = fetchEffectiveSlides(for: selectedItemId)
            if liveItemId == selectedItemId { liveSlides = selectedSlides }
            refreshArrangementsForSelectedItem()
            syncSnapshot()
            statusBanner = "Deleted arrangement"
        }
    }

    public func setActiveArrangement(_ arrangementId: String) {
        guard let core, !selectedItemId.isEmpty else { return }
        if prezent_set_active_item_arrangement(core, selectedItemId, arrangementId) == PREZENT_OK {
            activeArrangementId = arrangementId
            selectedSlides = fetchEffectiveSlides(for: selectedItemId)
            if liveItemId == selectedItemId { liveSlides = selectedSlides }
            refreshArrangementsForSelectedItem()
            syncSnapshot()
        }
    }

    public func updateSlideDetails(
        itemId: String,
        masterSlideIndex: Int,
        text: String,
        groupLabel: String,
        groupColorHex: String,
        notes: String
    ) {
        guard let core, !itemId.isEmpty else { return }
        if prezent_update_slide_details(core, itemId, Int32(masterSlideIndex), text, groupLabel, groupColorHex, notes) == PREZENT_OK {
            if selectedItemId == itemId {
                selectedSlides = fetchEffectiveSlides(for: itemId)
                refreshArrangementsForSelectedItem()
            }
            if liveItemId == itemId {
                liveSlides = fetchEffectiveSlides(for: itemId)
            }
            syncSnapshot()
            statusBanner = "Updated slide live"
        }
    }

    public func insertSlide(
        itemId: String,
        atMasterIndex: Int,
        groupLabel: String,
        groupColorHex: String,
        text: String,
        notes: String = ""
    ) {
        guard let core, !itemId.isEmpty else { return }
        if prezent_insert_slide(core, itemId, Int32(atMasterIndex), groupLabel, groupColorHex, text, notes) == PREZENT_OK {
            if selectedItemId == itemId {
                selectedSlides = fetchEffectiveSlides(for: itemId)
                refreshArrangementsForSelectedItem()
            }
            if liveItemId == itemId {
                liveSlides = fetchEffectiveSlides(for: itemId)
            }
            syncSnapshot()
            statusBanner = "Inserted slide"
        }
    }

    public func deleteSlide(itemId: String, masterSlideIndex: Int) {
        guard let core, !itemId.isEmpty else { return }
        if prezent_delete_slide(core, itemId, Int32(masterSlideIndex)) == PREZENT_OK {
            if selectedItemId == itemId {
                selectedSlides = fetchEffectiveSlides(for: itemId)
                refreshArrangementsForSelectedItem()
            }
            if liveItemId == itemId {
                liveSlides = fetchEffectiveSlides(for: itemId)
            }
            syncSnapshot()
            statusBanner = "Removed slide"
        } else {
            operatorNotice = "Songs must keep at least 1 slide."
        }
    }

    public func openQuickEditForCurrentSlide() {
        if liveItemId == selectedItemId, liveSlideIndex >= 0, liveSlideIndex < selectedSlides.count {
            quickEditSlide = selectedSlides[liveSlideIndex]
        } else if previewItemId == selectedItemId, previewSlideIndex >= 0, previewSlideIndex < selectedSlides.count {
            quickEditSlide = selectedSlides[previewSlideIndex]
        } else if let first = selectedSlides.first {
            quickEditSlide = first
        }
    }

    private func themeModel(from c: PrezentThemeConfig) -> ThemeConfigModel {
        var m = ThemeConfigModel()
        m.id = cTupleToString(c.id, capacity: 64)
        m.name = cTupleToString(c.name, capacity: 128)
        m.layoutStyle = Int(c.layout_style.rawValue)
        m.textAlign = Int(c.text_align.rawValue)
        m.verticalAlign = Int(c.vertical_align.rawValue)
        m.fontWeight = Int(c.font_weight)
        m.fontSizeRatio = c.font_size_ratio
        m.lineSpacingRatio = c.line_spacing_ratio
        m.boxX = c.box_x
        m.boxY = c.box_y
        m.boxW = c.box_w
        m.boxH = c.box_h
        m.outlineWidth = c.outline_width
        m.shadowOffsetX = c.shadow_offset_x
        m.shadowOffsetY = c.shadow_offset_y
        m.transparentBg = c.transparent_bg != 0
        m.drawShadow = c.draw_shadow != 0
        m.uppercase = c.uppercase != 0
        m.fontFamily = cTupleToString(c.font_family, capacity: 64)
        m.textColor = cTupleToString(c.text_color, capacity: 16)
        m.outlineColor = cTupleToString(c.outline_color, capacity: 16)
        m.shadowColor = cTupleToString(c.shadow_color, capacity: 16)
        m.scrimColor = cTupleToString(c.scrim_color, capacity: 16)
        m.backgroundColor = cTupleToString(c.background_color, capacity: 16)
        m.backgroundMediaPath = cTupleToString(c.background_media_path, capacity: 512)
        m.secondaryFontSizeRatio = c.secondary_font_size_ratio > 0.005 ? c.secondary_font_size_ratio : 0.044
        let secColor = cTupleToString(c.secondary_text_color, capacity: 16)
        m.secondaryTextColor = secColor.isEmpty ? "#67E8F9" : secColor
        return m
    }

    private func cThemeConfig(from m: ThemeConfigModel) -> PrezentThemeConfig {
        var c = PrezentThemeConfig()
        writeString(m.id, toTuple: &c.id, capacity: 64)
        writeString(m.name, toTuple: &c.name, capacity: 128)
        c.layout_style = PrezentThemeLayoutStyle(rawValue: UInt32(max(0, min(2, m.layoutStyle))))
        c.text_align = PrezentTextAlign(rawValue: UInt32(max(0, min(2, m.textAlign))))
        c.vertical_align = PrezentVerticalAlign(rawValue: UInt32(max(0, min(2, m.verticalAlign))))
        c.font_weight = Int32(m.fontWeight)
        c.font_size_ratio = m.fontSizeRatio
        c.line_spacing_ratio = m.lineSpacingRatio
        c.box_x = m.boxX
        c.box_y = m.boxY
        c.box_w = m.boxW
        c.box_h = m.boxH
        c.outline_width = m.outlineWidth
        c.shadow_offset_x = m.shadowOffsetX
        c.shadow_offset_y = m.shadowOffsetY
        c.transparent_bg = m.transparentBg ? 1 : 0
        c.draw_shadow = m.drawShadow ? 1 : 0
        c.uppercase = m.uppercase ? 1 : 0
        writeString(m.fontFamily, toTuple: &c.font_family, capacity: 64)
        writeString(m.textColor, toTuple: &c.text_color, capacity: 16)
        writeString(m.outlineColor, toTuple: &c.outline_color, capacity: 16)
        writeString(m.shadowColor, toTuple: &c.shadow_color, capacity: 16)
        writeString(m.scrimColor, toTuple: &c.scrim_color, capacity: 16)
        writeString(m.backgroundColor, toTuple: &c.background_color, capacity: 16)
        writeString(m.backgroundMediaPath, toTuple: &c.background_media_path, capacity: 512)
        c.secondary_font_size_ratio = m.secondaryFontSizeRatio
        writeString(m.secondaryTextColor, toTuple: &c.secondary_text_color, capacity: 16)
        return c
    }

    // MARK: - Phase B (ABI v14): Simultaneous Multi-Output Screens & Foreground Media Transport

    public func loadScreenDisplayAssignments() {
        guard let core else { return }
        var map: [String: Int] = [:]
        for def in Self.logicalOutputDefinitions {
            var idx: Int32 = -1
            if prezent_get_screen_display_assignment(core, def.id, &idx) == PREZENT_OK {
                map[def.id] = Int(idx)
            } else {
                map[def.id] = -1
            }
        }
        screenDisplayAssignments = map
        if let renderer {
            var buf = [CChar](repeating: 0, count: 64)
            if prezent_render_get_ndi_screen_id(renderer, &buf, buf.count) == PREZENT_OK {
                let s = String(cString: buf)
                if !s.isEmpty { ndiSourceScreenId = s }
            }
        }
        refreshActiveScreenOutputs()
        refreshMediaTransportState()
    }

    public func refreshActiveScreenOutputs() {
        guard let renderer else {
            if !activeScreenOutputs.isEmpty { activeScreenOutputs = [] }
            return
        }
        var buf = [PrezentScreenOutputInfo](repeating: PrezentScreenOutputInfo(), count: 16)
        let n = Int(prezent_render_list_active_outputs(renderer, &buf, Int32(buf.count)))
        var list: [ActiveScreenOutputModel] = []
        list.reserveCapacity(max(0, n))
        for i in 0..<max(0, n) {
            let info = buf[i]
            list.append(ActiveScreenOutputModel(
                screenId: cTupleToString(info.screen_id, capacity: 64),
                role: cTupleToString(info.role, capacity: 32),
                displayIndex: Int(info.display_index),
                displayID: info.display_id,
                width: Int(info.width),
                height: Int(info.height),
                isOpen: info.is_open != 0,
                displayConnected: info.display_connected != 0,
                isOnPrimary: info.is_on_primary != 0,
                displayName: cTupleToString(info.display_name, capacity: 128)
            ))
        }
        if list != activeScreenOutputs { activeScreenOutputs = list }
    }

    public func assignScreen(_ screenId: String, toDisplayIndex displayIndex: Int, reopenIfLive: Bool = true) {
        screenDisplayAssignments[screenId] = displayIndex
        if let core {
            _ = prezent_set_screen_display_assignment(core, screenId, Int32(displayIndex))
        }
        if reopenIfLive && activeScreenOutputs.contains(where: { $0.screenId == screenId && $0.isOpen }) {
            if displayIndex < -1 {
                closeScreenOutput(screenId: screenId)
            } else {
                openScreenOutput(screenId: screenId, displayIndex: displayIndex)
            }
        }
    }

    public func openScreenOutput(screenId: String, displayIndex: Int? = nil, role: String? = nil) {
        guard let renderer else {
            operatorNotice = "The graphics engine has not started yet."
            return
        }
        let targetIdx = displayIndex ?? (screenDisplayAssignments[screenId] ?? -1)
        let resolvedRole = role ?? Self.logicalOutputDefinitions.first(where: { $0.id == screenId })?.role ?? "audience"
        if targetIdx == 0 {
            let mainName = attachedDisplays().first?.name ?? "Main Display"
            guard confirmOutputOnMainDisplay(mainName) else { return }
        }
        let rc = prezent_render_open_screen_output(renderer, screenId, Int32(targetIdx), resolvedRole)
        if rc == PREZENT_OK {
            presentGPUFrame()
            let label = Self.logicalOutputDefinitions.first(where: { $0.id == screenId })?.name ?? screenId
            statusBanner = "Opened \(label) output"
        } else if rc == PREZENT_ERR_NOT_FOUND {
            operatorNotice = "Could not open \(screenId): connect an external display or pick a monitor in Settings → Screens."
        } else {
            operatorNotice = "Could not open \(screenId) output (error \(rc.rawValue))."
        }
        refreshAudienceOutputStatus()
    }

    public func closeScreenOutput(screenId: String) {
        guard let renderer else { return }
        _ = prezent_render_close_screen_output(renderer, screenId)
        refreshAudienceOutputStatus()
    }

    public func toggleScreenOutput(screenId: String) {
        if activeScreenOutputs.contains(where: { $0.screenId == screenId && $0.isOpen }) {
            closeScreenOutput(screenId: screenId)
        } else {
            openScreenOutput(screenId: screenId)
        }
    }

    public func closeAllScreenOutputs() {
        guard let renderer else { return }
        _ = prezent_render_close_all_screen_outputs(renderer)
        refreshAudienceOutputStatus()
        statusBanner = "Closed all physical screen outputs"
    }

    public func openAllAssignedScreenOutputs() {
        guard renderer != nil else { return }
        let displays = attachedDisplays()
        var opened = 0
        for def in Self.logicalOutputDefinitions {
            let assigned = screenDisplayAssignments[def.id] ?? -1
            if assigned > 0 && assigned < displays.count {
                openScreenOutput(screenId: def.id, displayIndex: assigned, role: def.role)
                opened += 1
            } else if def.id == "screen_main" && assigned == -1 && displays.count > 1 {
                openScreenOutput(screenId: def.id, displayIndex: -1, role: def.role)
                opened += 1
            }
        }
        if opened == 0 && displays.count <= 1 {
            operatorNotice = "Connect one or more external HDMI/USB-C displays to enable multi-screen outputs."
        } else if opened > 0 {
            statusBanner = "Enabled \(opened) physical screen output\(opened == 1 ? "" : "s")"
        }
    }

    public func setNdiSourceScreen(_ screenId: String) {
        guard !screenId.isEmpty else { return }
        ndiSourceScreenId = screenId
        if let renderer {
            _ = prezent_render_set_ndi_screen_id(renderer, screenId)
            presentGPUFrame()
        }
        let name = Self.logicalOutputDefinitions.first(where: { $0.id == screenId })?.name ?? screenId
        statusBanner = "NDI / DeckLink broadcast source set to \(name)"
    }

    // MARK: - Projector Alignment & Calibration Test Patterns

    public func activeTestPattern(for screenId: String) -> PrezentTestPatternKind {
        if let explicit = screenTestPatterns[screenId] {
            return explicit
        }
        return globalTestPattern
    }

    public func setTestPattern(
        _ pattern: PrezentTestPatternKind,
        screenId: String?,
        customImagePath: String? = nil
    ) {
        let trimmedScreen = screenId?.trimmingCharacters(in: .whitespacesAndNewlines)
        let effectiveScreen: String? = (trimmedScreen?.isEmpty == false) ? trimmedScreen : nil
        let effectivePath = (pattern == .customImage)
            ? (customImagePath ?? customTestPatternPath)
            : nil

        if pattern == .customImage {
            guard let path = effectivePath, !path.isEmpty else { return }
            customTestPatternPath = path
        }

        if let renderer {
            let status: PrezentStatus
            if let sid = effectiveScreen {
                if let path = effectivePath {
                    status = sid.withCString { sidPtr in
                        path.withCString { pathPtr in
                            prezent_render_set_test_pattern(renderer, sidPtr, pattern.rawValue, pathPtr)
                        }
                    }
                } else {
                    status = sid.withCString { sidPtr in
                        prezent_render_set_test_pattern(renderer, sidPtr, pattern.rawValue, nil)
                    }
                }
            } else {
                if let path = effectivePath {
                    status = path.withCString { pathPtr in
                        prezent_render_set_test_pattern(renderer, nil, pattern.rawValue, pathPtr)
                    }
                } else {
                    status = prezent_render_set_test_pattern(renderer, nil, pattern.rawValue, nil)
                }
            }
            guard status == PREZENT_OK else {
                operatorNotice = "Could not apply test pattern '\(pattern.title)'."
                return
            }
        }

        if let sid = effectiveScreen {
            if pattern == .off {
                if globalTestPattern != .off {
                    // Explicit per-screen Off override while other screens keep the global pattern.
                    screenTestPatterns[sid] = .off
                } else {
                    screenTestPatterns.removeValue(forKey: sid)
                }
            } else {
                screenTestPatterns[sid] = pattern
            }
        } else {
            globalTestPattern = pattern
            screenTestPatterns.removeAll()
        }

        presentGPUFrame()

        if pattern == .off {
            statusBanner = "Projector calibration pattern cleared"
        } else {
            let scopeName = effectiveScreen.map { sid in
                screens.first(where: { $0.id == sid })?.name ?? sid
            } ?? "All Screens"
            statusBanner = "Calibration pattern live (\(scopeName)): \(pattern.title)"
        }
    }

    public func clearAllTestPatterns() {
        setTestPattern(.off, screenId: nil)
    }

    @discardableResult
    public func exportTestPatternPNG(
        pattern: PrezentTestPatternKind,
        width: UInt32,
        height: UInt32,
        label: String,
        to path: String
    ) -> Bool {
        let exportPattern = pattern.isProcedural ? pattern : .alignmentGrid
        let ok = label.withCString { lblPtr in
            path.withCString { pathPtr in
                prezent_render_export_test_pattern_png(exportPattern.rawValue, width, height, lblPtr, pathPtr) == PREZENT_OK
            }
        }
        if ok {
            pendingNoticeRevealPath = path
            operatorNotice = "Exported \(width)×\(height) calibration PNG: \(URL(fileURLWithPath: path).lastPathComponent)"
        } else {
            operatorNotice = "Failed to export calibration PNG to \(path)."
        }
        return ok
    }

    public func promptChooseCustomTestPatternImage(screenId: String?) {
        let panel = NSOpenPanel()
        panel.title = "Select Custom Calibration Image"
        panel.message = "Choose a PNG, JPEG, or WebP test chart to project through the screen's live keystone & blend."
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = false
        panel.allowedContentTypes = [.png, .jpeg, .tiff, .bmp, .webP]
        if panel.runModal() == .OK, let url = panel.url {
            setTestPattern(.customImage, screenId: screenId, customImagePath: url.path)
        }
    }

    public func promptExportTestPatternPNG(
        pattern: PrezentTestPatternKind,
        width: UInt32 = 1920,
        height: UInt32 = 1080,
        screenLabel: String = "MAIN SANCTUARY"
    ) {
        let exportPattern = pattern.isProcedural ? pattern : .alignmentGrid
        let panel = NSSavePanel()
        panel.title = "Export Projector Calibration PNG (\(width)×\(height))"
        panel.nameFieldStringValue = "prezent_\(exportPattern.fileSlug)_\(width)x\(height).png"
        panel.allowedContentTypes = [.png]
        panel.canCreateDirectories = true
        if panel.runModal() == .OK, let url = panel.url {
            let finalPath = url.pathExtension.lowercased() == "png" ? url.path : url.path + ".png"
            _ = exportTestPatternPNG(pattern: exportPattern, width: width, height: height, label: screenLabel, to: finalPath)
        }
    }

    public func setActiveMedia(_ path: String, foreground: Bool, endAction: Int = 1) {
        guard let core else { return }
        let action = PrezentMediaEndAction(rawValue: UInt32(max(0, min(2, endAction))))
        _ = prezent_set_active_media_ex(core, path, foreground, action)
        syncSnapshot()
        presentGPUFrame()
        refreshMediaTransportState()
    }

    public func refreshMediaTransportState() {
        guard let renderer else { return }
        var st = PrezentMediaTransportState()
        guard prezent_render_get_media_transport_state(renderer, &st) == PREZENT_OK else { return }
        let model = MediaTransportModel(
            hasMedia: st.has_media != 0,
            isVideo: st.is_video != 0,
            isPlaying: st.is_playing != 0,
            isForeground: st.is_foreground != 0,
            isLooping: st.is_looping != 0,
            isMuted: st.is_muted != 0,
            endAction: Int(st.end_action),
            positionSec: st.position_sec,
            durationSec: st.duration_sec,
            trimInSec: st.trim_in_sec,
            trimOutSec: st.trim_out_sec,
            volume: st.volume,
            mediaPath: cTupleToString(st.media_path, capacity: 512)
        )
        if model != mediaTransport { mediaTransport = model }
    }

    public func mediaPlay() {
        guard let renderer else { return }
        _ = prezent_render_media_play(renderer)
        presentGPUFrame()
        refreshMediaTransportState()
    }

    public func mediaPause() {
        guard let renderer else { return }
        _ = prezent_render_media_pause(renderer)
        refreshMediaTransportState()
    }

    public func mediaTogglePlayPause() {
        if mediaTransport.isPlaying { mediaPause() } else { mediaPlay() }
    }

    public func mediaRestart() {
        mediaSeek(to: mediaTransport.trimInSec)
        mediaPlay()
    }

    public func mediaSeek(to seconds: Double) {
        guard let renderer else { return }
        _ = prezent_render_media_seek(renderer, max(0.0, seconds))
        presentGPUFrame()
        refreshMediaTransportState()
    }

    public func mediaStep(by deltaSeconds: Double) {
        mediaSeek(to: max(0.0, mediaTransport.positionSec + deltaSeconds))
    }

    public func mediaSetVolume(_ volume: Float) {
        guard let renderer else { return }
        _ = prezent_render_media_set_volume(renderer, min(1.0, max(0.0, volume)))
        refreshMediaTransportState()
    }

    public func mediaSetMuted(_ muted: Bool) {
        guard let renderer else { return }
        _ = prezent_render_media_set_muted(renderer, muted)
        refreshMediaTransportState()
    }

    public func mediaSetLoop(_ loop: Bool) {
        guard let renderer else { return }
        _ = prezent_render_media_set_loop(renderer, loop)
        refreshMediaTransportState()
    }

    public func mediaSetTrim(inSec: Double, outSec: Double) {
        guard let renderer else { return }
        _ = prezent_render_media_set_trim(renderer, inSec, outSec)
        refreshMediaTransportState()
    }

    public func mediaSetEndAction(_ action: Int) {
        guard let renderer else { return }
        _ = prezent_render_media_set_end_action(renderer, UInt8(max(0, min(2, action))))
        refreshMediaTransportState()
    }

    public func setSlideAutoAdvance(itemId: String, masterSlideIndex: Int, seconds: Int) {
        guard let core, !itemId.isEmpty else { return }
        _ = prezent_set_slide_auto_advance(core, itemId, Int32(masterSlideIndex), Int32(max(0, min(3600, seconds))))
        syncSnapshot()
    }

    public func getSlideAutoAdvance(itemId: String, masterSlideIndex: Int) -> Int {
        guard let core, !itemId.isEmpty else { return 0 }
        var sec: Int32 = 0
        if prezent_get_slide_auto_advance(core, itemId, Int32(masterSlideIndex), &sec) == PREZENT_OK {
            return Int(sec)
        }
        return 0
    }

    // MARK: - Phase C (ABI v15): Multi-Bus Audio & Worship Pads, Live PCO OAuth + Keychain & Automated Service Intervals

    public func loadPhaseCState() {
        guard let core else { return }
        coreAudioDelayMs = Int(prezent_get_audio_output_delay_ms(core))
        coreAudioNdiEmbed = prezent_get_audio_ndi_embed(core)
        streamAudioDelayMs = Int(prezent_get_stream_audio_delay_ms(core))
        refreshScreenVideoDelays()
        audioMainOutputDelayMs = coreAudioDelayMs
        audioSdiNdiEnabled = coreAudioNdiEmbed
        refreshWorshipPadState()
        refreshCoreServiceIntervals()
        pcoConnected = !(loadKeychainSecret(account: "pco_access_token") ?? "").isEmpty
        loadPhaseDState()
    }

    public func updateAudioBus(id: String, channelStart: Int, channelCount: Int, gainDb: Float, muted: Bool) {
        guard let core else { return }
        if prezent_update_audio_bus(core, id, Int32(channelStart), Int32(channelCount), gainDb, muted) == PREZENT_OK {
            refreshPhase3Controls()
            presentGPUFrame()
        }
    }

    public func setCoreAudioDelayMs(_ ms: Int) {
        let clamped = max(0, min(500, ms))
        coreAudioDelayMs = clamped
        audioMainOutputDelayMs = clamped
        guard let core else { return }
        _ = prezent_set_audio_output_delay_ms(core, Int32(clamped))
        presentGPUFrame()
    }

    public func setCoreAudioNdiEmbed(_ enabled: Bool) {
        coreAudioNdiEmbed = enabled
        audioSdiNdiEnabled = enabled
        guard let core else { return }
        _ = prezent_set_audio_ndi_embed(core, enabled)
        presentGPUFrame()
    }

    public func refreshWorshipPadState() {
        guard let core else { return }
        var st = PrezentWorshipPadState()
        if prezent_get_worship_pad_state(core, &st) == PREZENT_OK {
            let k = cTupleToString(st.key_name, capacity: 8)
            let b = cTupleToString(st.bus_id, capacity: 64)
            worshipPad = WorshipPadModel(
                active: st.active != 0,
                keyName: k.isEmpty ? worshipPad.keyName : k,
                volume: st.volume,
                crossfadeMs: Int(st.crossfade_ms),
                busId: b.isEmpty ? "bus_foh" : b
            )
        }
    }

    public func startWorshipPad(key: String, volume: Float? = nil, crossfadeMs: Int = 2000, busId: String? = nil) {
        guard let core else { return }
        let vol = volume ?? worshipPad.volume
        let bus = busId ?? worshipPad.busId
        if prezent_start_worship_pad(core, key, vol, Int32(crossfadeMs), bus) == PREZENT_OK {
            refreshWorshipPadState()
            presentGPUFrame()
            statusBanner = "Worship Pad playing in Key of \(worshipPad.keyName)"
        }
    }

    public func stopWorshipPad(fadeMs: Int = 2000) {
        guard let core else { return }
        _ = prezent_stop_worship_pad(core, Int32(fadeMs))
        refreshWorshipPadState()
        presentGPUFrame()
        statusBanner = "Fading out Worship Pad"
    }

    public func setWorshipPadVolume(_ volume: Float) {
        let clamped = min(1.0, max(0.0, volume))
        worshipPad.volume = clamped
        if worshipPad.active {
            startWorshipPad(key: worshipPad.keyName, volume: clamped, crossfadeMs: 200, busId: worshipPad.busId)
        }
    }

    public func refreshCoreServiceIntervals() {
        guard let core else { return }
        var buf = [PrezentServiceInterval](repeating: PrezentServiceInterval(), count: 64)
        let n = Int(prezent_list_service_intervals(core, &buf, Int32(buf.count)))
        coreServiceIntervals = (0..<max(0, n)).map { i in
            CoreServiceIntervalModel(
                id: cTupleToString(buf[i].id, capacity: 64),
                name: cTupleToString(buf[i].name, capacity: 128),
                weekday: Int(buf[i].weekday),
                hour24: Int(buf[i].hour_24),
                minute: Int(buf[i].minute),
                enabled: buf[i].enabled != 0,
                actionKind: cTupleToString(buf[i].action_kind, capacity: 32),
                targetId: cTupleToString(buf[i].target_id, capacity: 64)
            )
        }
    }

    public func saveCoreServiceInterval(_ model: CoreServiceIntervalModel) {
        guard let core else { return }
        var iv = PrezentServiceInterval()
        writeString(model.id, toTuple: &iv.id, capacity: 64)
        writeString(model.name, toTuple: &iv.name, capacity: 128)
        iv.weekday = Int32(model.weekday)
        iv.hour_24 = Int32(max(0, min(23, model.hour24)))
        iv.minute = Int32(max(0, min(59, model.minute)))
        iv.enabled = model.enabled ? 1 : 0
        writeString(model.actionKind, toTuple: &iv.action_kind, capacity: 32)
        writeString(model.targetId, toTuple: &iv.target_id, capacity: 64)
        var outId = [CChar](repeating: 0, count: 64)
        if prezent_save_service_interval(core, &iv, &outId, outId.count) == PREZENT_OK {
            refreshCoreServiceIntervals()
            statusBanner = "Saved scheduled service interval “\(model.name)” (\(model.formattedTime))"
        }
    }

    public func deleteCoreServiceInterval(id: String) {
        guard let core else { return }
        if prezent_delete_service_interval(core, id) == PREZENT_OK {
            refreshCoreServiceIntervals()
        }
    }

    // MARK: - Live Planning Center Online (PCO) Loopback OAuth2 PKCE + macOS Keychain

    private static let pcoKeychainService = "com.prezent.pco.oauth"

    private func saveKeychainSecret(_ value: String, account: String) {
        let data = Data(value.utf8)
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: Self.pcoKeychainService,
            kSecAttrAccount as String: account
        ]
        SecItemDelete(query as CFDictionary)
        var item = query
        item[kSecValueData as String] = data
        SecItemAdd(item as CFDictionary, nil)
    }

    private func loadKeychainSecret(account: String) -> String? {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: Self.pcoKeychainService,
            kSecAttrAccount as String: account,
            kSecReturnData as String: true,
            kSecMatchLimit as String: kSecMatchLimitOne
        ]
        var ref: CFTypeRef?
        let status = SecItemCopyMatching(query as CFDictionary, &ref)
        guard status == errSecSuccess, let data = ref as? Data else { return nil }
        return String(data: data, encoding: .utf8)
    }

    private func deleteKeychainSecret(account: String) {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: Self.pcoKeychainService,
            kSecAttrAccount as String: account
        ]
        SecItemDelete(query as CFDictionary)
    }

    public func startPcoOAuthFlow() {
        guard let core else { return }
        let clientId = pcoClientId.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !clientId.isEmpty else {
            pcoStatusMessage = "Enter your Planning Center OAuth Client ID first."
            return
        }

        pcoOAuthTask?.cancel()
        var verBuf = [CChar](repeating: 0, count: 128)
        var chalBuf = [CChar](repeating: 0, count: 128)
        var stateBuf = [CChar](repeating: 0, count: 128)
        guard prezent_pco_generate_pkce(&verBuf, verBuf.count, &chalBuf, chalBuf.count, &stateBuf, stateBuf.count) == PREZENT_OK else {
            pcoStatusMessage = "Failed to generate PKCE credentials."
            return
        }
        let verifier = String(cString: verBuf)
        let challenge = String(cString: chalBuf)
        let state = String(cString: stateBuf)

        var port: UInt16 = 0
        guard prezent_pco_start_oauth_listener(core, state, &port) == PREZENT_OK, port > 0 else {
            pcoStatusMessage = "Could not open local OAuth callback listener."
            return
        }

        let redirectUri = "http://127.0.0.1:\(port)/pco/callback"
        var urlBuf = [CChar](repeating: 0, count: 1024)
        guard prezent_build_pco_oauth_url(clientId, redirectUri, challenge, state, &urlBuf, urlBuf.count) == PREZENT_OK else {
            _ = prezent_pco_stop_oauth_listener(core)
            pcoStatusMessage = "Could not build Planning Center authorization URL."
            return
        }
        let authUrlStr = String(cString: urlBuf)
        guard let authUrl = URL(string: authUrlStr) else { return }

        pcoConnecting = true
        pcoStatusMessage = "Waiting for Planning Center sign-in in browser (127.0.0.1:\(port))…"
        NSWorkspace.shared.open(authUrl)

        pcoOAuthTask = Task { @MainActor [weak self] in
            guard let self else { return }
            defer {
                if let c = self.core { _ = prezent_pco_stop_oauth_listener(c) }
                self.pcoConnecting = false
            }
            for _ in 0..<240 {
                if Task.isCancelled { return }
                try? await Task.sleep(nanoseconds: 500_000_000)
                guard let c = self.core else { return }
                var codeBuf = [CChar](repeating: 0, count: 512)
                var ready: UInt8 = 0
                if prezent_pco_poll_oauth_code(c, &codeBuf, codeBuf.count, &ready) == PREZENT_OK && ready != 0 {
                    let code = String(cString: codeBuf)
                    await self.exchangePcoAuthorizationCode(clientId: clientId, code: code, verifier: verifier, redirectUri: redirectUri)
                    return
                }
            }
            self.pcoStatusMessage = "Planning Center sign-in timed out."
        }
    }

    private func exchangePcoAuthorizationCode(clientId: String, code: String, verifier: String, redirectUri: String) async {
        guard let url = URL(string: "https://api.planningcenteronline.com/oauth/token") else { return }
        pcoStatusMessage = "Exchanging OAuth token…"
        var req = URLRequest(url: url)
        req.httpMethod = "POST"
        req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        let bodyDict: [String: String] = [
            "grant_type": "authorization_code",
            "client_id": clientId,
            "code": code,
            "redirect_uri": redirectUri,
            "code_verifier": verifier
        ]
        req.httpBody = try? JSONSerialization.data(withJSONObject: bodyDict)

        do {
            let (data, resp) = try await URLSession.shared.data(for: req)
            let http = resp as? HTTPURLResponse
            guard http?.statusCode == 200,
                  let obj = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
                  let accessToken = obj["access_token"] as? String, !accessToken.isEmpty else {
                pcoStatusMessage = "Planning Center token exchange failed (HTTP \(http?.statusCode ?? 0))."
                return
            }
            saveKeychainSecret(accessToken, account: "pco_access_token")
            if let refresh = obj["refresh_token"] as? String, !refresh.isEmpty {
                saveKeychainSecret(refresh, account: "pco_refresh_token")
            }
            pcoConnected = true
            pcoStatusMessage = "Connected to Planning Center (token saved in Keychain)."
            await fetchPcoServiceTypes()
        } catch {
            pcoStatusMessage = "Planning Center token exchange error: \(error.localizedDescription)"
        }
    }

    public func disconnectPco() {
        pcoOAuthTask?.cancel()
        if let core { _ = prezent_pco_stop_oauth_listener(core) }
        deleteKeychainSecret(account: "pco_access_token")
        deleteKeychainSecret(account: "pco_refresh_token")
        pcoConnected = false
        pcoConnecting = false
        pcoServiceTypes = []
        pcoUpcomingPlans = []
        pcoStatusMessage = "Disconnected from Planning Center."
    }

    public func fetchPcoServiceTypes() async {
        guard let token = loadKeychainSecret(account: "pco_access_token"), !token.isEmpty else {
            pcoConnected = false
            pcoStatusMessage = "Connect Planning Center first."
            return
        }
        guard let url = URL(string: "https://api.planningcenteronline.com/services/v2/service_types?per_page=50") else { return }
        var req = URLRequest(url: url)
        req.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization")
        do {
            let (data, resp) = try await URLSession.shared.data(for: req)
            guard (resp as? HTTPURLResponse)?.statusCode == 200 else {
                pcoStatusMessage = "Could not load PCO service types (HTTP \((resp as? HTTPURLResponse)?.statusCode ?? 0))."
                return
            }
            var buf = [PrezentPcoServiceType](repeating: PrezentPcoServiceType(), count: 64)
            let count: Int = data.withUnsafeBytes { raw in
                guard let base = raw.baseAddress?.assumingMemoryBound(to: CChar.self) else { return 0 }
                return Int(prezent_pco_parse_service_types_json(base, raw.count, &buf, Int32(buf.count)))
            }
            pcoServiceTypes = (0..<max(0, count)).map { i in
                PcoServiceTypeModel(
                    id: cTupleToString(buf[i].id, capacity: 64),
                    name: cTupleToString(buf[i].name, capacity: 128)
                )
            }
            if let first = pcoServiceTypes.first {
                if pcoSelectedServiceTypeId.isEmpty { pcoSelectedServiceTypeId = first.id }
                await fetchPcoPlans(serviceTypeId: pcoSelectedServiceTypeId)
            }
            pcoStatusMessage = "Loaded \(pcoServiceTypes.count) Planning Center service type(s)."
        } catch {
            pcoStatusMessage = "PCO fetch error: \(error.localizedDescription)"
        }
    }

    public func fetchPcoPlans(serviceTypeId: String) async {
        guard !serviceTypeId.isEmpty, let token = loadKeychainSecret(account: "pco_access_token"), !token.isEmpty else { return }
        pcoSelectedServiceTypeId = serviceTypeId
        guard let url = URL(string: "https://api.planningcenteronline.com/services/v2/service_types/\(serviceTypeId)/plans?filter=future&per_page=15") else { return }
        var req = URLRequest(url: url)
        req.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization")
        do {
            let (data, resp) = try await URLSession.shared.data(for: req)
            guard (resp as? HTTPURLResponse)?.statusCode == 200 else { return }
            var buf = [PrezentPcoPlanSummary](repeating: PrezentPcoPlanSummary(), count: 32)
            let count: Int = data.withUnsafeBytes { raw in
                guard let base = raw.baseAddress?.assumingMemoryBound(to: CChar.self) else { return 0 }
                return Int(prezent_pco_parse_plans_json(serviceTypeId, base, raw.count, &buf, Int32(buf.count)))
            }
            pcoUpcomingPlans = (0..<max(0, count)).map { i in
                PcoPlanSummaryModel(
                    id: cTupleToString(buf[i].id, capacity: 64),
                    serviceTypeId: cTupleToString(buf[i].service_type_id, capacity: 64),
                    title: cTupleToString(buf[i].title, capacity: 128),
                    dates: cTupleToString(buf[i].dates, capacity: 64),
                    sortDate: cTupleToString(buf[i].sort_date, capacity: 32)
                )
            }
        } catch {
            pcoStatusMessage = "Could not fetch PCO plans: \(error.localizedDescription)"
        }
    }

    public func importPcoPlan(serviceTypeId: String, planId: String) async {
        guard let core, let token = loadKeychainSecret(account: "pco_access_token"), !token.isEmpty else { return }
        guard let url = URL(string: "https://api.planningcenteronline.com/services/v2/service_types/\(serviceTypeId)/plans/\(planId)/items?include=song,arrangement&per_page=100") else { return }
        pcoStatusMessage = "Importing Planning Center plan…"
        var req = URLRequest(url: url)
        req.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization")
        do {
            let (data, resp) = try await URLSession.shared.data(for: req)
            guard (resp as? HTTPURLResponse)?.statusCode == 200 else {
                pcoStatusMessage = "Failed to download PCO plan items (HTTP \((resp as? HTTPURLResponse)?.statusCode ?? 0))."
                return
            }
            var res = PrezentPcoSyncResult()
            let st: PrezentStatus = data.withUnsafeBytes { raw in
                guard let base = raw.baseAddress?.assumingMemoryBound(to: CChar.self) else { return PREZENT_ERR_INVALID_ARG }
                return prezent_import_pco_plan_json(core, base, raw.count, &res)
            }
            let msg = cTupleToString(res.message, capacity: 256)
            pcoStatusMessage = msg.isEmpty ? (st == PREZENT_OK ? "Imported PCO plan." : "Plan import failed.") : msg
            if res.ok != 0 {
                refreshSchedule()
                refreshLibrary()
                statusBanner = pcoStatusMessage
            }
        } catch {
            pcoStatusMessage = "PCO import error: \(error.localizedDescription)"
        }
    }

    // MARK: - Phase D (ABI v16): Bilingual, Watch Folders, Undo/Redo, Stage Layout Editor, Transitions, LAN Sync, Captions, Booth Lock & Pre-Flight

    public func loadPhaseDState() {
        guard let core else { return }
        let tk = Int(prezent_get_transition_kind(core).rawValue)
        transitionKind = TransitionKindOption(rawValue: tk) ?? .dissolve
        refreshUndoRedoState()
        refreshStageLayout()
        refreshWatchFolders(setupMonitors: true)
        refreshMediaAssets()
        refreshSyncConfig()
        refreshBoothLockStatus()
    }

    // Tier 3.1 & 4.3: Bilingual Secondary Text + ChordPro Musician Chords & Transposer
    public func updateSlideBilingualAndChords(
        itemId: String,
        masterSlideIndex: Int,
        secondaryText: String,
        chordsText: String
    ) {
        guard let core, !itemId.isEmpty else { return }
        if prezent_update_slide_bilingual_and_chords(core, itemId, Int32(masterSlideIndex), secondaryText, chordsText) == PREZENT_OK {
            if selectedItemId == itemId {
                selectedSlides = fetchEffectiveSlides(for: itemId)
            }
            if liveItemId == itemId {
                liveSlides = fetchEffectiveSlides(for: itemId)
            }
            syncSnapshot()
            presentGPUFrame()
            statusBanner = "Updated slide bilingual / chord data"
        }
    }

    public func transposeChordPro(_ chordpro: String, semitones: Int, nashvilleMode: Bool = false, songKey: String = "") -> String {
        var outBuf = [CChar](repeating: 0, count: 4096)
        let rc = prezent_transpose_chordpro(chordpro, Int32(semitones), nashvilleMode, songKey, &outBuf, outBuf.count)
        return rc == PREZENT_OK ? String(cString: outBuf) : chordpro
    }

    // Tier 3.2: Watch Folders & Smart Media Library
    public func refreshWatchFolders(setupMonitors: Bool = false) {
        guard let core else { return }
        var buf = [PrezentWatchFolderInfo](repeating: PrezentWatchFolderInfo(), count: 64)
        let n = Int(prezent_list_watch_folders(core, &buf, Int32(buf.count)))
        watchFolders = (0..<max(0, n)).map { i in
            WatchFolderModel(
                id: cTupleToString(buf[i].id, capacity: 64),
                folderPath: cTupleToString(buf[i].folder_path, capacity: 512),
                label: cTupleToString(buf[i].label, capacity: 128),
                defaultTag: cTupleToString(buf[i].default_tag, capacity: 32),
                enabled: buf[i].enabled != 0,
                itemCount: Int(buf[i].item_count)
            )
        }
        if setupMonitors {
            rebuildWatchFolderMonitors()
        }
    }

    public func addWatchFolder(path: String, label: String = "", defaultTag: String = "Motion") {
        guard let core, !path.isEmpty else { return }
        var outId = [CChar](repeating: 0, count: 64)
        if prezent_add_watch_folder(core, path, label, defaultTag, &outId, outId.count) == PREZENT_OK {
            scanWatchFolders()
            rebuildWatchFolderMonitors()
            statusBanner = "Added watch folder “\(label.isEmpty ? URL(fileURLWithPath: path).lastPathComponent : label)”"
        }
    }

    public func removeWatchFolder(id: String) {
        guard let core, !id.isEmpty else { return }
        if prezent_remove_watch_folder(core, id) == PREZENT_OK {
            refreshWatchFolders(setupMonitors: true)
            refreshMediaAssets()
            statusBanner = "Removed watch folder"
        }
    }

    public func scanWatchFolders() {
        guard core != nil else { return }
        Task { @MainActor [weak self] in
            let total = await self?.runCoreJob { ptr -> Int32 in
                var count: Int32 = 0
                _ = prezent_scan_watch_folders(ptr, &count)
                return count
            }
            guard let self else { return }
            self.refreshWatchFolders()
            self.refreshMediaAssets()
            if let total {
                self.statusBanner = "Media library indexed: \(total) asset\(total == 1 ? "" : "s")"
            }
        }
    }

    public func scanWatchFoldersSync() -> Int {
        guard let core else { return 0 }
        var count: Int32 = 0
        _ = prezent_scan_watch_folders(core, &count)
        refreshWatchFolders()
        refreshMediaAssets()
        return Int(count)
    }

    public func refreshMediaAssets(tagFilter: String? = nil, query: String? = nil) {
        guard let core else { return }
        let tag = tagFilter ?? mediaAssetTagFilter
        let q = query ?? mediaAssetSearchQuery
        var buf = [PrezentMediaAssetInfo](repeating: PrezentMediaAssetInfo(), count: 256)
        let n = Int(prezent_list_media_assets(core, tag, q, &buf, Int32(buf.count)))
        mediaAssets = (0..<max(0, n)).map { i in
            MediaAssetModel(
                id: cTupleToString(buf[i].id, capacity: 64),
                filePath: cTupleToString(buf[i].file_path, capacity: 512),
                folderId: cTupleToString(buf[i].folder_id, capacity: 64),
                title: cTupleToString(buf[i].title, capacity: 128),
                mediaKind: cTupleToString(buf[i].media_kind, capacity: 16),
                tag: cTupleToString(buf[i].tag, capacity: 32),
                fileSizeBytes: buf[i].file_size_bytes,
                mtimeSec: buf[i].mtime_sec
            )
        }
    }

    public func setMediaAssetTag(assetId: String, tag: String) {
        guard let core, !assetId.isEmpty else { return }
        if prezent_set_media_asset_tag(core, assetId, tag) == PREZENT_OK {
            refreshMediaAssets()
        }
    }

    private func stopWatchFolderMonitors() {
        for src in watchFolderSources { src.cancel() }
        watchFolderSources.removeAll()
        watchFolderFds.removeAll()
    }

    private func rebuildWatchFolderMonitors() {
        stopWatchFolderMonitors()
        for folder in watchFolders where folder.enabled {
            let fd = open(folder.folderPath, O_EVTONLY)
            guard fd >= 0 else { continue }
            let src = DispatchSource.makeFileSystemObjectSource(
                fileDescriptor: fd,
                eventMask: [.write, .rename, .delete],
                queue: DispatchQueue.main
            )
            src.setEventHandler { [weak self] in
                self?.scanWatchFolders()
            }
            src.setCancelHandler {
                close(fd)
            }
            src.resume()
            watchFolderSources.append(src)
            watchFolderFds.append(fd)
        }
    }

    // Tier 3.3: Bounded 50-Step Undo / Redo Command Stack
    public func refreshUndoRedoState() {
        guard let core else { return }
        let u = prezent_can_undo(core)
        let r = prezent_can_redo(core)
        if u != canUndo { canUndo = u }
        if r != canRedo { canRedo = r }
        var uBuf = [CChar](repeating: 0, count: 128)
        var rBuf = [CChar](repeating: 0, count: 128)
        let uLbl = u && prezent_get_undo_label(core, &uBuf, uBuf.count) == PREZENT_OK ? String(cString: uBuf) : ""
        let rLbl = r && prezent_get_redo_label(core, &rBuf, rBuf.count) == PREZENT_OK ? String(cString: rBuf) : ""
        if uLbl != undoLabel { undoLabel = uLbl }
        if rLbl != redoLabel { redoLabel = rLbl }
    }

    public func performUndo() {
        guard let core, canUndo else { return }
        var lbl = [CChar](repeating: 0, count: 128)
        if prezent_undo(core, &lbl, lbl.count) == PREZENT_OK {
            let text = String(cString: lbl)
            refreshSchedule()
            refreshThemesAndCopyright()
            if !selectedItemId.isEmpty {
                selectedSlides = fetchEffectiveSlides(for: selectedItemId)
                refreshArrangementsForSelectedItem()
            }
            if !liveItemId.isEmpty {
                liveSlides = fetchEffectiveSlides(for: liveItemId)
            }
            syncSnapshot()
            presentGPUFrame()
            statusBanner = text.isEmpty ? "Undid last edit" : "Undo: \(text)"
        }
    }

    public func performRedo() {
        guard let core, canRedo else { return }
        var lbl = [CChar](repeating: 0, count: 128)
        if prezent_redo(core, &lbl, lbl.count) == PREZENT_OK {
            let text = String(cString: lbl)
            refreshSchedule()
            refreshThemesAndCopyright()
            if !selectedItemId.isEmpty {
                selectedSlides = fetchEffectiveSlides(for: selectedItemId)
                refreshArrangementsForSelectedItem()
            }
            if !liveItemId.isEmpty {
                liveSlides = fetchEffectiveSlides(for: liveItemId)
            }
            syncSnapshot()
            presentGPUFrame()
            statusBanner = text.isEmpty ? "Redid edit" : "Redo: \(text)"
        }
    }

    // Tier 3.4: Custom Stage Display Layout Editor
    public func refreshStageLayout() {
        guard let core else { return }
        var cfg = PrezentStageLayoutConfig()
        guard prezent_get_active_stage_layout(core, &cfg) == PREZENT_OK else { return }
        var model = StageLayoutConfigModel()
        model.id = cTupleToString(cfg.id, capacity: 64)
        model.name = cTupleToString(cfg.name, capacity: 128)
        model.isActive = cfg.is_active != 0
        let count = max(0, min(8, Int(cfg.widget_count)))
        var list: [StageWidgetRectModel] = []
        withUnsafePointer(to: &cfg.widgets) { ptr in
            ptr.withMemoryRebound(to: PrezentStageWidgetRect.self, capacity: 8) { arr in
                for i in 0..<count {
                    let w = arr[i]
                    let col = cTupleToString(w.color, capacity: 16)
                    list.append(StageWidgetRectModel(
                        widgetId: cTupleToString(w.widget_id, capacity: 32),
                        visible: w.visible != 0,
                        x: w.x,
                        y: w.y,
                        w: w.w,
                        h: w.h,
                        fontScale: w.font_scale > 0.1 ? w.font_scale : 1.0,
                        colorHex: col.isEmpty ? "#F8FAFC" : col
                    ))
                }
            }
        }
        model.widgets = list
        stageLayout = model
    }

    public func saveStageLayout(_ model: StageLayoutConfigModel) {
        guard let core else { return }
        var cfg = PrezentStageLayoutConfig()
        writeString(model.id.isEmpty ? "stage_default" : model.id, toTuple: &cfg.id, capacity: 64)
        writeString(model.name.isEmpty ? "Custom Stage Layout" : model.name, toTuple: &cfg.name, capacity: 128)
        cfg.is_active = 1
        let count = min(8, model.widgets.count)
        cfg.widget_count = Int32(count)
        withUnsafeMutablePointer(to: &cfg.widgets) { ptr in
            ptr.withMemoryRebound(to: PrezentStageWidgetRect.self, capacity: 8) { arr in
                for i in 0..<count {
                    let m = model.widgets[i]
                    var w = PrezentStageWidgetRect()
                    writeString(m.widgetId, toTuple: &w.widget_id, capacity: 32)
                    w.visible = m.visible ? 1 : 0
                    w.x = max(0.0, min(0.95, m.x))
                    w.y = max(0.0, min(0.95, m.y))
                    w.w = max(0.05, min(1.0, m.w))
                    w.h = max(0.01, min(1.0, m.h))
                    w.font_scale = max(0.5, min(2.5, m.fontScale))
                    writeString(m.colorHex, toTuple: &w.color, capacity: 16)
                    arr[i] = w
                }
            }
        }
        if prezent_save_stage_layout(core, &cfg) == PREZENT_OK {
            refreshStageLayout()
            presentGPUFrame()
            statusBanner = "Saved Stage Display layout (updated HDMI & /stage)"
        }
    }

    public func resetStageLayoutToDefault() {
        guard let core else { return }
        if prezent_reset_stage_layout_default(core) == PREZENT_OK {
            refreshStageLayout()
            presentGPUFrame()
            statusBanner = "Reset Stage Display layout to default"
        }
    }

    // Tier 3.5: Global & Per-Slide Transitions
    public func setTransitionKind(_ kind: TransitionKindOption) {
        transitionKind = kind
        guard let core else { return }
        _ = prezent_set_transition_kind(core, kind.cValue)
        syncSnapshot()
        presentGPUFrame()
    }

    public func setSlideTransition(
        itemId: String,
        masterSlideIndex: Int,
        hasOverride: Bool,
        kind: TransitionKindOption,
        durationMs: Int
    ) {
        guard let core, !itemId.isEmpty else { return }
        if prezent_set_slide_transition(core, itemId, Int32(masterSlideIndex), hasOverride, kind.cValue, UInt32(max(0, min(5000, durationMs)))) == PREZENT_OK {
            if selectedItemId == itemId { selectedSlides = fetchEffectiveSlides(for: itemId) }
            if liveItemId == itemId { liveSlides = fetchEffectiveSlides(for: itemId) }
            syncSnapshot()
        }
    }

    // Tier 4.1: Zero-Config LAN Multi-Machine Sync ("Network Link")
    public func refreshSyncConfig() {
        guard let core else { return }
        var cfg = PrezentSyncConfig()
        guard prezent_sync_get_config(core, &cfg) == PREZENT_OK else { return }
        syncConfig = SyncConfigModel(
            role: SyncRoleOption(rawValue: Int(cfg.role)) ?? .off,
            mirrorLiveCues: cfg.mirror_live_cues != 0,
            syncLibraryDeltas: cfg.sync_library_deltas != 0,
            leaderUrl: cTupleToString(cfg.leader_url, capacity: 256),
            accessToken: cTupleToString(cfg.access_token, capacity: 128),
            lastStatus: cTupleToString(cfg.last_status, capacity: 256)
        )
        configureLanSyncPolling()
    }

    public func saveSyncConfig(_ cfgModel: SyncConfigModel) {
        guard let core else { return }
        var cfg = PrezentSyncConfig()
        cfg.role = Int32(cfgModel.role.rawValue)
        cfg.mirror_live_cues = cfgModel.mirrorLiveCues ? 1 : 0
        cfg.sync_library_deltas = cfgModel.syncLibraryDeltas ? 1 : 0
        writeString(cfgModel.leaderUrl.trimmingCharacters(in: .whitespacesAndNewlines), toTuple: &cfg.leader_url, capacity: 256)
        writeString(cfgModel.accessToken.trimmingCharacters(in: .whitespacesAndNewlines), toTuple: &cfg.access_token, capacity: 128)
        writeString(cfgModel.lastStatus, toTuple: &cfg.last_status, capacity: 256)
        if prezent_sync_set_config(core, &cfg) == PREZENT_OK {
            refreshSyncConfig()
            if cfgModel.role == .leader && !stageServerRunning {
                toggleStageServer()
            }
            statusBanner = "Network Link role set to \(cfgModel.role.title)"
        }
    }

    private func configureLanSyncPolling() {
        lanSyncTask?.cancel()
        lanSyncTask = nil
        guard syncConfig.role == .follower,
              !syncConfig.leaderUrl.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else {
            return
        }
        lanSyncTask = Task { @MainActor [weak self] in
            while !Task.isCancelled {
                await self?.pollLeaderStateOnce()
                try? await Task.sleep(nanoseconds: 350_000_000)
            }
        }
    }

    public func pollLeaderStateOnce() async {
        guard let core, syncConfig.role == .follower, syncConfig.mirrorLiveCues else { return }
        let base = syncConfig.leaderUrl.trimmingCharacters(in: .whitespacesAndNewlines).trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        guard !base.isEmpty, let url = URL(string: "\(base)/v1/sync/state") else { return }
        var req = URLRequest(url: url)
        req.timeoutInterval = 2.0
        if !syncConfig.accessToken.isEmpty {
            req.setValue("Bearer \(syncConfig.accessToken)", forHTTPHeaderField: "Authorization")
        }
        do {
            let (data, resp) = try await URLSession.shared.data(for: req)
            guard (resp as? HTTPURLResponse)?.statusCode == 200 else { return }
            let rc: PrezentStatus = data.withUnsafeBytes { raw in
                guard let ptr = raw.baseAddress?.assumingMemoryBound(to: CChar.self) else { return PREZENT_ERR_INVALID_ARG }
                return prezent_sync_apply_leader_state_json(core, ptr, raw.count)
            }
            if rc == PREZENT_OK {
                syncSnapshot()
                presentGPUFrame()
            }
        } catch {
            // Transient network miss — next tick retries silently without blocking the booth.
        }
    }

    public func syncLibraryDeltaFromLeaderNow() async {
        guard let core, syncConfig.role == .follower else { return }
        let base = syncConfig.leaderUrl.trimmingCharacters(in: .whitespacesAndNewlines).trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        guard !base.isEmpty else { return }
        isSyncingNow = true
        defer { isSyncingNow = false }
        let query = lastSyncDeltaIso.isEmpty ? "" : "?since=\(lastSyncDeltaIso)"
        guard let url = URL(string: "\(base)/v1/sync/delta\(query)") else { return }
        var req = URLRequest(url: url)
        req.timeoutInterval = 8.0
        if !syncConfig.accessToken.isEmpty {
            req.setValue("Bearer \(syncConfig.accessToken)", forHTTPHeaderField: "Authorization")
        }
        do {
            let (data, resp) = try await URLSession.shared.data(for: req)
            guard (resp as? HTTPURLResponse)?.statusCode == 200 else {
                syncConfig.lastStatus = "Sync failed (HTTP \((resp as? HTTPURLResponse)?.statusCode ?? 0))"
                return
            }
            var result = PrezentSyncDeltaResult()
            let rc: PrezentStatus = data.withUnsafeBytes { raw in
                guard let ptr = raw.baseAddress?.assumingMemoryBound(to: CChar.self) else { return PREZENT_ERR_INVALID_ARG }
                return prezent_sync_import_delta_json(core, ptr, raw.count, &result)
            }
            let msg = cTupleToString(result.message, capacity: 256)
            syncConfig.lastStatus = msg.isEmpty ? (rc == PREZENT_OK ? "Synced" : "Sync failed") : msg
            if result.ok != 0 {
                refreshLibrary()
                refreshSchedule()
                syncSnapshot()
                statusBanner = syncConfig.lastStatus
            }
        } catch {
            syncConfig.lastStatus = "Sync error: \(error.localizedDescription)"
        }
    }

    // Tier 4.2: Live Captions Microphone Bridge
    public func startLiveMicCaptions() {
        setLiveCaptionsEnabled(true)
        liveCaptionsEngine.start { [weak self] text, isFinal in
            self?.pushLiveCaption(text, isFinal: isFinal)
        }
    }

    public func stopLiveMicCaptions() {
        liveCaptionsEngine.stop()
    }

    // Tier 4.4: Volunteer Booth Lock / Safe Operate Mode
    public func refreshBoothLockStatus() {
        guard let core else { return }
        var locked: UInt8 = 0
        var hasPin: UInt8 = 0
        if prezent_get_booth_lock_status(core, &locked, &hasPin) == PREZENT_OK {
            isBoothLocked = locked != 0
            boothLockHasPin = hasPin != 0
        }
    }

    public func lockBooth(pin: String = "") {
        guard let core else { return }
        if prezent_set_booth_lock(core, true, pin) == PREZENT_OK {
            refreshBoothLockStatus()
            statusBanner = boothLockHasPin
                ? "Booth Lock active (PIN protected — destructive edits hidden)"
                : "Booth Lock active (Safe Operate Mode)"
        }
    }

    @discardableResult
    public func unlockBooth(pin: String = "") -> Bool {
        guard let core else { return false }
        let rc = prezent_unlock_booth(core, pin)
        refreshBoothLockStatus()
        if rc == PREZENT_OK {
            statusBanner = "Booth Unlocked — full editing enabled"
            return true
        }
        return false
    }

    // Tier 4.5: 1-Click Sunday Pre-Flight Check (Core + macOS OS Checks)
    public func runPreflightCheck() {
        var checks: [PreflightCheckModel] = []
        if let core {
            var buf = [PrezentPreflightCheckItem](repeating: PrezentPreflightCheckItem(), count: 32)
            let n = Int(prezent_run_preflight_check(core, &buf, Int32(buf.count)))
            for i in 0..<max(0, n) {
                let it = buf[i]
                checks.append(PreflightCheckModel(
                    id: cTupleToString(it.id, capacity: 64),
                    category: cTupleToString(it.category, capacity: 32),
                    title: cTupleToString(it.title, capacity: 128),
                    detail: cTupleToString(it.detail, capacity: 256),
                    status: PreflightStatusLevel(rawValue: Int(it.status.rawValue)) ?? .warn,
                    actionHint: cTupleToString(it.action_hint, capacity: 64)
                ))
            }
        }
        // OS-level checks: External Displays, Keep-Awake Assertion, and Firewall
        let externalDisplays = connectedDisplays.filter { !$0.isPrimary }
        checks.append(PreflightCheckModel(
            id: "os_displays",
            category: "Displays",
            title: "External Projector / Stage Displays",
            detail: externalDisplays.isEmpty
                ? "Only primary Mac display detected. Connect an HDMI/USB-C projector or open Configure Screens."
                : "\(externalDisplays.count) external display\(externalDisplays.count == 1 ? "" : "s") ready (\(externalDisplays.map(\.name).joined(separator: ", "))).",
            status: externalDisplays.isEmpty ? .warn : .pass,
            actionHint: "open_screens"
        ))
        checks.append(PreflightCheckModel(
            id: "os_keep_awake",
            category: "Power",
            title: "Display & System Sleep Protection",
            detail: isSleepPreventionActive
                ? "Active — macOS display dimming and idle sleep are blocked while Prezent is open."
                : "Sleep protection is turned off. Enable it to prevent projector sleep during the sermon.",
            status: isSleepPreventionActive ? .pass : .warn,
            actionHint: "enable_keep_awake"
        ))
        if stageServerRunning {
            let fwPass = !firewallDiagnosis.isBlocking
            checks.append(PreflightCheckModel(
                id: "os_firewall",
                category: "Firewall",
                title: "macOS Application Firewall",
                detail: fwPass
                    ? "Local Wi-Fi server is reachable on port \(stageServerPort)."
                    : "macOS Firewall may block incoming connections on port \(stageServerPort).",
                status: fwPass ? .pass : .warn,
                actionHint: "fix_firewall"
            ))
        }
        preflightChecks = checks
    }

    public func handlePreflightAction(_ hint: String) {
        switch hint {
        case "open_screens":
            showPreflightCheck = false
            showConfigureScreens = true
        case "open_settings_general":
            showPreflightCheck = false
            openSettings(tab: .general)
        case "open_network":
            showPreflightCheck = false
            openSettings(tab: .network)
        case "open_watch_folders":
            showPreflightCheck = false
            showWatchFoldersSheet = true
        case "enable_keep_awake":
            preventSleepWhileOpen = true
            applySleepPreventionSetting()
            runPreflightCheck()
        case "reset_timers":
            for t in timers { resetTimer(t.id) }
            runPreflightCheck()
        case "fix_firewall":
            openSystemFirewallSettings()
        default:
            break
        }
    }

    private func writeString<T>(_ str: String, toTuple tuple: inout T, capacity: Int) {
        withUnsafeMutableBytes(of: &tuple) { raw in
            raw.initializeMemory(as: UInt8.self, repeating: 0)
            let bytes = Array(str.utf8.prefix(max(0, capacity - 1)))
            for (i, b) in bytes.enumerated() { raw[i] = b }
        }
    }

    private func cTupleToString<T>(_ tuple: T, capacity: Int) -> String {
        withUnsafePointer(to: tuple) {
            $0.withMemoryRebound(to: CChar.self, capacity: capacity) { String(cString: $0) }
        }
    }
}
