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
    @Published public var studioBottomHeight: CGFloat = PrezentPanelLayoutPrefs.load("studio.bottomHeight.v2", default: 240) {
        didSet { PrezentPanelLayoutPrefs.save(studioBottomHeight, key: "studio.bottomHeight.v2") }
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
    @Published public var classicBottomHeight: CGFloat = PrezentPanelLayoutPrefs.load("classic.bottomHeight.v2", default: 250) {
        didSet { PrezentPanelLayoutPrefs.save(classicBottomHeight, key: "classic.bottomHeight.v2") }
    }

    private init() {}

    public func resetAll() {
        withAnimation(.easeInOut(duration: 0.16)) {
            studioLeftWidth = 240
            studioLibrariesHeight = 122
            studioRightWidth = 380
            studioLiveMonitorHeight = 205
            studioBottomHeight = 240
            classicLeftWidth = 245
            classicPreviewRatio = 0.48
            classicPreviewMonitorHeight = 176
            classicLiveMonitorHeight = 176
            classicBottomHeight = 250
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

/// Native AppKit NSView splitter for rock-solid macOS pointer tracking:
/// - True OS cursor rects (NSCursor.resizeLeftRight / .resizeUpDown)
/// - Screen-space NSEvent.mouseLocation drag tracking (zero jitter, never cancels during layout)
/// - Instant double-click-to-reset without competing with drag gestures
private final class NativeSplitterNSView: NSView {
    var axis: PrezentResizeHandle.Axis = .horizontal {
        didSet {
            if oldValue != axis {
                window?.invalidateCursorRects(for: self)
                needsDisplay = true
            }
        }
    }
    var onDragStart: (() -> Void)?
    var onDragDelta: ((CGFloat) -> Void)?
    var onDragEnd: (() -> Void)?
    var onDoubleClick: (() -> Void)?

    private var isHovered = false
    private var isDragging = false
    private var dragStartScreenPoint: NSPoint = .zero
    private var trackingAreaRef: NSTrackingArea?

    override var acceptsFirstResponder: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        if let existing = trackingAreaRef {
            removeTrackingArea(existing)
        }
        let area = NSTrackingArea(
            rect: bounds,
            options: [.mouseEnteredAndExited, .activeInKeyWindow, .inVisibleRect],
            owner: self,
            userInfo: nil
        )
        addTrackingArea(area)
        trackingAreaRef = area
    }

    override func resetCursorRects() {
        super.resetCursorRects()
        let cursor: NSCursor = (axis == .vertical) ? .resizeLeftRight : .resizeUpDown
        addCursorRect(bounds, cursor: cursor)
    }

    override func mouseEntered(with event: NSEvent) {
        isHovered = true
        needsDisplay = true
    }

    override func mouseExited(with event: NSEvent) {
        isHovered = false
        needsDisplay = true
    }

    override func mouseDown(with event: NSEvent) {
        if event.clickCount == 2 {
            onDoubleClick?()
            return
        }
        isDragging = true
        dragStartScreenPoint = NSEvent.mouseLocation
        onDragStart?()
        (axis == .vertical ? NSCursor.resizeLeftRight : NSCursor.resizeUpDown).push()
        needsDisplay = true
    }

    override func mouseDragged(with event: NSEvent) {
        guard isDragging else { return }
        let cur = NSEvent.mouseLocation
        // Cocoa screen Y grows upward; convert to top-down delta (+Y when dragging down, +X when dragging right)
        let rawDelta: CGFloat = (axis == .vertical)
            ? (cur.x - dragStartScreenPoint.x)
            : (dragStartScreenPoint.y - cur.y)
        onDragDelta?(rawDelta)
    }

    override func mouseUp(with event: NSEvent) {
        guard isDragging else { return }
        NSCursor.pop()
        isDragging = false
        onDragEnd?()
        needsDisplay = true
    }

    override func viewWillMove(toWindow newWindow: NSWindow?) {
        super.viewWillMove(toWindow: newWindow)
        if newWindow == nil && isDragging {
            NSCursor.pop()
            isDragging = false
        }
    }

    override func draw(_ dirtyRect: NSRect) {
        super.draw(dirtyRect)
        let active = isHovered || isDragging

        // Background canvas strip
        NSColor(BrandTokens.Surface.surfaceCanvas.swiftUIColor).setFill()
        bounds.fill()

        // Hairline divider (brightens to 2 pt Prism Cyan on hover/drag)
        let lineColor = active
            ? NSColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
            : NSColor(BrandTokens.Surface.borderSubtle.swiftUIColor)
        lineColor.setFill()

        let lineThick: CGFloat = active ? 2.0 : 1.0
        if axis == .vertical {
            let x = floor((bounds.width - lineThick) * 0.5)
            NSRect(x: x, y: 0, width: lineThick, height: bounds.height).fill()
        } else {
            let y = floor((bounds.height - lineThick) * 0.5)
            NSRect(x: 0, y: y, width: bounds.width, height: lineThick).fill()
        }

        // Always-visible centered grip pill (glows Prism Cyan on hover/drag)
        let pillW: CGFloat = (axis == .vertical) ? 3.0 : 42.0
        let pillH: CGFloat = (axis == .vertical) ? 36.0 : 3.0
        let pillRect = NSRect(
            x: floor((bounds.width - pillW) * 0.5),
            y: floor((bounds.height - pillH) * 0.5),
            width: pillW,
            height: pillH
        )
        let pillColor = active
            ? NSColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
            : NSColor(BrandTokens.Surface.textMuted.swiftUIColor).withAlphaComponent(0.45)
        pillColor.setFill()
        NSBezierPath(roundedRect: pillRect, xRadius: 1.5, yRadius: 1.5).fill()
    }
}

private struct NativeSplitterRepresentable: NSViewRepresentable {
    let axis: PrezentResizeHandle.Axis
    @Binding var value: CGFloat
    let range: ClosedRange<CGFloat>
    let defaultValue: CGFloat
    let inverted: Bool
    let scaleFactor: CGFloat

    final class Coordinator {
        var dragStartValue: CGFloat = 0
        var parent: NativeSplitterRepresentable

        init(parent: NativeSplitterRepresentable) {
            self.parent = parent
        }
    }

    func makeCoordinator() -> Coordinator {
        Coordinator(parent: self)
    }

    func makeNSView(context: Context) -> NativeSplitterNSView {
        let view = NativeSplitterNSView()
        view.axis = axis
        wireCallbacks(view: view, coordinator: context.coordinator)
        return view
    }

    func updateNSView(_ nsView: NativeSplitterNSView, context: Context) {
        context.coordinator.parent = self
        nsView.axis = axis
        wireCallbacks(view: nsView, coordinator: context.coordinator)
        nsView.needsDisplay = true
    }

    private func wireCallbacks(view: NativeSplitterNSView, coordinator: Coordinator) {
        view.onDragStart = {
            coordinator.dragStartValue = coordinator.parent.value
        }
        view.onDragDelta = { rawDelta in
            let p = coordinator.parent
            let signedDelta = (p.inverted ? -rawDelta : rawDelta) * p.scaleFactor
            let clamped = min(max(coordinator.dragStartValue + signedDelta, p.range.lowerBound), p.range.upperBound)
            if abs(clamped - p.value) > 0.0001 {
                p.value = clamped
            }
        }
        view.onDragEnd = {}
        view.onDoubleClick = {
            let p = coordinator.parent
            withAnimation(.easeInOut(duration: 0.15)) {
                p.value = min(max(p.defaultValue, p.range.lowerBound), p.range.upperBound)
            }
        }
    }
}

/// Interactive zero-jitter panel splitter handle powered by native AppKit mouse tracking.
/// - Generous 10 pt hit zone with an always-visible subtle grip pill that glows Prism Cyan on hover/drag
/// - True OS cursor rects + uninterrupted AppKit drag loop (never drops drags during SwiftUI re-layout)
/// - Double-click to snap back to default size
public struct PrezentResizeHandle: View {
    public enum Axis {
        case horizontal // horizontal bar dragged UP/DOWN to resize top & bottom panes
        case vertical   // vertical bar dragged LEFT/RIGHT to resize left & right panes
    }

    public static let thickness: CGFloat = 10

    let axis: Axis
    @Binding var value: CGFloat
    let range: ClosedRange<CGFloat>
    let defaultValue: CGFloat
    var inverted: Bool = false
    var scaleFactor: CGFloat = 1.0 // e.g. 1.0 for pixel bindings, or 1/containerWidth for ratio bindings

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

    public var body: some View {
        NativeSplitterRepresentable(
            axis: axis,
            value: $value,
            range: range,
            defaultValue: defaultValue,
            inverted: inverted,
            scaleFactor: scaleFactor
        )
        .frame(
            width: axis == .vertical ? Self.thickness : nil,
            height: axis == .horizontal ? Self.thickness : nil
        )
        .frame(
            maxWidth: axis == .horizontal ? .infinity : nil,
            maxHeight: axis == .vertical ? .infinity : nil
        )
        .zIndex(50)
        .help("Drag to resize · Double-click to reset")
    }
}
