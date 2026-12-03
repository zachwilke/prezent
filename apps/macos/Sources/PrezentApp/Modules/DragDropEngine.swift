import AppKit
import Foundation
import SwiftUI
import UniformTypeIdentifiers

/// Strongly-typed internal drag payloads for rock-solid macOS SwiftUI drag-and-drop.
public enum PrezentDragPayload: Equatable, Sendable {
    case scheduleRow(index: Int, itemId: String)
    case libraryItem(itemId: String)
    case scripture(abbrev: String, query: String)
    case mediaFile(path: String)
    case theme(id: String)

    public var encodedString: String {
        switch self {
        case let .scheduleRow(index, itemId): return "prezent-schedule:\(index)|\(itemId)"
        case let .libraryItem(itemId):        return "prezent-item:\(itemId)"
        case let .scripture(abbrev, query):   return "prezent-scripture:\(abbrev)|\(query)"
        case let .mediaFile(path):            return "prezent-media:\(path)"
        case let .theme(id):                  return "prezent-theme:\(id)"
        }
    }

    public static func decode(_ raw: String) -> PrezentDragPayload? {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.hasPrefix("prezent-schedule:") {
            let body = String(trimmed.dropFirst("prezent-schedule:".count))
            let parts = body.split(separator: "|", maxSplits: 1)
            if parts.count == 2, let idx = Int(parts[0]) {
                return .scheduleRow(index: idx, itemId: String(parts[1]))
            }
        } else if trimmed.hasPrefix("prezent-item:") {
            let itemId = String(trimmed.dropFirst("prezent-item:".count))
            if !itemId.isEmpty { return .libraryItem(itemId: itemId) }
        } else if trimmed.hasPrefix("prezent-scripture:") {
            let body = String(trimmed.dropFirst("prezent-scripture:".count))
            let parts = body.split(separator: "|", maxSplits: 1)
            if parts.count == 2 {
                return .scripture(abbrev: String(parts[0]), query: String(parts[1]))
            }
        } else if trimmed.hasPrefix("prezent-media:") {
            let path = String(trimmed.dropFirst("prezent-media:".count))
            if !path.isEmpty { return .mediaFile(path: path) }
        } else if trimmed.hasPrefix("prezent-theme:") {
            let id = String(trimmed.dropFirst("prezent-theme:".count))
            if !id.isEmpty { return .theme(id: id) }
        }
        return nil
    }
}

/// Shared @MainActor drag coordinator:
/// - Eliminates async NSItemProvider races during internal drags
/// - Enables instant synchronous DropProposal (.move vs .copy)
/// - Guarantees zero stuck insertion indicators or drop-target borders
@MainActor
public final class PrezentDragCoordinator: ObservableObject {
    public static let shared = PrezentDragCoordinator()

    /// Marks a drag that started inside Prezent (declared in the app bundle's Info.plist, see
    /// packaging/macos/build_dmg.sh). It is only a hint for hover feedback: what is dropped is
    /// decided by `verifiedPayload(for:)` or by the drag's own item providers, neither of which
    /// depends on the declaration being present.
    public static let internalDragType = UTType(exportedAs: "org.prezent.internal-drag")
    private static let internalPasteboardType = NSPasteboard.PasteboardType(internalDragType.identifier)

    public static let acceptedDropTypes: [UTType] = [.fileURL, .plainText, .utf8PlainText, .url, internalDragType]

    @Published public var activePayload: PrezentDragPayload?
    @Published public var hoveredScheduleSlot: Int?
    @Published public var isScheduleContainerHovered: Bool = false
    @Published public var isMediaTargetHovered: Bool = false
    @Published public var isAudioTargetHovered: Bool = false
    @Published public var isMonitorTargetHovered: Bool = false
    /// True while the drag over the schedule is this app's own (row dimming, move cursor).
    @Published public var isInternalDragOverSchedule: Bool = false

    private var dragSerial: UInt64 = 0
    /// Change count of the drag pasteboard for the drag started by the last `beginDrag`; nil until
    /// AppKit has written that drag to the pasteboard. Every new drag (by any app) changes the
    /// count, so a remembered payload can never be mistaken for a later drag's — however long ago
    /// it was remembered — and no expiry timer is needed.
    private var dragPasteboardGeneration: Int?

    private init() {}

