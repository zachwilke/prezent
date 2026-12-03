import AppKit
import SwiftUI

/// Persisted resizable panel dimensions for both Studio (Pro-Style) and Classic (EasyWorship-Style) workspaces.
/// Every section remembers its exact size across launches, clamps safely to window bounds,
/// and supports double-click-to-reset on any divider or View → Reset Panel Sizes.
@MainActor
public final class PrezentPanelLayoutPrefs: ObservableObject {
    public static let shared = PrezentPanelLayoutPrefs()

    // Studio Mode persisted dimensions
    @Published public var studioLeftWidth: CGFloat = PrezentPanelLayoutPrefs.load("studio.leftWidth", default: 240) {
        didSet { PrezentPanelLayoutPrefs.save(studioLeftWidth, key: "studio.leftWidth") }
    }
    @Published public var studioLibrariesHeight: CGFloat = PrezentPanelLayoutPrefs.load("studio.librariesHeight", default: 122) {
        didSet { PrezentPanelLayoutPrefs.save(studioLibrariesHeight, key: "studio.librariesHeight") }
    }
    @Published public var studioRightWidth: CGFloat = PrezentPanelLayoutPrefs.load("studio.rightWidth", default: 380) {
        didSet { PrezentPanelLayoutPrefs.save(studioRightWidth, key: "studio.rightWidth") }
    }
    @Published public var studioLiveMonitorHeight: CGFloat = PrezentPanelLayoutPrefs.load("studio.liveMonitorHeight", default: 205) {
        didSet { PrezentPanelLayoutPrefs.save(studioLiveMonitorHeight, key: "studio.liveMonitorHeight") }
    }
    @Published public var studioBottomHeight: CGFloat = PrezentPanelLayoutPrefs.load("studio.bottomHeight", default: 152) {
        didSet { PrezentPanelLayoutPrefs.save(studioBottomHeight, key: "studio.bottomHeight") }
    }

    // Classic Mode persisted dimensions
    @Published public var classicLeftWidth: CGFloat = PrezentPanelLayoutPrefs.load("classic.leftWidth", default: 245) {
        didSet { PrezentPanelLayoutPrefs.save(classicLeftWidth, key: "classic.leftWidth") }
    }
    @Published public var classicPreviewRatio: CGFloat = PrezentPanelLayoutPrefs.load("classic.previewRatio", default: 0.48) {
        didSet { PrezentPanelLayoutPrefs.save(classicPreviewRatio, key: "classic.previewRatio") }
    }
    @Published public var classicPreviewMonitorHeight: CGFloat = PrezentPanelLayoutPrefs.load("classic.previewMonitorHeight", default: 176) {
        didSet { PrezentPanelLayoutPrefs.save(classicPreviewMonitorHeight, key: "classic.previewMonitorHeight") }
    }
    @Published public var classicLiveMonitorHeight: CGFloat = PrezentPanelLayoutPrefs.load("classic.liveMonitorHeight", default: 176) {
        didSet { PrezentPanelLayoutPrefs.save(classicLiveMonitorHeight, key: "classic.liveMonitorHeight") }
    }
    @Published public var classicBottomHeight: CGFloat = PrezentPanelLayoutPrefs.load("classic.bottomHeight", default: 168) {
        didSet { PrezentPanelLayoutPrefs.save(classicBottomHeight, key: "classic.bottomHeight") }
    }

    private init() {}

    public func resetAll() {
        withAnimation(.easeInOut(duration: 0.16)) {
            studioLeftWidth = 240
            studioLibrariesHeight = 122
            studioRightWidth = 380
            studioLiveMonitorHeight = 205
            studioBottomHeight = 152
            classicLeftWidth = 245
            classicPreviewRatio = 0.48
            classicPreviewMonitorHeight = 176
            classicLiveMonitorHeight = 176
            classicBottomHeight = 168
        }
    }

    private static func load(_ suffix: String, default fallback: CGFloat) -> CGFloat {
        let key = "prezent.layout.\(suffix)"
        if let num = UserDefaults.standard.object(forKey: key) as? Double, num > 0 {
            return CGFloat(num)
        }
        return fallback
    }

    private static func save(_ value: CGFloat, key suffix: String) {
        UserDefaults.standard.set(Double(value), forKey: "prezent.layout.\(suffix)")
    }
}

@MainActor
private enum ResizeCursorCoordinator {
    private static var activeHandles: [(id: UUID, axis: PrezentResizeHandle.Axis)] = []
    private static var pushed = false

