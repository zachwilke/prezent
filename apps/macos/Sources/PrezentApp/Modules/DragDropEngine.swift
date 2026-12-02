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

    public static let acceptedDropTypes: [UTType] = [.fileURL, .plainText, .utf8PlainText, .url]

    @Published public var activePayload: PrezentDragPayload?
    @Published public var hoveredScheduleSlot: Int?
    @Published public var isScheduleContainerHovered: Bool = false
    @Published public var isMediaTargetHovered: Bool = false
    @Published public var isAudioTargetHovered: Bool = false
    @Published public var isMonitorTargetHovered: Bool = false

    private init() {}

    /// Starts an internal drag and returns an NSItemProvider carrying the encoded payload.
    public func beginDrag(_ payload: PrezentDragPayload) -> NSItemProvider {
        activePayload = payload
        return NSItemProvider(object: payload.encodedString as NSString)
    }

    public func clearHoverState() {
        hoveredScheduleSlot = nil
        isScheduleContainerHovered = false
        isMediaTargetHovered = false
        isAudioTargetHovered = false
        isMonitorTargetHovered = false
    }

    public func endDrag() {
        activePayload = nil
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
    public static func extractDroppedPayloads(
        from info: DropInfo,
        activeInternal: PrezentDragPayload?,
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

/// DropDelegate attached to each Schedule/Playlist row for pixel-accurate top/bottom insertion lines.
public struct ScheduleRowDropDelegate: DropDelegate {
    public let rowIndex: Int
    public let rowHeight: CGFloat
    public let store: EngineStore
    public let coordinator: PrezentDragCoordinator

    @MainActor
    private func insertionSlot(for info: DropInfo) -> Int {
        // Upper half drops BEFORE this row; lower half drops AFTER this row.
        return info.location.y < (rowHeight * 0.5) ? rowIndex : (rowIndex + 1)
    }

    public func validateDrop(info: DropInfo) -> Bool {
        info.hasItemsConforming(to: PrezentDragCoordinator.acceptedDropTypes)
    }

    public func dropEntered(info: DropInfo) {
        let slot = insertionSlot(for: info)
        if coordinator.hoveredScheduleSlot != slot {
            coordinator.hoveredScheduleSlot = slot
        }
        coordinator.isScheduleContainerHovered = true
    }

    public func dropUpdated(info: DropInfo) -> DropProposal? {
        let slot = insertionSlot(for: info)
        if coordinator.hoveredScheduleSlot != slot {
            coordinator.hoveredScheduleSlot = slot
        }
        if case .scheduleRow = coordinator.activePayload {
            return DropProposal(operation: .move)
        }
        return DropProposal(operation: .copy)
    }

    public func dropExited(info: DropInfo) {
        let topSlot = rowIndex
        let bottomSlot = rowIndex + 1
        if coordinator.hoveredScheduleSlot == topSlot || coordinator.hoveredScheduleSlot == bottomSlot {
            coordinator.hoveredScheduleSlot = nil
        }
    }

    public func performDrop(info: DropInfo) -> Bool {
        let slot = insertionSlot(for: info)
        let active = coordinator.activePayload
        coordinator.endDrag()

        PrezentDragCoordinator.extractDroppedPayloads(from: info, activeInternal: active) { payloads, fileUrls in
            store.handleScheduleDrop(payloads: payloads, fileUrls: fileUrls, insertAt: slot)
        }
        return true
    }
}

/// DropDelegate for the empty space below the last Schedule row (always drops cleanly at end of list).
public struct ScheduleEndDropDelegate: DropDelegate {
    public let store: EngineStore
    public let coordinator: PrezentDragCoordinator

    public func validateDrop(info: DropInfo) -> Bool {
        info.hasItemsConforming(to: PrezentDragCoordinator.acceptedDropTypes)
    }

    public func dropEntered(info: DropInfo) {
        coordinator.hoveredScheduleSlot = store.scheduleItems.count
        coordinator.isScheduleContainerHovered = true
    }

    public func dropUpdated(info: DropInfo) -> DropProposal? {
        coordinator.hoveredScheduleSlot = store.scheduleItems.count
        if case .scheduleRow = coordinator.activePayload {
            return DropProposal(operation: .move)
        }
        return DropProposal(operation: .copy)
    }

    public func dropExited(info: DropInfo) {
        if coordinator.hoveredScheduleSlot == store.scheduleItems.count {
            coordinator.hoveredScheduleSlot = nil
        }
        coordinator.isScheduleContainerHovered = false
    }

    public func performDrop(info: DropInfo) -> Bool {
        let slot = store.scheduleItems.count
        let active = coordinator.activePayload
        coordinator.endDrag()

        PrezentDragCoordinator.extractDroppedPayloads(from: info, activeInternal: active) { payloads, fileUrls in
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
        info.hasItemsConforming(to: [.fileURL, .plainText])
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
        let active = coordinator.activePayload
        coordinator.endDrag()
        PrezentDragCoordinator.extractDroppedPayloads(from: info, activeInternal: active) { payloads, fileUrls in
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