    /// Starts an internal drag and returns an NSItemProvider carrying the encoded payload.
    public func beginDrag(_ payload: PrezentDragPayload) -> NSItemProvider {
        activePayload = payload
        dragPasteboardGeneration = nil
        dragSerial &+= 1
        let serial = dragSerial
        let countBeforeDrag = NSPasteboard(name: .drag).changeCount
        // AppKit fills the drag pasteboard right after this closure returns. Only a count that
        // moved since then is recorded: if it has not (the drag never started), the payload stays
        // unverified and a drop is resolved from its item providers instead.
        DispatchQueue.main.async { [weak self] in
            MainActor.assumeIsolated {
                guard let self, self.dragSerial == serial else { return }
                let count = NSPasteboard(name: .drag).changeCount
                if count != countBeforeDrag { self.dragPasteboardGeneration = count }
            }
        }
        let encoded = payload.encodedString
        let provider = NSItemProvider(object: encoded as NSString)
        provider.registerDataRepresentation(forTypeIdentifier: Self.internalDragType.identifier, visibility: .all) { completion in
            completion(Data(encoded.utf8), nil)
            return nil
        }
        return provider
    }

    private func payloadTrust(for info: DropInfo) -> DragPayloadTrust {
        guard activePayload != nil else { return .none }
        let pasteboard = NSPasteboard(name: .drag)
        let generation = pasteboard.changeCount
        let carriesFiles = info.hasItemsConforming(to: [.fileURL])
        // Called on every hover update: the type marker is only looked up when the pasteboard
        // generation does not already prove the drag is ours.
        let needsMarker = !carriesFiles && dragPasteboardGeneration != generation
        let carriesMarker = needsMarker && (info.hasItemsConforming(to: [Self.internalDragType])
            || (pasteboard.types ?? []).contains(Self.internalPasteboardType))
        return OperatorSafety.dragPayloadTrust(
            hasPayload: true,
            boundGeneration: dragPasteboardGeneration,
            currentGeneration: generation,
            carriesInternalMarker: carriesMarker,
            carriesFiles: carriesFiles
        )
    }

    /// For hover feedback only (move cursor, hiding the bar on a no-op move).
    public func hoverPayload(for info: DropInfo) -> PrezentDragPayload? {
        payloadTrust(for: info) == .none ? nil : activePayload
    }

    /// The payload remembered at drag start, only when the drag being dropped is provably the one
    /// this app started. A cancelled internal drag leaves `activePayload` set, so anything less
    /// would treat the next thing dropped (a Finder file, text from another app, a drag from a
    /// second copy of Prezent) as the old item.
    public func verifiedPayload(for info: DropInfo) -> PrezentDragPayload? {
        payloadTrust(for: info) == .verified ? activePayload : nil
    }

    public func clearHoverState() {
        hoveredScheduleSlot = nil
        isScheduleContainerHovered = false
        isInternalDragOverSchedule = false
        isMediaTargetHovered = false
        isAudioTargetHovered = false
        isMonitorTargetHovered = false
    }

    public func endDrag() {
        activePayload = nil
        dragPasteboardGeneration = nil
        clearHoverState()
    }

    /// Pure, off-by-one-free conversion from an insertion slot (0...count) to the exact
    /// destination index expected by `prezent_reorder_schedule_item(from, to)`.
    /// Returns `nil` when dropping right back onto the item's own position (no-op).
    public static func targetReorderIndex(from sourceIndex: Int, insertionSlot: Int, count: Int) -> Int? {
        guard count > 1, sourceIndex >= 0, sourceIndex < count else { return nil }
        let clampedSlot = max(0, min(insertionSlot, count))
        if clampedSlot == sourceIndex || clampedSlot == sourceIndex + 1 {
            return nil
        }
        return clampedSlot > sourceIndex ? (clampedSlot - 1) : clampedSlot
    }