    static func setActive(_ active: Bool, id: UUID, axis: PrezentResizeHandle.Axis) {
        activeHandles.removeAll { $0.id == id }
        if active {
            activeHandles.append((id, axis))
        }
        if let top = activeHandles.last {
            let cursor: NSCursor = (top.axis == .vertical) ? .resizeLeftRight : .resizeUpDown
            if !pushed {
                cursor.push()
                pushed = true
            } else {
                cursor.set()
            }
        } else if pushed {
            NSCursor.pop()
            pushed = false
        }
    }
}

/// Interactive zero-jitter panel splitter handle for macOS SwiftUI.
/// - Generous 7 pt hit zone over a crisp 1 pt divider that glows Prism Cyan on hover/drag
/// - Native macOS resize cursor (left-right or up-down)
/// - Double-click to snap back to default size
public struct PrezentResizeHandle: View {
    public enum Axis {
        case horizontal // horizontal bar dragged UP/DOWN to resize top & bottom panes
        case vertical   // vertical bar dragged LEFT/RIGHT to resize left & right panes
    }

    let axis: Axis
    @Binding var value: CGFloat
    let range: ClosedRange<CGFloat>
    let defaultValue: CGFloat
    var inverted: Bool = false
    var scaleFactor: CGFloat = 1.0 // e.g. 1.0 for pixel bindings, or 1/containerWidth for ratio bindings

    @State private var handleID = UUID()
    @State private var dragStartValue: CGFloat?
    @State private var isHovered: Bool = false
    @State private var isDragging: Bool = false

    public init(
        axis: Axis,
        value: Binding<CGFloat>,
        range: ClosedRange<CGFloat>,
        defaultValue: CGFloat,
        inverted: Bool = false,
        scaleFactor: CGFloat = 1.0
    ) {
        self.axis = axis
        self._value = value
        self.range = range
        self.defaultValue = defaultValue
        self.inverted = inverted
        self.scaleFactor = scaleFactor
    }

    private var active: Bool { isHovered || isDragging }

    public var body: some View {
        ZStack {
            // Hairline border + active cyan highlight
            Rectangle()
                .fill(active ? BrandTokens.BrandAccents.prismCyan.swiftUIColor : BrandTokens.Surface.borderSubtle.swiftUIColor)
                .frame(
                    width: axis == .vertical ? (active ? 2 : 1) : nil,
                    height: axis == .horizontal ? (active ? 2 : 1) : nil
                )

            // Subtle centered grip pill visible on hover/drag
            if active {
                Capsule()
                    .fill(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                    .frame(
                        width: axis == .vertical ? 3 : 32,
                        height: axis == .vertical ? 32 : 3
                    )
                    .shadow(color: BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.45), radius: 3)
            }
        }
        .frame(
            width: axis == .vertical ? 7 : nil,
            height: axis == .horizontal ? 7 : nil
        )
        .frame(
            maxWidth: axis == .horizontal ? .infinity : nil,
            maxHeight: axis == .vertical ? .infinity : nil
        )
        .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor.opacity(0.001))
        .contentShape(Rectangle())
        .onHover { hovering in
            isHovered = hovering
            ResizeCursorCoordinator.setActive(isHovered || isDragging, id: handleID, axis: axis)
        }
        .onDisappear {
            isHovered = false
            isDragging = false
            ResizeCursorCoordinator.setActive(false, id: handleID, axis: axis)
        }
        .gesture(
            DragGesture(minimumDistance: 1, coordinateSpace: .global)
                .onChanged { gesture in
                    if dragStartValue == nil {
                        dragStartValue = value
                        isDragging = true
                        ResizeCursorCoordinator.setActive(true, id: handleID, axis: axis)
                    }
                    let rawDelta = (axis == .vertical) ? gesture.translation.width : gesture.translation.height
                    let signedDelta = (inverted ? -rawDelta : rawDelta) * scaleFactor
                    let base = dragStartValue ?? value
                    let clamped = min(max(base + signedDelta, range.lowerBound), range.upperBound)
                    if abs(clamped - value) > 0.0001 {
                        value = clamped
                    }
                }
                .onEnded { _ in
                    dragStartValue = nil
                    isDragging = false
                    ResizeCursorCoordinator.setActive(isHovered, id: handleID, axis: axis)
                }
        )
        .onTapGesture(count: 2) {
            withAnimation(.easeInOut(duration: 0.15)) {
                value = min(max(defaultValue, range.lowerBound), range.upperBound)
            }
        }
        .help("Drag to resize · Double-click to reset")
    }
}