    /// Extracts file URLs or internal text payloads from NSItemProviders safely on @MainActor.
    /// `remembered` is the payload noted when this app last started a drag: text carried by the
    /// drop only counts as an internal payload when it is exactly that one, so "prezent-item:…"
    /// text from another app (or another copy of Prezent, with another library) is never acted on.
    public static func extractDroppedPayloads(
        from info: DropInfo,
        activeInternal: PrezentDragPayload?,
        remembered: PrezentDragPayload? = nil,
        completion: @escaping @MainActor ([PrezentDragPayload], [URL]) -> Void
    ) {
        // Fast path: internal drag already known synchronously (zero NSItemProvider race!)
        if let internalPayload = activeInternal {
            completion([internalPayload], [])
            return
        }

        let providers = info.itemProviders(for: acceptedDropTypes)
        guard !providers.isEmpty else {
            completion([], [])
            return
        }

        let group = DispatchGroup()
        let lock = NSLock()
        var payloads: [PrezentDragPayload] = []
        var fileUrls: [URL] = []

        for provider in providers {
            if provider.hasItemConformingToTypeIdentifier(UTType.fileURL.identifier) {
                group.enter()
                provider.loadItem(forTypeIdentifier: UTType.fileURL.identifier, options: nil) { item, _ in
                    defer { group.leave() }
                    var resolvedUrl: URL?
                    if let data = item as? Data {
                        resolvedUrl = URL(dataRepresentation: data, relativeTo: nil)
                    } else if let url = item as? URL {
                        resolvedUrl = url
                    } else if let str = item as? String {
                        resolvedUrl = URL(string: str) ?? URL(fileURLWithPath: str)
                    }
                    if let url = resolvedUrl, url.isFileURL {
                        lock.lock()
                        fileUrls.append(url)
                        lock.unlock()
                    }
                }
            } else if provider.canLoadObject(ofClass: NSString.self) {
                group.enter()
                provider.loadObject(ofClass: NSString.self) { obj, _ in
                    defer { group.leave() }
                    guard let raw = obj as? String else { return }
                    if let parsed = PrezentDragPayload.decode(raw) {
                        guard parsed == remembered else { return }
                        lock.lock()
                        payloads.append(parsed)
                        lock.unlock()
                    } else if raw.hasPrefix("file://"), let url = URL(string: raw), url.isFileURL {
                        lock.lock()
                        fileUrls.append(url)
                        lock.unlock()
                    }
                }
            }
        }

        group.notify(queue: .main) {
            completion(payloads, fileUrls)
        }
    }
}

/// Single container-level DropDelegate for the entire Schedule/Playlist list.
/// Eliminates all row-seam dropExited flicker and vertical layout feedback loops:
/// rows stay at fixed y = topPadding + index * rowHeight while the insertion bar renders as a zero-shift overlay!
public struct ScheduleListDropDelegate: DropDelegate {
    public let rowHeight: CGFloat
    public let topPadding: CGFloat
    public let store: EngineStore
    public let coordinator: PrezentDragCoordinator

    private let boundaryHysteresis: CGFloat = 4.0

    @MainActor
    private func computeSlot(for info: DropInfo, applyHysteresis: Bool) -> Int {
        let count = store.scheduleItems.count
        guard count > 0 else { return 0 }

        guard rowHeight > 0, info.location.y.isFinite else { return count }   // Int(NaN/inf) traps
        let y = info.location.y - topPadding
        if applyHysteresis, let current = coordinator.hoveredScheduleSlot, current >= 0, current <= count {
            let lowerKeep = (CGFloat(current) - 0.5) * rowHeight - boundaryHysteresis
            let upperKeep = (CGFloat(current) + 0.5) * rowHeight + boundaryHysteresis
            if y >= lowerKeep && y <= upperKeep {
                return current
            }
        }
        let raw = Int(floor((y + rowHeight * 0.5) / rowHeight))
        return max(0, min(raw, count))
    }

    @MainActor
    @discardableResult
    private func updateVisualSlot(for info: DropInfo) -> PrezentDragPayload? {
        // Nil for an external file / foreign drag, even if an old internal payload is remembered.
        let active = coordinator.hoverPayload(for: info)

        let slot = computeSlot(for: info, applyHysteresis: true)
        var visualSlot: Int? = slot
        if case let .scheduleRow(fromIndex, _) = active {
            if PrezentDragCoordinator.targetReorderIndex(
                from: fromIndex,
                insertionSlot: slot,
                count: store.scheduleItems.count
            ) == nil {
                visualSlot = nil
            }
        }
        if coordinator.hoveredScheduleSlot != visualSlot {
            coordinator.hoveredScheduleSlot = visualSlot
        }
        if !coordinator.isScheduleContainerHovered {
            coordinator.isScheduleContainerHovered = true
        }
        let isInternal = (active != nil)
        if coordinator.isInternalDragOverSchedule != isInternal {
            coordinator.isInternalDragOverSchedule = isInternal
        }
        return active
    }

    public func validateDrop(info: DropInfo) -> Bool {
        info.hasItemsConforming(to: PrezentDragCoordinator.acceptedDropTypes)
    }

    public func dropEntered(info: DropInfo) {
        updateVisualSlot(for: info)
    }

    public func dropUpdated(info: DropInfo) -> DropProposal? {
        if case .scheduleRow = updateVisualSlot(for: info) {
            return DropProposal(operation: .move)
        }
        return DropProposal(operation: .copy)
    }

    public func dropExited(info: DropInfo) {
        coordinator.hoveredScheduleSlot = nil
        coordinator.isScheduleContainerHovered = false
        coordinator.isInternalDragOverSchedule = false
    }

    public func performDrop(info: DropInfo) -> Bool {
        let active = coordinator.verifiedPayload(for: info)
        let remembered = coordinator.activePayload
        let slot = computeSlot(for: info, applyHysteresis: false)
        coordinator.endDrag()

        PrezentDragCoordinator.extractDroppedPayloads(from: info, activeInternal: active, remembered: remembered) { payloads, fileUrls in
            store.handleScheduleDrop(payloads: payloads, fileUrls: fileUrls, insertAt: slot)
        }
        return true
    }
}

/// DropDelegate for Media Bin & Live Stage Monitor (accepts Finder video/image drops directly onto GPU background).
public struct MediaFileDropDelegate: DropDelegate {
    public let store: EngineStore
    public let coordinator: PrezentDragCoordinator
    public let isMonitor: Bool

    public func validateDrop(info: DropInfo) -> Bool {
        info.hasItemsConforming(to: [.fileURL, .plainText, PrezentDragCoordinator.internalDragType])
    }

    public func dropEntered(info: DropInfo) {
        if isMonitor { coordinator.isMonitorTargetHovered = true }
        else { coordinator.isMediaTargetHovered = true }
    }

    public func dropUpdated(info: DropInfo) -> DropProposal? {
        DropProposal(operation: .copy)
    }

    public func dropExited(info: DropInfo) {
        if isMonitor { coordinator.isMonitorTargetHovered = false }
        else { coordinator.isMediaTargetHovered = false }
    }

    public func performDrop(info: DropInfo) -> Bool {
        let active = coordinator.verifiedPayload(for: info)
        let remembered = coordinator.activePayload
        coordinator.endDrag()
        PrezentDragCoordinator.extractDroppedPayloads(from: info, activeInternal: active, remembered: remembered) { payloads, fileUrls in
            for p in payloads {
                if case let .mediaFile(path) = p {
                    store.setActiveMediaBackground(path)
                }
            }
            for url in fileUrls {
                store.handleDroppedFileUrl(url, preferAudioBus: nil, insertScheduleAt: nil)
            }
        }
        return true
    }
}

/// DropDelegate for Audio Bin (accepts Finder .wav/.mp3/.m4a/.aiff/.flac drops straight onto active bus).
public struct AudioFileDropDelegate: DropDelegate {
    public let store: EngineStore
    public let coordinator: PrezentDragCoordinator
    public let busId: String

    public func validateDrop(info: DropInfo) -> Bool {
        info.hasItemsConforming(to: [.fileURL])
    }

    public func dropEntered(info: DropInfo) {
        coordinator.isAudioTargetHovered = true
    }

    public func dropUpdated(info: DropInfo) -> DropProposal? {
        DropProposal(operation: .copy)
    }

    public func dropExited(info: DropInfo) {
        coordinator.isAudioTargetHovered = false
    }

    public func performDrop(info: DropInfo) -> Bool {
        coordinator.endDrag()
        PrezentDragCoordinator.extractDroppedPayloads(from: info, activeInternal: nil) { _, fileUrls in
            for url in fileUrls {
                store.handleDroppedFileUrl(url, preferAudioBus: busId, insertScheduleAt: nil)
            }
        }
        return true
    }
}

/// Crisp Luminous Prism Cyan horizontal insertion bar shown at the exact drop slot in Schedule/Playlist.
public struct ScheduleDropInsertionBar: View {
    public init() {}

    public var body: some View {
        HStack(spacing: 0) {
            Circle()
                .fill(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .frame(width: 7, height: 7)
            Rectangle()
                .fill(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                .frame(height: 2.5)
        }
        .shadow(color: BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.65), radius: 3)
        .padding(.horizontal, 6)
        .allowsHitTesting(false)
    }
}
