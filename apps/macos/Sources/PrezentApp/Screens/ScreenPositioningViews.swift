import AppKit
import QuartzCore
import SwiftUI

// MARK: - 1. On-Screen Physical Display Identify HUD (Borderless NSPanel Content)

public struct ScreenIdentifyHudView: View {
    public let displayNumber: Int
    public let displayName: String
    public let specsText: String
    public let roleLabel: String
    public let accentColor: Color

    public init(
        displayNumber: Int,
        displayName: String,
        specsText: String,
        roleLabel: String,
        accentColor: Color
    ) {
        self.displayNumber = displayNumber
        self.displayName = displayName
        self.specsText = specsText
        self.roleLabel = roleLabel
        self.accentColor = accentColor
    }

    public var body: some View {
        HStack(spacing: 20) {
            ZStack {
                RoundedRectangle(cornerRadius: 16, style: .continuous)
                    .fill(accentColor.opacity(0.18))
                RoundedRectangle(cornerRadius: 16, style: .continuous)
                    .stroke(accentColor.opacity(0.75), lineWidth: 1.5)
                Text("\(displayNumber)")
                    .font(.system(size: 56, weight: .bold, design: .rounded))
                    .monospacedDigit()
                    .foregroundColor(.white)
            }
            .frame(width: 96, height: 112)

            VStack(alignment: .leading, spacing: 8) {
                Text(roleLabel)
                    .font(.system(size: 10.5, weight: .bold, design: .monospaced))
                    .foregroundColor(accentColor)
                    .padding(.horizontal, 8)
                    .padding(.vertical, 3)
                    .background(accentColor.opacity(0.16))
                    .clipShape(Capsule())

                Text(displayName)
                    .font(.system(size: 19, weight: .bold))
                    .foregroundColor(.white)
                    .lineLimit(2)

                Text(specsText)
                    .font(.system(size: 13, weight: .medium, design: .monospaced))
                    .monospacedDigit()
                    .foregroundColor(Color.white.opacity(0.74))
            }

            Spacer(minLength: 0)
        }
        .padding(.horizontal, 24)
        .padding(.vertical, 22)
        .frame(width: 360, height: 196)
        .background(
            RoundedRectangle(cornerRadius: 22, style: .continuous)
                .fill(Color(red: 0.055, green: 0.068, blue: 0.098).opacity(0.92))
        )
        .overlay(
            RoundedRectangle(cornerRadius: 22, style: .continuous)
                .stroke(accentColor.opacity(0.55), lineWidth: 1.5)
        )
        .shadow(color: Color.black.opacity(0.45), radius: 24, y: 12)
    }
}

// MARK: - 2. Combined Studio Wrapper for Settings → Screens

public struct ScreenPositioningStudioView: View {
    @ObservedObject var store: EngineStore
    @State private var selectedScreenId: String = "screen_main"

    public init(store: EngineStore) {
        self.store = store
    }

    public var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            DisplayArrangementStageView(store: store)
            OutputGeometryStageView(
                store: store,
                selectedScreenId: $selectedScreenId,
                showScreenPicker: true
            )
        }
        .onAppear {
            store.refreshConnectedDisplays()
            let initial = store.screens.contains(where: { $0.id == store.activePreviewScreenId })
                ? store.activePreviewScreenId
                : (store.screens.first?.id ?? "screen_main")
            selectedScreenId = initial
        }
    }
}

// MARK: - 3. Interactive Physical Display Arrangement & Audience Routing Stage

public struct DisplayArrangementStageView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.prezentPalette) private var palette

    /// Draft origins (CoreGraphics top-left points) for displays repositioned before hitting "Apply".
    @State private var draftOrigins: [UInt32: CGPoint] = [:]
    @State private var draggingDisplayId: UInt32?
    @State private var dragStartOrigin: CGPoint?
    @State private var frozenDragTransform: DisplayStageTransform?
    @State private var activeGuides: [DisplaySnapGuide] = []
    @State private var hoveredDisplayId: UInt32?

    public init(store: EngineStore) {
        self.store = store
    }

    private var displays: [EngineStore.AttachedDisplay] {
        store.connectedDisplays.isEmpty ? store.attachedDisplays() : store.connectedDisplays
    }

    private var effectiveTargetDisplayID: UInt32 {
        if store.audienceDisplayID != 0 { return store.audienceDisplayID }
        return displays.first(where: { !$0.isPrimary })?.id ?? 0
    }

    private var layoutRects: [DisplayLayoutRect] {
        displays.map { d in
            let origin = draftOrigins[d.id] ?? d.cgBounds.origin
            return DisplayLayoutRect(
                id: d.id,
                frame: CGRect(origin: origin, size: d.cgBounds.size),
                isPrimary: d.isPrimary
            )
        }
    }

    private var hasPendingArrangementChanges: Bool {
        for d in displays where !d.isPrimary {
            guard let draft = draftOrigins[d.id] else { continue }
            if abs(draft.x - d.cgBounds.origin.x) >= 1.5 || abs(draft.y - d.cgBounds.origin.y) >= 1.5 {
                return true
            }
        }
        return false
    }

    private var isTargetDisconnected: Bool {
        store.audienceDisplayID != 0 && !displays.contains(where: { $0.id == store.audienceDisplayID })
    }

    public var body: some View {
        VStack(alignment: .leading, spacing: 11) {
            headerBar

            // Spatial Interactive Monitor Canvas
            GeometryReader { geo in
                let rects = layoutRects
                let fit = DisplayArrangementMath.fitTransform(
                    for: rects,
                    in: geo.size,
                    padding: 24,
                    includeGhostExternal: true
                )
                let transform = frozenDragTransform ?? fit.transform

                ZStack(alignment: .topLeading) {
                    // Optical dot-matrix stage floor
                    OpticalStageBackdrop(palette: palette)

                    // Subtle world-origin axes for spatial grounding
                    Canvas { ctx, size in
                        let ox = transform.toCanvasX(0)
                        let oy = transform.toCanvasY(0)
                        let axisColor = palette.borderStrong.swiftUIColor.opacity(0.32)
                        var vLine = Path()
                        vLine.move(to: CGPoint(x: ox, y: 0))
                        vLine.addLine(to: CGPoint(x: ox, y: size.height))
                        ctx.stroke(vLine, with: .color(axisColor), style: StrokeStyle(lineWidth: 0.75, dash: [3, 5]))

                        var hLine = Path()
                        hLine.move(to: CGPoint(x: 0, y: oy))
                        hLine.addLine(to: CGPoint(x: size.width, y: oy))
                        ctx.stroke(hLine, with: .color(axisColor), style: StrokeStyle(lineWidth: 0.75, dash: [3, 5]))

                        // Active magnetic snap alignment guides
                        for guide in activeGuides {
                            var p = Path()
                            switch guide.axis {
                            case .vertical:
                                let x = transform.toCanvasX(guide.coordinate)
                                p.move(to: CGPoint(x: x, y: 0))
                                p.addLine(to: CGPoint(x: x, y: size.height))
                            case .horizontal:
                                let y = transform.toCanvasY(guide.coordinate)
                                p.move(to: CGPoint(x: 0, y: y))
                                p.addLine(to: CGPoint(x: size.width, y: y))
                            }
                            ctx.stroke(
                                p,
                                with: .color(palette.accentPrimary.swiftUIColor.opacity(0.85)),
                                style: StrokeStyle(lineWidth: 1.25, dash: [5, 4])
                            )
                        }
                    }
                    .allowsHitTesting(false)

                    // Ghost external projector slot when running on a single screen
                    if let ghostWorld = fit.ghostRect {
                        let ghostCanvas = transform.toCanvas(ghostWorld)
                        ghostExternalDisplayTile(size: ghostCanvas.size)
                            .position(x: ghostCanvas.midX, y: ghostCanvas.midY)
                    }

                    // Connected physical displays
                    ForEach(displays) { display in
                        let worldOrigin = draftOrigins[display.id] ?? display.cgBounds.origin
                        let worldRect = CGRect(origin: worldOrigin, size: display.cgBounds.size)
                        let canvasRect = transform.toCanvas(worldRect)
                        let isDragging = draggingDisplayId == display.id

                        physicalDisplayTile(display: display, size: canvasRect.size, isDragging: isDragging)
                            .position(x: canvasRect.midX, y: canvasRect.midY)
                            .zIndex(isDragging ? 20 : (hoveredDisplayId == display.id ? 10 : 1))
                            .gesture(displayDragGesture(display: display, transform: transform, allRects: rects))
                    }

                    // Floating live coordinate HUD during drag
                    if let dragId = draggingDisplayId,
                       let origin = draftOrigins[dragId],
                       let dragged = displays.first(where: { $0.id == dragId }) {
                        let xInt = Int(origin.x.rounded())
                        let yInt = Int(origin.y.rounded())
                        HStack(spacing: 6) {
                            Image(systemName: "arrow.up.and.down.and.arrow.left.and.right")
                                .font(.system(size: 10, weight: .semibold))
                                .foregroundColor(palette.accentPrimary.swiftUIColor)
                            Text("\(dragged.localizedName)")
                                .font(.system(size: 10.5, weight: .semibold))
                                .foregroundColor(palette.textPrimary.swiftUIColor)
                            Text("X \(xInt >= 0 ? "+\(xInt)" : "\(xInt)")  Y \(yInt >= 0 ? "+\(yInt)" : "\(yInt)") pt")
                                .font(.system(size: 10.5, weight: .medium, design: .monospaced))
                                .monospacedDigit()
                                .foregroundColor(palette.accentPrimary.swiftUIColor)
                        }
                        .padding(.horizontal, 10)
                        .padding(.vertical, 5)
                        .background(palette.surfacePanel.swiftUIColor.opacity(0.94))
                        .clipShape(Capsule())
                        .overlay(Capsule().stroke(palette.accentPrimary.swiftUIColor.opacity(0.45), lineWidth: 1))
                        .shadow(color: Color.black.opacity(0.28), radius: 8, y: 3)
                        .position(x: geo.size.width * 0.5, y: 18)
                        .allowsHitTesting(false)
                        .transition(.opacity)
                    }
                }
                .coordinateSpace(name: "displayStage")
                .clipShape(RoundedRectangle(cornerRadius: 9, style: .continuous))
                .overlay(
                    RoundedRectangle(cornerRadius: 9, style: .continuous)
                        .stroke(palette.borderSubtle.swiftUIColor, lineWidth: 1)
                )
            }
            .frame(height: 214)

            footerBar

            multiOutputRoutingMatrix
        }
        .padding(14)
        .background(palette.surfaceElevated.swiftUIColor)
        .clipShape(RoundedRectangle(cornerRadius: 10, style: .continuous))
        .overlay(
            RoundedRectangle(cornerRadius: 10, style: .continuous)
                .stroke(palette.borderSubtle.swiftUIColor, lineWidth: 1)
        )
        .onAppear {
            store.refreshConnectedDisplays()
        }
        .onChange(of: store.connectedDisplays) { _, updated in
            // Drop stale drafts for disconnected screens or after external system arrangement updates.
            let validIds = Set(updated.map(\.id))
            draftOrigins = draftOrigins.filter { validIds.contains($0.key) }
        }
    }

    // MARK: Header

    private var headerBar: some View {
        HStack(spacing: 8) {
            Image(systemName: "display.2")
                .font(.system(size: 12.5, weight: .semibold))
                .foregroundColor(palette.accentPrimary.swiftUIColor)

            Text("Display Arrangement & Output Routing")
                .font(.system(size: 12.5, weight: .bold))
                .foregroundColor(palette.textPrimary.swiftUIColor)

            Text("\(displays.count) connected")
                .font(.system(size: 10.5, weight: .medium, design: .monospaced))
                .monospacedDigit()
                .foregroundColor(palette.textMuted.swiftUIColor)
                .padding(.horizontal, 6)
                .padding(.vertical, 2)
                .background(palette.surfaceCanvas.swiftUIColor)
                .clipShape(Capsule())

            Spacer()

            // Auto External routing toggle pill
            let isAuto = store.audienceDisplayID == 0
            Button(action: {
                withAnimation(.spring(response: 0.24, dampingFraction: 0.85)) {
                    if isAuto {
                        let fallback = displays.first(where: { !$0.isPrimary })?.id ?? displays.first?.id ?? 0
                        store.selectAudienceDisplay(fallback)
                    } else {
                        store.selectAudienceDisplay(0)
                    }
                }
            }) {
                HStack(spacing: 4) {
                    Image(systemName: isAuto ? "sparkles" : "pin.fill")
                        .font(.system(size: 10, weight: .semibold))
                    Text(isAuto ? "Auto External" : "Pinned")
                        .font(.system(size: 10.5, weight: .semibold))
                }
                .foregroundColor(isAuto ? palette.accentPrimary.swiftUIColor : palette.textSecondary.swiftUIColor)
                .padding(.horizontal, 8)
                .padding(.vertical, 4)
                .background(isAuto ? palette.accentPrimary.swiftUIColor.opacity(0.14) : palette.surfaceCanvas.swiftUIColor)
                .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                .overlay(
                    RoundedRectangle(cornerRadius: 6, style: .continuous)
                        .stroke(isAuto ? palette.accentPrimary.swiftUIColor.opacity(0.45) : palette.borderSubtle.swiftUIColor, lineWidth: 1)
                )
            }
            .buttonStyle(.plain)
            .help("Automatic mode always routes Audience Output to the first external display or projector.")

            // Identify Physical Monitors button
            Button(action: { store.identifyPhysicalScreens() }) {
                HStack(spacing: 4) {
                    Image(systemName: "viewfinder")
                        .font(.system(size: 10.5, weight: .semibold))
                    Text(store.isIdentifyingScreens ? "Identifying…" : "Identify")
                        .font(.system(size: 10.5, weight: .semibold))
                }
                .foregroundColor(store.isIdentifyingScreens ? palette.onProminentText : palette.textPrimary.swiftUIColor)
                .padding(.horizontal, 9)
                .padding(.vertical, 4)
                .background(store.isIdentifyingScreens ? palette.accentPrimary.swiftUIColor : palette.surfaceCanvas.swiftUIColor)
                .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                .overlay(
                    RoundedRectangle(cornerRadius: 6, style: .continuous)
                        .stroke(store.isIdentifyingScreens ? palette.accentPrimary.swiftUIColor : palette.borderStrong.swiftUIColor, lineWidth: 1)
                )
            }
            .buttonStyle(.plain)
            .help("Flash display number and role overlays on every connected monitor")

            // Audience Output Live toggle pill
            let liveOpen = store.audienceOutputStatus.isOpen
            let liveHealthy = liveOpen && store.audienceOutputStatus.displayConnected
            Button(action: { store.toggleAudienceOutput() }) {
                HStack(spacing: 5) {
                    Circle()
                        .fill(
                            liveHealthy
                                ? BrandTokens.Semantic.tallyPreview.swiftUIColor
                                : (liveOpen ? BrandTokens.Semantic.tallyLive.swiftUIColor : palette.textMuted.swiftUIColor)
                        )
                        .frame(width: 7, height: 7)
                    Text(liveHealthy ? "Audience Live" : (liveOpen ? "Signal Lost" : "Audience Off"))
                        .font(.system(size: 10.5, weight: .semibold))
                }
                .foregroundColor(liveHealthy ? BrandTokens.Semantic.tallyPreview.swiftUIColor : palette.textSecondary.swiftUIColor)
                .padding(.horizontal, 9)
                .padding(.vertical, 4)
                .background(
                    liveHealthy
                        ? BrandTokens.Semantic.tallyPreview.swiftUIColor.opacity(0.14)
                        : palette.surfaceCanvas.swiftUIColor
                )
                .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                .overlay(
                    RoundedRectangle(cornerRadius: 6, style: .continuous)
                        .stroke(
                            liveHealthy
                                ? BrandTokens.Semantic.tallyPreview.swiftUIColor.opacity(0.5)
                                : palette.borderSubtle.swiftUIColor,
                            lineWidth: 1
                        )
                )
            }
            .buttonStyle(.plain)
            .help("Toggle Live Audience Output (⌘1)")
        }
    }

    // MARK: Monitor Tile

    @ViewBuilder
    private func physicalDisplayTile(display: EngineStore.AttachedDisplay, size: CGSize, isDragging: Bool) -> some View {
        let activeHere = store.activeScreenOutputs.first(where: { $0.isOpen && $0.displayConnected && $0.displayID == display.id && display.id != 0 })
        let isLiveHere = (activeHere != nil) || (store.audienceOutputStatus.isOpen
            && store.audienceOutputStatus.displayConnected
            && store.audienceOutputStatus.displayID == display.id
            && display.id != 0)
        let isTargeted = (display.id != 0 && display.id == effectiveTargetDisplayID)
        let isHovered = hoveredDisplayId == display.id
        let isCompact = size.width < 130 || size.height < 84

        let roleTitle: String = {
            if let active = activeHere {
                switch active.role {
                case "stage": return "STAGE HDMI"
                case "livestream": return "STREAM LIVE"
                case "lobby": return "LOBBY LIVE"
                default: return "SANCTUARY LIVE"
                }
            }
            if isLiveHere { return "LIVE" }
            if isTargeted { return store.audienceDisplayID == 0 ? "AUTO TARGET" : "TARGET" }
            return display.isPrimary ? "CONSOLE" : "EXTERNAL"
        }()

        let roleTint: Color = {
            if let active = activeHere {
                switch active.role {
                case "stage": return BrandTokens.Semantic.scriptureAmber.swiftUIColor
                case "livestream": return BrandTokens.BrandAccents.prismCyan.swiftUIColor
                case "lobby": return BrandTokens.BrandAccents.prismCoral.swiftUIColor
                default: return BrandTokens.Semantic.tallyPreview.swiftUIColor
                }
            }
            if isLiveHere { return BrandTokens.Semantic.tallyPreview.swiftUIColor }
            if isTargeted { return palette.accentPrimary.swiftUIColor }
            if display.isPrimary { return BrandTokens.BrandAccents.prismIndigo.swiftUIColor }
            return palette.textSecondary.swiftUIColor
        }()

        let borderColor: Color = {
            if isLiveHere { return roleTint }
            if isTargeted { return palette.accentPrimary.swiftUIColor }
            if isDragging || isHovered { return palette.borderStrong.swiftUIColor }
            return palette.borderSubtle.swiftUIColor
        }()

        VStack(spacing: 0) {
            ZStack {
                // Bezel surface
                RoundedRectangle(cornerRadius: 8, style: .continuous)
                    .fill(
                        LinearGradient(
                            colors: [
                                palette.surfacePanel.swiftUIColor,
                                palette.surfaceElevated.swiftUIColor
                            ],
                            startPoint: .topLeading,
                            endPoint: .bottomTrailing
                        )
                    )

                // Subtle role illumination tint
                if isLiveHere || isTargeted {
                    RoundedRectangle(cornerRadius: 8, style: .continuous)
                        .fill(
                            RadialGradient(
                                colors: [roleTint.opacity(0.20), roleTint.opacity(0.03)],
                                center: .topTrailing,
                                startRadius: 4,
                                endRadius: max(size.width, size.height)
                            )
                        )
                }

                // macOS menu bar indicator on primary display
                VStack(spacing: 0) {
                    if display.isPrimary {
                        Rectangle()
                            .fill(palette.textMuted.swiftUIColor.opacity(0.22))
                            .frame(height: 5)
                    }

                    VStack(spacing: isCompact ? 3 : 5) {
                        HStack(spacing: 5) {
                            Text("\(display.index + 1)")
                                .font(.system(size: isCompact ? 11 : 12.5, weight: .bold, design: .rounded))
                                .monospacedDigit()
                                .foregroundColor(isLiveHere || isTargeted ? palette.onProminentText : palette.textPrimary.swiftUIColor)
                                .frame(width: isCompact ? 18 : 22, height: isCompact ? 18 : 22)
                                .background(isLiveHere || isTargeted ? roleTint : palette.surfaceCanvas.swiftUIColor)
                                .clipShape(RoundedRectangle(cornerRadius: 5, style: .continuous))

                            Spacer(minLength: 2)

                            Text(roleTitle)
                                .font(.system(size: 8.5, weight: .bold, design: .monospaced))
                                .foregroundColor(roleTint)
                                .padding(.horizontal, 5)
                                .padding(.vertical, 2)
                                .background(roleTint.opacity(0.15))
                                .clipShape(Capsule())
                        }

                        Spacer(minLength: 0)

                        Text(display.localizedName)
                            .font(.system(size: isCompact ? 10 : 11.5, weight: .semibold))
                            .foregroundColor(palette.textPrimary.swiftUIColor)
                            .lineLimit(1)
                            .truncationMode(.tail)

                        Text(display.specsLabel)
                            .font(.system(size: isCompact ? 9 : 10, weight: .medium, design: .monospaced))
                            .monospacedDigit()
                            .foregroundColor(palette.textSecondary.swiftUIColor)
                            .lineLimit(1)

                        Spacer(minLength: 0)
                    }
                    .padding(.horizontal, isCompact ? 7 : 10)
                    .padding(.vertical, isCompact ? 6 : 8)
                }
                .clipShape(RoundedRectangle(cornerRadius: 8, style: .continuous))
            }
            .frame(width: max(68, size.width), height: max(50, size.height))
            .overlay(
                RoundedRectangle(cornerRadius: 8, style: .continuous)
                    .stroke(borderColor, lineWidth: (isLiveHere || isTargeted || isDragging) ? 2 : 1)
            )
            .shadow(
                color: (isDragging ? roleTint.opacity(0.32) : Color.black.opacity(0.22)),
                radius: isDragging ? 14 : 6,
                y: isDragging ? 6 : 3
            )

            // Minimal monitor stand pedestal
            RoundedRectangle(cornerRadius: 1.5)
                .fill(palette.borderStrong.swiftUIColor.opacity(0.65))
                .frame(width: min(26, max(12, size.width * 0.16)), height: 4)
            RoundedRectangle(cornerRadius: 2)
                .fill(palette.borderStrong.swiftUIColor.opacity(0.45))
                .frame(width: min(44, max(20, size.width * 0.30)), height: 2.5)
        }
        .scaleEffect(isDragging ? 1.03 : 1.0)
        .animation(.spring(response: 0.22, dampingFraction: 0.82), value: isDragging)
        .animation(.easeOut(duration: 0.15), value: isTargeted)
        .onHover { hovering in
            hoveredDisplayId = hovering ? display.id : (hoveredDisplayId == display.id ? nil : hoveredDisplayId)
        }
        .onTapGesture {
            withAnimation(.spring(response: 0.25, dampingFraction: 0.82)) {
                store.selectAudienceDisplay(display.id)
            }
        }
        .help(display.isPrimary
              ? "\(display.localizedName) (Main Console) — Click to target Audience Output here"
              : "\(display.localizedName) — Click to route Audience Output · Drag to reposition physical monitor")
    }

    private func ghostExternalDisplayTile(size: CGSize) -> some View {
        VStack(spacing: 0) {
            ZStack {
                RoundedRectangle(cornerRadius: 8, style: .continuous)
                    .fill(palette.surfacePanel.swiftUIColor.opacity(0.38))
                RoundedRectangle(cornerRadius: 8, style: .continuous)
                    .stroke(
                        palette.borderStrong.swiftUIColor.opacity(0.65),
                        style: StrokeStyle(lineWidth: 1.25, dash: [6, 5])
                    )

                VStack(spacing: 6) {
                    Image(systemName: "rectangle.connected.to.line.below")
                        .font(.system(size: 18, weight: .medium))
                        .foregroundColor(palette.accentPrimary.swiftUIColor.opacity(0.78))
                    Text("External Display / Projector")
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundColor(palette.textSecondary.swiftUIColor)
                        .lineLimit(1)
                    Text("Connect HDMI, USB-C, or AirPlay")
                        .font(.system(size: 9.5))
                        .foregroundColor(palette.textMuted.swiftUIColor)
                        .lineLimit(1)
                }
                .padding(10)
            }
            .frame(width: max(120, size.width), height: max(76, size.height))

            RoundedRectangle(cornerRadius: 1.5)
                .fill(palette.borderSubtle.swiftUIColor.opacity(0.45))
                .frame(width: 20, height: 4)
            RoundedRectangle(cornerRadius: 2)
                .fill(palette.borderSubtle.swiftUIColor.opacity(0.35))
                .frame(width: 36, height: 2.5)
        }
        .onTapGesture {
            store.refreshConnectedDisplays()
        }
        .help("Connect a second monitor or projector and it will appear here live. Click to refresh.")
    }

    // MARK: Drag Gesture (External Displays Only)

    private func displayDragGesture(
        display: EngineStore.AttachedDisplay,
        transform: DisplayStageTransform,
        allRects: [DisplayLayoutRect]
    ) -> some Gesture {
        DragGesture(minimumDistance: 4, coordinateSpace: .named("displayStage"))
            .onChanged { value in
                guard !display.isPrimary, displays.count > 1 else { return }
                if draggingDisplayId != display.id {
                    draggingDisplayId = display.id
                    dragStartOrigin = draftOrigins[display.id] ?? display.cgBounds.origin
                    frozenDragTransform = transform
                }
                guard let start = dragStartOrigin else { return }
                let activeTransform = frozenDragTransform ?? transform
                let worldDelta = activeTransform.worldDelta(fromCanvasDelta: value.translation)
                let proposed = CGPoint(x: start.x + worldDelta.width, y: start.y + worldDelta.height)
                let snapFree = NSEvent.modifierFlags.contains(.option)

                if snapFree {
                    draftOrigins[display.id] = CGPoint(x: proposed.x.rounded(), y: proposed.y.rounded())
                    activeGuides = []
                } else {
                    let snapped = DisplayArrangementMath.snapDisplayOrigin(
                        movingId: display.id,
                        proposedOrigin: proposed,
                        in: allRects
                    )
                    draftOrigins[display.id] = snapped.origin
                    activeGuides = snapped.guides
                }
            }
            .onEnded { _ in
                guard draggingDisplayId == display.id else { return }
                let resolvedOrigin: CGPoint? = draftOrigins[display.id].map { currentOrigin in
                    DisplayArrangementMath.resolveContactOrigin(
                        movingId: display.id,
                        proposedOrigin: currentOrigin,
                        in: allRects
                    )
                }
                draggingDisplayId = nil
                dragStartOrigin = nil
                activeGuides = []
                withAnimation(.spring(response: 0.28, dampingFraction: 0.84)) {
                    if let resolvedOrigin {
                        draftOrigins[display.id] = resolvedOrigin
                    }
                    frozenDragTransform = nil
                }
            }
    }

    // MARK: Footer

    @ViewBuilder
    private var footerBar: some View {
        if hasPendingArrangementChanges {
            HStack(spacing: 8) {
                Image(systemName: "arrow.triangle.2.circlepath")
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                Text("Display arrangement modified — apply to update macOS monitor positions.")
                    .font(.system(size: 11))
                    .foregroundColor(palette.textPrimary.swiftUIColor)
                Spacer()
                Button("Revert") {
                    withAnimation(.spring(response: 0.28, dampingFraction: 0.84)) {
                        draftOrigins.removeAll()
                    }
                }
                .buttonStyle(.plain)
                .font(.system(size: 11, weight: .medium))
                .foregroundColor(palette.textSecondary.swiftUIColor)
                .padding(.horizontal, 10)
                .padding(.vertical, 5)
                .background(palette.surfaceCanvas.swiftUIColor)
                .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))

                Button("Apply Arrangement") {
                    let ok = store.applyDisplayArrangement(draftOrigins)
                    if ok {
                        withAnimation(.spring(response: 0.28, dampingFraction: 0.84)) {
                            draftOrigins.removeAll()
                        }
                    }
                }
                .buttonStyle(.plain)
                .font(.system(size: 11, weight: .semibold))
                .foregroundColor(palette.onProminentText)
                .padding(.horizontal, 11)
                .padding(.vertical, 5)
                .background(palette.accentPrimary.swiftUIColor)
                .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
            }
            .padding(.horizontal, 10)
            .padding(.vertical, 7)
            .background(BrandTokens.Semantic.scriptureAmber.swiftUIColor.opacity(0.10))
            .clipShape(RoundedRectangle(cornerRadius: 7, style: .continuous))
            .overlay(
                RoundedRectangle(cornerRadius: 7, style: .continuous)
                    .stroke(BrandTokens.Semantic.scriptureAmber.swiftUIColor.opacity(0.35), lineWidth: 1)
            )
            .transition(.opacity.combined(with: .move(edge: .top)))
        } else {
            HStack(spacing: 8) {
                if isTargetDisconnected {
                    Image(systemName: "exclamationmark.triangle.fill")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                    Text("Saved target display is not connected — using automatic fallback until reconnected.")
                        .font(.system(size: 10.5))
                        .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                } else if displays.count > 1 {
                    Text("Click any display to assign Audience Output · Drag external displays to reposition in macOS.")
                        .font(.system(size: 10.5))
                        .foregroundColor(palette.textSecondary.swiftUIColor)
                } else {
                    Text("Single display connected. Click the display to target it, or connect a projector for automatic dual-screen routing.")
                        .font(.system(size: 10.5))
                        .foregroundColor(palette.textSecondary.swiftUIColor)
                }
                Spacer()
            }
        }
    }

    // MARK: Simultaneous Multi-Output Physical + Native Stage HDMI + NDI Alpha Routing Matrix

    private var multiOutputRoutingMatrix: some View {
        VStack(alignment: .leading, spacing: 8) {
            Divider().overlay(palette.borderSubtle.swiftUIColor)

            HStack(spacing: 8) {
                Image(systemName: "square.stack.3d.forward.dottedline")
                    .font(.system(size: 11.5, weight: .semibold))
                    .foregroundColor(palette.accentPrimary.swiftUIColor)
                Text("Simultaneous Multi-Output Routing")
                    .font(.system(size: 11.5, weight: .bold))
                    .foregroundColor(palette.textPrimary.swiftUIColor)
                Text("\(store.activeScreenOutputs.count) active")
                    .font(.system(size: 10, weight: .semibold, design: .monospaced))
                    .foregroundColor(store.activeScreenOutputs.isEmpty ? palette.textMuted.swiftUIColor : BrandTokens.Semantic.tallyPreview.swiftUIColor)
                    .padding(.horizontal, 6)
                    .padding(.vertical, 2)
                    .background(palette.surfaceCanvas.swiftUIColor)
                    .clipShape(Capsule())
                Spacer()
                Button("Enable All Assigned") {
                    store.openAllAssignedScreenOutputs()
                }
                .buttonStyle(.plain)
                .font(.system(size: 10.5, weight: .semibold))
                .foregroundColor(palette.onProminentText)
                .padding(.horizontal, 9)
                .padding(.vertical, 4)
                .background(palette.accentPrimary.swiftUIColor)
                .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                .help("Open all logical screens assigned to external HDMI displays simultaneously")

                if !store.activeScreenOutputs.isEmpty {
                    Button("Close All") {
                        store.closeAllScreenOutputs()
                    }
                    .buttonStyle(.plain)
                    .font(.system(size: 10.5, weight: .semibold))
                    .foregroundColor(BrandTokens.Semantic.tallyLive.swiftUIColor)
                    .padding(.horizontal, 8)
                    .padding(.vertical, 4)
                    .background(BrandTokens.Semantic.tallyLive.swiftUIColor.opacity(0.12))
                    .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                }
            }

            VStack(spacing: 5) {
                ForEach(EngineStore.logicalOutputDefinitions) { def in
                    let active = store.activeScreenOutputs.first(where: { $0.screenId == def.id && $0.isOpen })
                    let isLive = active != nil && (active?.displayConnected ?? false)
                    let assignedIdx = store.screenDisplayAssignments[def.id] ?? -1
                    let accent: Color = {
                        switch def.role {
                        case "stage": return BrandTokens.Semantic.scriptureAmber.swiftUIColor
                        case "livestream": return BrandTokens.BrandAccents.prismCyan.swiftUIColor
                        case "lobby": return BrandTokens.BrandAccents.prismCoral.swiftUIColor
                        default: return BrandTokens.Semantic.tallyPreview.swiftUIColor
                        }
                    }()

                    HStack(spacing: 10) {
                        Image(systemName: def.icon)
                            .font(.system(size: 11.5, weight: .semibold))
                            .foregroundColor(isLive ? accent : palette.textSecondary.swiftUIColor)
                            .frame(width: 18)

                        VStack(alignment: .leading, spacing: 1) {
                            Text(def.name)
                                .font(.system(size: 11.5, weight: .semibold))
                                .foregroundColor(palette.textPrimary.swiftUIColor)
                            Text(active != nil ? "\(def.subtitle) · \(active!.displayName)" : def.subtitle)
                                .font(.system(size: 9.5))
                                .foregroundColor(palette.textMuted.swiftUIColor)
                                .lineLimit(1)
                        }

                        Spacer()

                        Picker("", selection: Binding(
                            get: { assignedIdx },
                            set: { newIdx in store.assignScreen(def.id, toDisplayIndex: newIdx) }
                        )) {
                            Text("Auto External").tag(-1)
                            ForEach(displays) { d in
                                Text("Display \(d.index + 1): \(d.localizedName)\(d.isPrimary ? " (Console)" : "")")
                                    .tag(d.index)
                            }
                        }
                        .labelsHidden()
                        .controlSize(.small)
                        .frame(width: 210)

                        Button {
                            store.toggleScreenOutput(screenId: def.id)
                        } label: {
                            HStack(spacing: 4) {
                                Circle()
                                    .fill(isLive ? accent : palette.textMuted.swiftUIColor)
                                    .frame(width: 6, height: 6)
                                Text(isLive ? "Live" : (active != nil ? "Lost" : "Off"))
                                    .font(.system(size: 10.5, weight: .semibold))
                            }
                            .foregroundColor(isLive ? accent : palette.textSecondary.swiftUIColor)
                            .frame(width: 58, height: 22)
                            .background(isLive ? accent.opacity(0.14) : palette.surfaceCanvas.swiftUIColor)
                            .clipShape(RoundedRectangle(cornerRadius: 5, style: .continuous))
                            .overlay(
                                RoundedRectangle(cornerRadius: 5, style: .continuous)
                                    .stroke(isLive ? accent.opacity(0.45) : palette.borderSubtle.swiftUIColor, lineWidth: 1)
                            )
                        }
                        .buttonStyle(.plain)
                    }
                    .padding(.horizontal, 9)
                    .padding(.vertical, 6)
                    .background(palette.surfacePanel.swiftUIColor)
                    .clipShape(RoundedRectangle(cornerRadius: 7, style: .continuous))
                    .overlay(
                        RoundedRectangle(cornerRadius: 7, style: .continuous)
                            .stroke(isLive ? accent.opacity(0.35) : palette.borderSubtle.swiftUIColor, lineWidth: 1)
                    )
                }
            }

            // Simultaneous Virtual NDI / DeckLink Alpha Output Source
            HStack(spacing: 10) {
                Image(systemName: "antenna.radiowaves.left.and.right")
                    .font(.system(size: 11.5, weight: .semibold))
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                VStack(alignment: .leading, spacing: 1) {
                    Text("Simultaneous NDI / DeckLink Broadcast Feed")
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundColor(palette.textPrimary.swiftUIColor)
                    Text("Streams alpha lower-thirds or stage feed concurrently alongside physical HDMI displays.")
                        .font(.system(size: 9.5))
                        .foregroundColor(palette.textMuted.swiftUIColor)
                }
                Spacer()
                Picker("", selection: Binding(
                    get: { store.ndiSourceScreenId },
                    set: { store.setNdiSourceScreen($0) }
                )) {
                    ForEach(EngineStore.logicalOutputDefinitions) { def in
                        Text(def.name).tag(def.id)
                    }
                }
                .labelsHidden()
                .controlSize(.small)
                .frame(width: 190)
            }
            .padding(.horizontal, 9)
            .padding(.vertical, 7)
            .background(BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.08))
            .clipShape(RoundedRectangle(cornerRadius: 7, style: .continuous))
            .overlay(
                RoundedRectangle(cornerRadius: 7, style: .continuous)
                    .stroke(BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.28), lineWidth: 1)
            )
        }
        .padding(.top, 4)
    }
}

// MARK: - 4. Interactive Output Geometry, Keystone, Edge Blend & LED Crop Stage

public enum OutputGeometryMode: String, CaseIterable, Identifiable, Sendable {
    case position = "Position & Keystone"
    case blend    = "Edge Blend"
    case crop     = "LED Crop"

    public var id: String { rawValue }

    public var icon: String {
        switch self {
        case .position: return "viewfinder.rectangular"
        case .blend:    return "rectangle.split.2x1"
        case .crop:     return "crop"
        }
    }
}

public struct OutputGeometryStageView: View {
    @ObservedObject var store: EngineStore
    @Binding var selectedScreenId: String
    public var showScreenPicker: Bool
    @Environment(\.prezentPalette) private var palette

    @State private var mode: OutputGeometryMode = .position
    @State private var warp: ScreenWarpModel = .identity
    @State private var activeGuides: [CanvasSnapGuide] = []
    @State private var activeDragLabel: String?
    @State private var dragStartWarp: ScreenWarpModel?
    @State private var hoveredCorner: WarpCorner?
    @State private var hoveredEdge: WarpEdge?
    @State private var draggingCorner: WarpCorner?
    @State private var draggingEdge: WarpEdge?
    @State private var isPanningQuad: Bool = false
    @State private var showCalibrationMesh: Bool = true
    @State private var lastGpuCommitAt: CFTimeInterval = 0
    @State private var testPatternAllScreens: Bool = false

    private var selectedScreenName: String {
        store.screens.first(where: { $0.id == selectedScreenId })?.name ?? "Main Sanctuary"
    }

    private var activeTestPattern: PrezentTestPatternKind {
        testPatternAllScreens ? store.globalTestPattern : store.activeTestPattern(for: selectedScreenId)
    }

    public init(
        store: EngineStore,
        selectedScreenId: Binding<String>,
        showScreenPicker: Bool = true
    ) {
        self.store = store
        self._selectedScreenId = selectedScreenId
        self.showScreenPicker = showScreenPicker
    }

    private var activeModeModified: Bool {
        switch mode {
        case .position: return warp.isKeystoneModified
        case .blend:    return warp.isBlendModified
        case .crop:     return warp.isCropModified
        }
    }

    private var samplePreviewHeadline: String {
        let live = store.liveSlideText.trimmingCharacters(in: .whitespacesAndNewlines)
        if !live.isEmpty {
            return live.components(separatedBy: .newlines).first ?? live
        }
        let prev = store.previewSlideText.trimmingCharacters(in: .whitespacesAndNewlines)
        if !prev.isEmpty {
            return prev.components(separatedBy: .newlines).first ?? prev
        }
        return store.screens.first(where: { $0.id == selectedScreenId })?.name ?? "Main Sanctuary"
    }

    public var body: some View {
        VStack(alignment: .leading, spacing: 11) {
            topControlBar

            testPatternCalibrationStrip

            // Interactive 16:9 Optical Projection Stage
            GeometryReader { geo in
                let frameRect = computeOutputFrameRect(in: geo.size)

                ZStack(alignment: .topLeading) {
                    OpticalStageBackdrop(palette: palette)

                    // Full-frame 16:9 reference outline & TV-safe guide
                    referenceFrameOverlay(frameRect: frameRect)

                    // Mode-specific live visual & direct manipulation handles
                    switch mode {
                    case .position:
                        positionKeystoneStage(frameRect: frameRect)
                    case .blend:
                        edgeBlendStage(frameRect: frameRect)
                    case .crop:
                        ledCropStage(frameRect: frameRect)
                    }

                    // Active magnetic snap alignment lines
                    if !activeGuides.isEmpty {
                        Canvas { ctx, _ in
                            for guide in activeGuides {
                                var path = Path()
                                switch guide.axis {
                                case .vertical:
                                    let x = frameRect.minX + CGFloat(guide.position) * frameRect.width
                                    path.move(to: CGPoint(x: x, y: max(8, frameRect.minY - 18)))
                                    path.addLine(to: CGPoint(x: x, y: min(geo.size.height - 8, frameRect.maxY + 18)))
                                case .horizontal:
                                    let y = frameRect.minY + CGFloat(guide.position) * frameRect.height
                                    path.move(to: CGPoint(x: max(8, frameRect.minX - 18), y: y))
                                    path.addLine(to: CGPoint(x: min(geo.size.width - 8, frameRect.maxX + 18), y: y))
                                }
                                ctx.stroke(
                                    path,
                                    with: .color(palette.accentPrimary.swiftUIColor.opacity(0.9)),
                                    style: StrokeStyle(lineWidth: 1.25, dash: [4, 4])
                                )
                            }
                        }
                        .allowsHitTesting(false)
                    }

                    // Top-left subtle resolution badge + top-center live drag HUD
                    HStack(spacing: 6) {
                        Text("16:9 OUTPUT")
                            .font(.system(size: 9, weight: .bold, design: .monospaced))
                            .foregroundColor(palette.textMuted.swiftUIColor)
                        if mode == .position {
                            Button(action: { showCalibrationMesh.toggle() }) {
                                Image(systemName: "grid")
                                    .font(.system(size: 10, weight: .semibold))
                                    .foregroundColor(showCalibrationMesh ? palette.accentPrimary.swiftUIColor : palette.textMuted.swiftUIColor)
                            }
                            .buttonStyle(.plain)
                            .help("Toggle 4×3 optical calibration mesh")
                        }
                    }
                    .padding(.horizontal, 8)
                    .padding(.vertical, 4)
                    .background(palette.surfacePanel.swiftUIColor.opacity(0.75))
                    .clipShape(Capsule())
                    .position(x: 62, y: 18)

                    if let hud = activeDragLabel {
                        HStack(spacing: 7) {
                            Text(hud)
                                .font(.system(size: 10.5, weight: .semibold, design: .monospaced))
                                .monospacedDigit()
                                .foregroundColor(palette.accentPrimary.swiftUIColor)
                            Text("⇧ Fine · ⌥ Free")
                                .font(.system(size: 9.5, weight: .medium))
                                .foregroundColor(palette.textMuted.swiftUIColor)
                        }
                        .padding(.horizontal, 10)
                        .padding(.vertical, 4)
                        .background(palette.surfacePanel.swiftUIColor.opacity(0.95))
                        .clipShape(Capsule())
                        .overlay(Capsule().stroke(palette.accentPrimary.swiftUIColor.opacity(0.5), lineWidth: 1))
                        .shadow(color: Color.black.opacity(0.28), radius: 8, y: 3)
                        .position(x: geo.size.width * 0.5, y: 18)
                        .allowsHitTesting(false)
                    }

                    // Top-right active calibration live badge + 1-click turn-off safety kill switch
                    let livePattern = store.activeTestPattern(for: selectedScreenId)
                    if livePattern != .off {
                        Button(action: {
                            store.clearAllTestPatterns()
                        }) {
                            HStack(spacing: 5) {
                                Circle()
                                    .fill(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                                    .frame(width: 6, height: 6)
                                Text("LIVE: \(livePattern.shortLabel.uppercased())")
                                    .font(.system(size: 9.5, weight: .bold, design: .monospaced))
                                    .foregroundColor(.white)
                                Image(systemName: "xmark.circle.fill")
                                    .font(.system(size: 10.5))
                                    .foregroundColor(.white.opacity(0.85))
                            }
                            .padding(.horizontal, 9)
                            .padding(.vertical, 4)
                            .background(Color(red: 0.72, green: 0.34, blue: 0.06).opacity(0.92))
                            .clipShape(Capsule())
                            .overlay(Capsule().stroke(BrandTokens.Semantic.scriptureAmber.swiftUIColor.opacity(0.85), lineWidth: 1))
                            .shadow(color: Color.black.opacity(0.32), radius: 6, y: 2)
                        }
                        .buttonStyle(.plain)
                        .help("Test pattern is live on output — click to clear all test patterns")
                        .frame(maxWidth: .infinity, alignment: .trailing)
                        .padding(.top, 7)
                        .padding(.trailing, 10)
                    }
                }
                .coordinateSpace(name: "geometryStage")
                .clipShape(RoundedRectangle(cornerRadius: 9, style: .continuous))
                .overlay(
                    RoundedRectangle(cornerRadius: 9, style: .continuous)
                        .stroke(palette.borderSubtle.swiftUIColor, lineWidth: 1)
                )
            }
            .frame(height: 292)

            // Mode-specific precision controls & presets
            bottomPrecisionStrip
        }
        .padding(14)
        .background(palette.surfaceElevated.swiftUIColor)
        .clipShape(RoundedRectangle(cornerRadius: 10, style: .continuous))
        .overlay(
            RoundedRectangle(cornerRadius: 10, style: .continuous)
                .stroke(palette.borderSubtle.swiftUIColor, lineWidth: 1)
        )
        .onAppear {
            loadWarpForSelectedScreen()
        }
        .onChange(of: selectedScreenId) { _, _ in
            loadWarpForSelectedScreen()
        }
        .onChange(of: store.screenWarpRevision) { _, _ in
            if dragStartWarp == nil {
                loadWarpForSelectedScreen()
            }
        }
    }

    // MARK: Top Control Bar

    private var topControlBar: some View {
        VStack(alignment: .leading, spacing: 9) {
            HStack(spacing: 8) {
                Image(systemName: "rectangle.3.group")
                    .font(.system(size: 12.5, weight: .semibold))
                    .foregroundColor(palette.accentPrimary.swiftUIColor)

                Text("Output Geometry & Projection")
                    .font(.system(size: 12.5, weight: .bold))
                    .foregroundColor(palette.textPrimary.swiftUIColor)

                Spacer()

                // Segmented mode pills
                HStack(spacing: 2) {
                    ForEach(OutputGeometryMode.allCases) { item in
                        let selected = mode == item
                        let badgeActive: Bool = {
                            switch item {
                            case .position: return warp.isKeystoneModified
                            case .blend:    return warp.isBlendModified
                            case .crop:     return warp.isCropModified
                            }
                        }()
                        Button(action: {
                            withAnimation(.easeInOut(duration: 0.18)) {
                                mode = item
                                activeGuides = []
                                activeDragLabel = nil
                            }
                        }) {
                            HStack(spacing: 4) {
                                Image(systemName: item.icon)
                                    .font(.system(size: 10, weight: .semibold))
                                Text(item.rawValue)
                                    .font(.system(size: 10.5, weight: selected ? .semibold : .medium))
                                if badgeActive {
                                    Circle()
                                        .fill(selected ? palette.onProminentText : palette.accentPrimary.swiftUIColor)
                                        .frame(width: 5, height: 5)
                                }
                            }
                            .foregroundColor(selected ? palette.onProminentText : palette.textSecondary.swiftUIColor)
                            .padding(.horizontal, 9)
                            .padding(.vertical, 5)
                            .background(selected ? palette.accentPrimary.swiftUIColor : Color.clear)
                            .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                        }
                        .buttonStyle(.plain)
                    }
                }
                .padding(2)
                .background(palette.surfaceCanvas.swiftUIColor)
                .clipShape(RoundedRectangle(cornerRadius: 7, style: .continuous))
                .overlay(
                    RoundedRectangle(cornerRadius: 7, style: .continuous)
                        .stroke(palette.borderSubtle.swiftUIColor, lineWidth: 1)
                )

                // Reset active mode (or Shift-click resets all)
                Button(action: {
                    let resetAll = NSEvent.modifierFlags.contains(.shift)
                    withAnimation(.spring(response: 0.28, dampingFraction: 0.84)) {
                        if resetAll {
                            warp = .identity
                        } else {
                            switch mode {
                            case .position: warp = warp.resettingGeometry()
                            case .blend:    warp = warp.resettingBlend()
                            case .crop:     warp = warp.resettingCrop()
                            }
                        }
                    }
                    commitWarpImmediately(warp)
                }) {
                    HStack(spacing: 4) {
                        Image(systemName: "arrow.counterclockwise")
                            .font(.system(size: 10, weight: .semibold))
                        Text("Reset")
                            .font(.system(size: 10.5, weight: .semibold))
                    }
                    .foregroundColor(activeModeModified ? palette.textPrimary.swiftUIColor : palette.textMuted.swiftUIColor)
                    .padding(.horizontal, 8)
                    .padding(.vertical, 5)
                    .background(palette.surfaceCanvas.swiftUIColor)
                    .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                    .overlay(
                        RoundedRectangle(cornerRadius: 6, style: .continuous)
                            .stroke(palette.borderSubtle.swiftUIColor, lineWidth: 1)
                    )
                }
                .buttonStyle(.plain)
                .disabled(!activeModeModified && warp.isIdentity)
                .opacity((!activeModeModified && warp.isIdentity) ? 0.5 : 1.0)
                .help("Reset \(mode.rawValue) (Hold ⇧ to reset all geometry, blend & crop)")
            }

            // Optional screen selector pills (shown in Settings → Screens, hidden in Configure Screens sidebar)
            if showScreenPicker && !store.screens.isEmpty {
                HStack(spacing: 6) {
                    ForEach(store.screens) { screen in
                        let selected = screen.id == selectedScreenId
                        let isStage = screen.role == "stage"
                        Button(action: {
                            withAnimation(.easeOut(duration: 0.16)) {
                                selectedScreenId = screen.id
                            }
                            store.setActivePreviewScreen(screen.id)
                        }) {
                            HStack(spacing: 5) {
                                Image(systemName: isStage ? "person.wave.2.fill" : "tv.fill")
                                    .font(.system(size: 10))
                                    .foregroundColor(
                                        selected
                                            ? (isStage ? BrandTokens.Semantic.scriptureAmber.swiftUIColor : palette.accentPrimary.swiftUIColor)
                                            : palette.textMuted.swiftUIColor
                                    )
                                Text(screen.name)
                                    .font(.system(size: 11, weight: selected ? .semibold : .medium))
                                    .foregroundColor(selected ? palette.textPrimary.swiftUIColor : palette.textSecondary.swiftUIColor)
                            }
                            .padding(.horizontal, 9)
                            .padding(.vertical, 4)
                            .background(selected ? palette.surfacePanel.swiftUIColor : palette.surfaceCanvas.swiftUIColor.opacity(0.7))
                            .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                            .overlay(
                                RoundedRectangle(cornerRadius: 6, style: .continuous)
                                    .stroke(
                                        selected ? palette.accentPrimary.swiftUIColor.opacity(0.55) : palette.borderSubtle.swiftUIColor,
                                        lineWidth: 1
                                    )
                            )
                        }
                        .buttonStyle(.plain)
                    }
                    Spacer()
                }
            }
        }
    }

    // MARK: A/V Sync Test

    private var avSyncCalibrationPanel: some View {
        let avSyncScreenId = store.avSyncScreenId(preferring: selectedScreenId)
        return VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 10) {
                Text("Room audio delay")
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(palette.textPrimary.swiftUIColor)
                Slider(
                    value: Binding(
                        get: { Double(store.coreAudioDelayMs) },
                        set: { store.setCoreAudioDelayMs(Int($0.rounded())) }
                    ),
                    in: 0...500,
                    step: 1
                )
                .frame(minWidth: 160, maxWidth: 260)
                Stepper(
                    "\(store.coreAudioDelayMs) ms",
                    onIncrement: { store.setCoreAudioDelayMs(store.coreAudioDelayMs + 1) },
                    onDecrement: { store.setCoreAudioDelayMs(store.coreAudioDelayMs - 1) }
                )
                .font(.system(size: 11, weight: .medium).monospacedDigit())
                .fixedSize()
                Spacer(minLength: 8)
                Text(String(format: "Device output latency %.1f ms (compensated)", store.avSyncAudioLatencyMs))
                    .font(.system(size: 10).monospacedDigit())
                    .foregroundColor(palette.textSecondary.swiftUIColor)
            }
            ScreenPictureDelayControl(store: store, screenId: avSyncScreenId)
            Text("Adjust the delay until the beep lands on the white flash (needle at 0 ms). Beep heard while the needle is left of 0 = audio early: add delay. Right of 0 = audio late: reduce delay. Judge from the audience position, or film the screen and a speaker at 120–240 fps for a precise check.")
                .font(.system(size: 10))
                .foregroundColor(palette.textSecondary.swiftUIColor)
                .fixedSize(horizontal: false, vertical: true)
            StreamAudioDelayControl(store: store)
            Divider().overlay(palette.borderSubtle.swiftUIColor)
            AvSyncMeasureSection(store: store, screenId: avSyncScreenId)
        }
        .padding(8)
        .background(palette.surfaceCanvas.swiftUIColor)
        .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
    }

    // MARK: Projector Alignment & Broadcast Calibration Utility Strip

    private var testPatternCalibrationStrip: some View {
        let currentPattern = activeTestPattern
        let targetScreenId: String? = testPatternAllScreens ? nil : selectedScreenId
        let exportCandidate: PrezentTestPatternKind = currentPattern.isProcedural ? currentPattern : .alignmentGrid

        return VStack(alignment: .leading, spacing: 7) {
            HStack(spacing: 8) {
                Image(systemName: "scope")
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundColor(store.hasAnyActiveTestPattern
                        ? BrandTokens.Semantic.scriptureAmber.swiftUIColor
                        : palette.accentPrimary.swiftUIColor)

                Text("Projector Calibration")
                    .font(.system(size: 11, weight: .bold))
                    .foregroundColor(palette.textPrimary.swiftUIColor)

                // Scope toggle: This Screen vs All Screens
                HStack(spacing: 2) {
                    scopePill(title: "This Screen", active: !testPatternAllScreens) {
                        testPatternAllScreens = false
                    }
                    scopePill(title: "All Screens", active: testPatternAllScreens) {
                        testPatternAllScreens = true
                    }
                }
                .padding(2)
                .background(palette.surfaceCanvas.swiftUIColor)
                .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                .overlay(
                    RoundedRectangle(cornerRadius: 6, style: .continuous)
                        .stroke(palette.borderSubtle.swiftUIColor, lineWidth: 1)
                )

                Spacer()

                // Export lossless calibration chart PNG utility
                Menu {
                    Button("Export \(exportCandidate.title) — 1920×1080 (Full HD)") {
                        store.promptExportTestPatternPNG(
                            pattern: exportCandidate,
                            width: 1920,
                            height: 1080,
                            screenLabel: selectedScreenName.uppercased()
                        )
                    }
                    Button("Export \(exportCandidate.title) — 3840×2160 (4K UHD)") {
                        store.promptExportTestPatternPNG(
                            pattern: exportCandidate,
                            width: 3840,
                            height: 2160,
                            screenLabel: selectedScreenName.uppercased()
                        )
                    }
                    Button("Export \(exportCandidate.title) — 1280×720 (HD)") {
                        store.promptExportTestPatternPNG(
                            pattern: exportCandidate,
                            width: 1280,
                            height: 720,
                            screenLabel: selectedScreenName.uppercased()
                        )
                    }
                } label: {
                    HStack(spacing: 4) {
                        Image(systemName: "square.and.arrow.down")
                            .font(.system(size: 10, weight: .semibold))
                        Text("Export PNG")
                            .font(.system(size: 10.5, weight: .semibold))
                    }
                    .foregroundColor(palette.textSecondary.swiftUIColor)
                    .padding(.horizontal, 8)
                    .padding(.vertical, 4)
                    .background(palette.surfaceCanvas.swiftUIColor)
                    .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                    .overlay(
                        RoundedRectangle(cornerRadius: 6, style: .continuous)
                            .stroke(palette.borderSubtle.swiftUIColor, lineWidth: 1)
                    )
                }
                .menuStyle(.borderlessButton)
                .fixedSize()
                .help("Export the current calibration test pattern as a lossless 1080p or 4K PNG")

                if store.hasAnyActiveTestPattern {
                    Button(action: { store.clearAllTestPatterns() }) {
                        HStack(spacing: 4) {
                            Image(systemName: "xmark.circle.fill")
                                .font(.system(size: 10.5, weight: .semibold))
                            Text("Clear Pattern")
                                .font(.system(size: 10.5, weight: .bold))
                        }
                        .foregroundColor(.white)
                        .padding(.horizontal, 8)
                        .padding(.vertical, 4)
                        .background(Color(red: 0.78, green: 0.34, blue: 0.08))
                        .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                    }
                    .buttonStyle(.plain)
                    .help("Immediately turn off all active calibration test patterns across every screen")
                }
            }

            // Industry-standard test pattern pill selector
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 5) {
                    ForEach(PrezentTestPatternKind.allCases) { kind in
                        let selected = (currentPattern == kind)
                        let isLiveSelected = selected && kind != .off
                        Button(action: {
                            if kind == .customImage {
                                store.promptChooseCustomTestPatternImage(screenId: targetScreenId)
                            } else if kind == .avSync && !selected {
                                store.requestAvSyncTest(screenId: targetScreenId)
                            } else if selected && kind != .off {
                                store.setTestPattern(.off, screenId: targetScreenId)
                            } else {
                                store.setTestPattern(kind, screenId: targetScreenId)
                            }
                        }) {
                            HStack(spacing: 4) {
                                Image(systemName: kind.icon)
                                    .font(.system(size: 10, weight: .semibold))
                                Text(kind.shortLabel)
                                    .font(.system(size: 10.5, weight: selected ? .bold : .medium))
                            }
                            .foregroundColor(
                                isLiveSelected
                                    ? Color(red: 0.06, green: 0.07, blue: 0.10)
                                    : (selected ? palette.textPrimary.swiftUIColor : palette.textSecondary.swiftUIColor)
                            )
                            .padding(.horizontal, 8)
                            .padding(.vertical, 5)
                            .background(
                                isLiveSelected
                                    ? BrandTokens.Semantic.scriptureAmber.swiftUIColor
                                    : (selected ? palette.surfacePanel.swiftUIColor : palette.surfaceCanvas.swiftUIColor)
                            )
                            .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                            .overlay(
                                RoundedRectangle(cornerRadius: 6, style: .continuous)
                                    .stroke(
                                        isLiveSelected
                                            ? BrandTokens.Semantic.scriptureAmber.swiftUIColor
                                            : (selected ? palette.accentPrimary.swiftUIColor.opacity(0.6) : palette.borderSubtle.swiftUIColor),
                                        lineWidth: 1
                                    )
                            )
                        }
                        .buttonStyle(.plain)
                        .help(kind.tooltip)
                    }
                }
            }

            if store.isAvSyncTestActive {
                avSyncCalibrationPanel
            }
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 8)
        .background(palette.surfacePanel.swiftUIColor.opacity(0.55))
        .clipShape(RoundedRectangle(cornerRadius: 8, style: .continuous))
        .overlay(
            RoundedRectangle(cornerRadius: 8, style: .continuous)
                .stroke(
                    store.hasAnyActiveTestPattern
                        ? BrandTokens.Semantic.scriptureAmber.swiftUIColor.opacity(0.55)
                        : palette.borderSubtle.swiftUIColor,
                    lineWidth: 1
                )
        )
    }

    private func scopePill(title: String, active: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Text(title)
                .font(.system(size: 10, weight: active ? .semibold : .medium))
                .foregroundColor(active ? palette.textPrimary.swiftUIColor : palette.textMuted.swiftUIColor)
                .padding(.horizontal, 7)
                .padding(.vertical, 3)
                .background(active ? palette.surfacePanel.swiftUIColor : Color.clear)
                .clipShape(RoundedRectangle(cornerRadius: 4.5, style: .continuous))
        }
        .buttonStyle(.plain)
    }

    // MARK: Frame Mapping

    private func computeOutputFrameRect(in size: CGSize) -> CGRect {
        let padX: CGFloat = 46
        let padY: CGFloat = 34
        let availW = max(120, size.width - padX * 2)
        let availH = max(80, size.height - padY * 2)
        let aspect: CGFloat = 16.0 / 9.0
        let w: CGFloat
        let h: CGFloat
        if availW / availH > aspect {
            h = availH
            w = h * aspect
        } else {
            w = availW
            h = w / aspect
        }
        return CGRect(
            x: (size.width - w) * 0.5,
            y: (size.height - h) * 0.5,
            width: w,
            height: h
        )
    }

    private func stagePoint(for normalized: CGPoint, in frameRect: CGRect) -> CGPoint {
        CGPoint(
            x: frameRect.minX + normalized.x * frameRect.width,
            y: frameRect.minY + normalized.y * frameRect.height
        )
    }

    private func normalizedPoint(for stagePt: CGPoint, in frameRect: CGRect) -> CGPoint {
        CGPoint(
            x: (stagePt.x - frameRect.minX) / max(1, frameRect.width),
            y: (stagePt.y - frameRect.minY) / max(1, frameRect.height)
        )
    }

    private func referenceFrameOverlay(frameRect: CGRect) -> some View {
        Canvas { ctx, _ in
            // 100% output frame reference outline
            let outer = Path(roundedRect: frameRect, cornerRadius: 3)
            ctx.stroke(
                outer,
                with: .color(palette.borderStrong.swiftUIColor.opacity(0.65)),
                style: StrokeStyle(lineWidth: 1, dash: [4, 4])
            )

            // Center crosshair ticks
            let cx = frameRect.midX
            let cy = frameRect.midY
            var cross = Path()
            cross.move(to: CGPoint(x: cx - 7, y: cy))
            cross.addLine(to: CGPoint(x: cx + 7, y: cy))
            cross.move(to: CGPoint(x: cx, y: cy - 7))
            cross.addLine(to: CGPoint(x: cx, y: cy + 7))
            ctx.stroke(cross, with: .color(palette.borderStrong.swiftUIColor.opacity(0.45)), lineWidth: 1)

            // TV-safe 95% subtle guide in position mode
            if mode == .position {
                let safe = frameRect.insetBy(dx: frameRect.width * 0.025, dy: frameRect.height * 0.025)
                ctx.stroke(
                    Path(safe),
                    with: .color(palette.borderSubtle.swiftUIColor.opacity(0.45)),
                    style: StrokeStyle(lineWidth: 0.75, dash: [2, 4])
                )
            }
        }
        .allowsHitTesting(false)
    }

    // MARK: Mode 1 — Position & 4-Corner Keystone Stage

    @ViewBuilder
    private func positionKeystoneStage(frameRect: CGRect) -> some View {
        let pTL = stagePoint(for: warp.tl, in: frameRect)
        let pTR = stagePoint(for: warp.tr, in: frameRect)
        let pBR = stagePoint(for: warp.br, in: frameRect)
        let pBL = stagePoint(for: warp.bl, in: frameRect)
        let centerPt = stagePoint(for: warp.centroid, in: frameRect)

        // Bilinear warped preview quad + optical mesh
        Canvas { ctx, _ in
            var quad = Path()
            quad.move(to: pTL)
            quad.addLine(to: pTR)
            quad.addLine(to: pBR)
            quad.addLine(to: pBL)
            quad.closeSubpath()

            // Backdrop gradient mirroring Prezent compositor prism bloom
            ctx.fill(
                quad,
                with: .linearGradient(
                    Gradient(colors: [
                        Color(red: 0.07, green: 0.11, blue: 0.18),
                        Color(red: 0.05, green: 0.07, blue: 0.12),
                        Color(red: 0.11, green: 0.08, blue: 0.14)
                    ]),
                    startPoint: pTL,
                    endPoint: pBR
                )
            )

            // Soft cyan/coral prism bloom clipped to the warped quad
            ctx.drawLayer { layer in
                layer.clip(to: quad)
                let cyanCenter = stagePoint(for: warp.bilinearPoint(u: 0.30, v: 0.38), in: frameRect)
                let coralCenter = stagePoint(for: warp.bilinearPoint(u: 0.74, v: 0.68), in: frameRect)
                let bloomR = max(frameRect.width, frameRect.height) * 0.45
                layer.fill(
                    Path(ellipseIn: CGRect(x: cyanCenter.x - bloomR, y: cyanCenter.y - bloomR, width: bloomR * 2, height: bloomR * 2)),
                    with: .radialGradient(
                        Gradient(colors: [BrandTokens.BrandAccents.prismCyan.swiftUIColor.opacity(0.24), .clear]),
                        center: cyanCenter,
                        startRadius: 2,
                        endRadius: bloomR
                    )
                )
                layer.fill(
                    Path(ellipseIn: CGRect(x: coralCenter.x - bloomR, y: coralCenter.y - bloomR, width: bloomR * 2, height: bloomR * 2)),
                    with: .radialGradient(
                        Gradient(colors: [BrandTokens.BrandAccents.prismCoral.swiftUIColor.opacity(0.18), .clear]),
                        center: coralCenter,
                        startRadius: 2,
                        endRadius: bloomR
                    )
                )

                // 4x3 bilinear calibration grid
                if showCalibrationMesh {
                    let meshColor = Color.white.opacity(0.14)
                    for i in 1...3 {
                        let u = Double(i) / 4.0
                        var line = Path()
                        line.move(to: stagePoint(for: warp.bilinearPoint(u: u, v: 0), in: frameRect))
                        line.addLine(to: stagePoint(for: warp.bilinearPoint(u: u, v: 1), in: frameRect))
                        layer.stroke(line, with: .color(meshColor), lineWidth: 0.75)
                    }
                    for j in 1...2 {
                        let v = Double(j) / 3.0
                        var line = Path()
                        line.move(to: stagePoint(for: warp.bilinearPoint(u: 0, v: v), in: frameRect))
                        line.addLine(to: stagePoint(for: warp.bilinearPoint(u: 1, v: v), in: frameRect))
                        layer.stroke(line, with: .color(meshColor), lineWidth: 0.75)
                    }
                }
            }

            // Crisp active quad perimeter
            ctx.stroke(
                quad,
                with: .color(palette.accentPrimary.swiftUIColor.opacity(isPanningQuad ? 1.0 : 0.88)),
                lineWidth: isPanningQuad ? 2.2 : 1.75
            )
        }
        .allowsHitTesting(false)

        // Miniature live slide text (or active test pattern indicator) centered inside the warped quad
        let approxW = max(60, hypot(pTR.x - pTL.x, pTR.y - pTL.y) * 0.78)
        let quadPattern = store.activeTestPattern(for: selectedScreenId)
        VStack(spacing: 3) {
            if quadPattern != .off {
                HStack(spacing: 4) {
                    Image(systemName: quadPattern.icon)
                        .font(.system(size: 10, weight: .bold))
                    Text(quadPattern.title.uppercased())
                        .font(.system(size: min(11.5, max(8.5, approxW * 0.044)), weight: .bold, design: .monospaced))
                }
                .foregroundColor(BrandTokens.Semantic.scriptureAmber.swiftUIColor)
                .lineLimit(1)
            } else {
                Text(samplePreviewHeadline)
                    .font(.system(size: min(14, max(9.5, approxW * 0.055)), weight: .bold))
                    .foregroundColor(.white.opacity(0.92))
                    .multilineTextAlignment(.center)
                    .lineLimit(2)
            }
            Text("Drag interior to move · Corners to keystone")
                .font(.system(size: 9, weight: .medium))
                .foregroundColor(Color.white.opacity(0.45))
                .lineLimit(1)
        }
        .frame(maxWidth: approxW)
        .position(centerPt)
        .allowsHitTesting(false)

        // Interior pan gesture hit shape
        QuadHitShape(pTL: pTL, pTR: pTR, pBR: pBR, pBL: pBL)
            .fill(Color.white.opacity(0.001))
            .gesture(
                DragGesture(minimumDistance: 2, coordinateSpace: .named("geometryStage"))
                    .onChanged { value in
                        if dragStartWarp == nil {
                            dragStartWarp = warp
                            isPanningQuad = true
                        }
                        guard let start = dragStartWarp else { return }
                        let precision: CGFloat = NSEvent.modifierFlags.contains(.shift) ? 0.2 : 1.0
                        let snapOn = !NSEvent.modifierFlags.contains(.option)
                        let dNorm = CGSize(
                            width: (value.translation.width * precision) / max(1, frameRect.width),
                            height: (value.translation.height * precision) / max(1, frameRect.height)
                        )
                        let result = ScreenGeometryMath.panQuad(from: start, delta: dNorm, snapEnabled: snapOn)
                        warp = result.warp
                        activeGuides = result.guides
                        let dxPct = Int(((warp.centroid.x - 0.5) * 100).rounded())
                        let dyPct = Int(((warp.centroid.y - 0.5) * 100).rounded())
                        activeDragLabel = "Offset \(dxPct >= 0 ? "+\(dxPct)" : "\(dxPct)")%, \(dyPct >= 0 ? "+\(dyPct)" : "\(dyPct)")%"
                        commitWarpThrottled(warp)
                    }
                    .onEnded { _ in
                        isPanningQuad = false
                        dragStartWarp = nil
                        activeGuides = []
                        activeDragLabel = nil
                        commitWarpImmediately(warp)
                    }
            )

        // 4 Edge Midpoint Handles (parallel edge pull)
        ForEach(WarpEdge.allCases) { edge in
            let pt = stagePoint(for: warp.edgeMidpoint(edge), in: frameRect)
            let isHorizontal = (edge == .top || edge == .bottom)
            let active = draggingEdge == edge || hoveredEdge == edge

            RoundedRectangle(cornerRadius: 4, style: .continuous)
                .fill(active ? palette.accentPrimary.swiftUIColor : palette.surfacePanel.swiftUIColor)
                .frame(width: isHorizontal ? 24 : 7, height: isHorizontal ? 7 : 24)
                .overlay(
                    RoundedRectangle(cornerRadius: 4, style: .continuous)
                        .stroke(palette.accentPrimary.swiftUIColor, lineWidth: 1.25)
                )
                .padding(8)
                .contentShape(Rectangle())
                .position(pt)
                .onHover { hovering in
                    hoveredEdge = hovering ? edge : (hoveredEdge == edge ? nil : hoveredEdge)
                }
                .gesture(
                    DragGesture(minimumDistance: 0, coordinateSpace: .named("geometryStage"))
                        .onChanged { value in
                            if dragStartWarp == nil {
                                dragStartWarp = warp
                                draggingEdge = edge
                            }
                            guard let start = dragStartWarp else { return }
                            let precision: CGFloat = NSEvent.modifierFlags.contains(.shift) ? 0.2 : 1.0
                            let snapOn = !NSEvent.modifierFlags.contains(.option)
                            let dNorm = CGSize(
                                width: (value.translation.width * precision) / max(1, frameRect.width),
                                height: (value.translation.height * precision) / max(1, frameRect.height)
                            )
                            let result = ScreenGeometryMath.moveEdge(edge, from: start, delta: dNorm, snapEnabled: snapOn)
                            warp = result.warp
                            activeGuides = result.guides
                            let mid = warp.edgeMidpoint(edge)
                            let valPct = (edge == .top || edge == .bottom) ? mid.y * 100 : mid.x * 100
                            activeDragLabel = "\(edge.rawValue) Edge  \(String(format: "%.1f%%", valPct))"
                            commitWarpThrottled(warp)
                        }
                        .onEnded { _ in
                            draggingEdge = nil
                            dragStartWarp = nil
                            activeGuides = []
                            activeDragLabel = nil
                            commitWarpImmediately(warp)
                        }
                )
        }

        // 4 Corner Pin Handles (TL, TR, BR, BL)
        ForEach(WarpCorner.allCases) { corner in
            let pt = stagePoint(for: warp.cornerPoint(corner), in: frameRect)
            let isDragging = draggingCorner == corner
            let isHovered = hoveredCorner == corner
            let active = isDragging || isHovered

            ZStack {
                Circle()
                    .fill(palette.accentPrimary.swiftUIColor.opacity(active ? 0.28 : 0.0))
                    .frame(width: 26, height: 26)
                Circle()
                    .fill(isDragging ? palette.accentPrimary.swiftUIColor : palette.surfacePanel.swiftUIColor)
                    .frame(width: active ? 15 : 13, height: active ? 15 : 13)
                    .overlay(
                        Circle()
                            .stroke(palette.accentPrimary.swiftUIColor, lineWidth: 2)
                    )
                    .shadow(color: Color.black.opacity(0.45), radius: 4, y: 2)
            }
            .frame(width: 28, height: 28)
            .contentShape(Circle())
            .position(pt)
            .onHover { hovering in
                hoveredCorner = hovering ? corner : (hoveredCorner == corner ? nil : hoveredCorner)
            }
            .onTapGesture(count: 2) {
                withAnimation(.spring(response: 0.25, dampingFraction: 0.82)) {
                    warp.setCorner(corner, to: corner.homePoint)
                }
                commitWarpImmediately(warp)
            }
            .gesture(
                DragGesture(minimumDistance: 0, coordinateSpace: .named("geometryStage"))
                    .onChanged { value in
                        if dragStartWarp == nil {
                            dragStartWarp = warp
                            draggingCorner = corner
                        }
                        guard let start = dragStartWarp else { return }
                        let precision: CGFloat = NSEvent.modifierFlags.contains(.shift) ? 0.2 : 1.0
                        let snapOn = !NSEvent.modifierFlags.contains(.option)
                        let startPt = start.cornerPoint(corner)
                        let proposed = CGPoint(
                            x: startPt.x + (value.translation.width * precision) / max(1, frameRect.width),
                            y: startPt.y + (value.translation.height * precision) / max(1, frameRect.height)
                        )
                        let result = ScreenGeometryMath.moveCorner(corner, in: start, to: proposed, snapEnabled: snapOn)
                        warp = result.warp
                        activeGuides = result.guides
                        let curr = warp.cornerPoint(corner)
                        activeDragLabel = "\(corner.rawValue)  \(String(format: "%.1f%%, %.1f%%", curr.x * 100, curr.y * 100))"
                        commitWarpThrottled(warp)
                    }
                    .onEnded { _ in
                        draggingCorner = nil
                        dragStartWarp = nil
                        activeGuides = []
                        activeDragLabel = nil
                        commitWarpImmediately(warp)
                    }
            )
            .help("\(corner.rawValue) corner pin — Drag to keystone · Double-click to snap home")
        }
    }

    // MARK: Mode 2 — 4-Edge Cosine-Gamma Edge Blend Stage

    @ViewBuilder
    private func edgeBlendStage(frameRect: CGRect) -> some View {
        let liftShade = Color(white: warp.blackLevelLift)
        let leftW = frameRect.width * CGFloat(warp.blendLeft)
        let rightW = frameRect.width * CGFloat(warp.blendRight)
        let topH = frameRect.height * CGFloat(warp.blendTop)
        let botH = frameRect.height * CGFloat(warp.blendBottom)

        // Live simulated screen with exact cosine-gamma feather curtains on all 4 edges
        ZStack {
            RoundedRectangle(cornerRadius: 4, style: .continuous)
                .fill(
                    LinearGradient(
                        colors: [
                            Color(red: 0.11, green: 0.19, blue: 0.30),
                            Color(red: 0.08, green: 0.12, blue: 0.21),
                            Color(red: 0.18, green: 0.12, blue: 0.19)
                        ],
                        startPoint: .topLeading,
                        endPoint: .bottomTrailing
                    )
                )

            // Subtle pattern to make edge falloff immediately obvious
            VStack(spacing: 4) {
                Text(samplePreviewHeadline)
                    .font(.system(size: 13.5, weight: .bold))
                    .foregroundColor(.white.opacity(0.92))
                    .multilineTextAlignment(.center)
                    .lineLimit(2)
                Text("Drag any glowing edge handle inward to feather overlap")
                    .font(.system(size: 9.5, weight: .medium))
                    .foregroundColor(.white.opacity(0.55))
            }
            .padding(.horizontal, 18)

            // Left cosine-gamma feather ramp
            if leftW > 0.5 {
                HStack(spacing: 0) {
                    LinearGradient(
                        stops: cosineGammaStops(gamma: warp.blendGamma, blackLift: liftShade),
                        startPoint: .leading,
                        endPoint: .trailing
                    )
                    .frame(width: leftW)
                    Spacer(minLength: 0)
                }
            }
            // Right cosine-gamma feather ramp
            if rightW > 0.5 {
                HStack(spacing: 0) {
                    Spacer(minLength: 0)
                    LinearGradient(
                        stops: cosineGammaStops(gamma: warp.blendGamma, blackLift: liftShade),
                        startPoint: .trailing,
                        endPoint: .leading
                    )
                    .frame(width: rightW)
                }
            }
            // Top cosine-gamma feather ramp
            if topH > 0.5 {
                VStack(spacing: 0) {
                    LinearGradient(
                        stops: cosineGammaStops(gamma: warp.blendGamma, blackLift: liftShade),
                        startPoint: .top,
                        endPoint: .bottom
                    )
                    .frame(height: topH)
                    Spacer(minLength: 0)
                }
            }
            // Bottom cosine-gamma feather ramp
            if botH > 0.5 {
                VStack(spacing: 0) {
                    Spacer(minLength: 0)
                    LinearGradient(
                        stops: cosineGammaStops(gamma: warp.blendGamma, blackLift: liftShade),
                        startPoint: .bottom,
                        endPoint: .top
                    )
                    .frame(height: botH)
                }
            }
        }
        .frame(width: frameRect.width, height: frameRect.height)
        .clipShape(RoundedRectangle(cornerRadius: 4, style: .continuous))
        .overlay(
            RoundedRectangle(cornerRadius: 4, style: .continuous)
                .stroke(palette.borderStrong.swiftUIColor, lineWidth: 1)
        )
        .position(x: frameRect.midX, y: frameRect.midY)
        .allowsHitTesting(false)

        // 4 Draggable Edge Blend Boundary Handles
        blendHandle(edge: .left, frameRect: frameRect, value: warp.blendLeft)
        blendHandle(edge: .right, frameRect: frameRect, value: warp.blendRight)
        blendHandle(edge: .top, frameRect: frameRect, value: warp.blendTop)
        blendHandle(edge: .bottom, frameRect: frameRect, value: warp.blendBottom)
    }

    private func cosineGammaStops(gamma: Double, blackLift: Color) -> [Gradient.Stop] {
        let count = 10
        return (0...count).map { i in
            let t = Double(i) / Double(count)
            let alpha = ScreenWarpModel.edgeBlendAlpha(distance: t, width: 1.0, gamma: gamma)
            return Gradient.Stop(color: blackLift.opacity(1.0 - alpha), location: t)
        }
    }

    @ViewBuilder
    private func blendHandle(edge: WarpEdge, frameRect: CGRect, value: Double) -> some View {
        let isVerticalLine = (edge == .left || edge == .right)
        let pos: CGPoint = {
            switch edge {
            case .left:   return CGPoint(x: frameRect.minX + frameRect.width * CGFloat(value), y: frameRect.midY)
            case .right:  return CGPoint(x: frameRect.maxX - frameRect.width * CGFloat(value), y: frameRect.midY)
            case .top:    return CGPoint(x: frameRect.midX, y: frameRect.minY + frameRect.height * CGFloat(value))
            case .bottom: return CGPoint(x: frameRect.midX, y: frameRect.maxY - frameRect.height * CGFloat(value))
            }
        }()
        let active = draggingEdge == edge || hoveredEdge == edge
        let tint = BrandTokens.BrandAccents.prismCoral.swiftUIColor

        ZStack {
            // Dashed curtain line across frame
            Rectangle()
                .fill(tint.opacity(active ? 0.95 : (value > 0.002 ? 0.65 : 0.25)))
                .frame(
                    width: isVerticalLine ? (active ? 2 : 1.25) : frameRect.width,
                    height: isVerticalLine ? frameRect.height : (active ? 2 : 1.25)
                )

            // Tactile thumb pill
            HStack(spacing: 3) {
                Text("\(Int((value * 100).rounded()))%")
                    .font(.system(size: 9, weight: .bold, design: .monospaced))
                    .monospacedDigit()
            }
            .foregroundColor(active ? Color.black : .white)
            .padding(.horizontal, 6)
            .padding(.vertical, 3)
            .background(active ? tint : palette.surfacePanel.swiftUIColor.opacity(0.95))
            .clipShape(Capsule())
            .overlay(Capsule().stroke(tint, lineWidth: 1.25))
            .shadow(color: Color.black.opacity(0.4), radius: 4, y: 2)
        }
        .frame(
            width: isVerticalLine ? 38 : max(36, frameRect.width - 28),
            height: isVerticalLine ? max(36, frameRect.height - 28) : 28
        )
        .contentShape(Rectangle())
        .position(pos)
        .onHover { hovering in
            hoveredEdge = hovering ? edge : (hoveredEdge == edge ? nil : hoveredEdge)
        }
        .gesture(
            DragGesture(minimumDistance: 0, coordinateSpace: .named("geometryStage"))
                .onChanged { drag in
                    if dragStartWarp == nil {
                        dragStartWarp = warp
                        draggingEdge = edge
                    }
                    guard let start = dragStartWarp else { return }
                    let precision: CGFloat = NSEvent.modifierFlags.contains(.shift) ? 0.2 : 1.0
                    let snapOn = !NSEvent.modifierFlags.contains(.option)
                    let raw: Double
                    switch edge {
                    case .left:
                        raw = start.blendLeft + Double((drag.translation.width * precision) / max(1, frameRect.width))
                    case .right:
                        raw = start.blendRight - Double((drag.translation.width * precision) / max(1, frameRect.width))
                    case .top:
                        raw = start.blendTop + Double((drag.translation.height * precision) / max(1, frameRect.height))
                    case .bottom:
                        raw = start.blendBottom - Double((drag.translation.height * precision) / max(1, frameRect.height))
                    }
                    let snapped = ScreenGeometryMath.snapBlendWidth(raw, snapEnabled: snapOn)
                    switch edge {
                    case .left:   warp.blendLeft = snapped
                    case .right:  warp.blendRight = snapped
                    case .top:    warp.blendTop = snapped
                    case .bottom: warp.blendBottom = snapped
                    }
                    activeDragLabel = "\(edge.rawValue) Blend  \(String(format: "%.1f%%", snapped * 100))"
                    commitWarpThrottled(warp)
                }
                .onEnded { _ in
                    draggingEdge = nil
                    dragStartWarp = nil
                    activeDragLabel = nil
                    commitWarpImmediately(warp)
                }
        )
    }

    // MARK: Mode 3 — LED Wall Sub-Region Crop Stage

    @ViewBuilder
    private func ledCropStage(frameRect: CGRect) -> some View {
        let cropRect = CGRect(
            x: frameRect.minX + frameRect.width * CGFloat(warp.ledCropX),
            y: frameRect.minY + frameRect.height * CGFloat(warp.ledCropY),
            width: frameRect.width * CGFloat(warp.ledCropW),
            height: frameRect.height * CGFloat(warp.ledCropH)
        )
        let pxW = Int((warp.ledCropW * 1920.0).rounded())
        let pxH = Int((warp.ledCropH * 1080.0).rounded())

        // Base full 16:9 composition
        ZStack {
            RoundedRectangle(cornerRadius: 4, style: .continuous)
                .fill(
                    LinearGradient(
                        colors: [
                            Color(red: 0.09, green: 0.14, blue: 0.24),
                            Color(red: 0.06, green: 0.09, blue: 0.16),
                            Color(red: 0.14, green: 0.09, blue: 0.16)
                        ],
                        startPoint: .topLeading,
                        endPoint: .bottomTrailing
                    )
                )
            Text(samplePreviewHeadline)
                .font(.system(size: 13.5, weight: .bold))
                .foregroundColor(.white.opacity(0.88))
                .multilineTextAlignment(.center)
                .lineLimit(2)
                .padding(.horizontal, 16)
        }
        .frame(width: frameRect.width, height: frameRect.height)
        .clipShape(RoundedRectangle(cornerRadius: 4, style: .continuous))
        .position(x: frameRect.midX, y: frameRect.midY)
        .allowsHitTesting(false)

        // Dimmed outer matte with luminous crop cutout + 3x3 LED cabinet grid
        Canvas { ctx, _ in
            var mask = Path()
            mask.addRect(frameRect)
            mask.addRect(cropRect)
            ctx.fill(mask, with: .color(Color.black.opacity(0.62)), style: FillStyle(eoFill: true))

            // Subtle 3x3 grid inside active LED slice
            let gridColor = Color.white.opacity(0.18)
            for i in 1...2 {
                let x = cropRect.minX + cropRect.width * CGFloat(i) / 3.0
                var vl = Path()
                vl.move(to: CGPoint(x: x, y: cropRect.minY))
                vl.addLine(to: CGPoint(x: x, y: cropRect.maxY))
                ctx.stroke(vl, with: .color(gridColor), lineWidth: 0.75)

                let y = cropRect.minY + cropRect.height * CGFloat(i) / 3.0
                var hl = Path()
                hl.move(to: CGPoint(x: cropRect.minX, y: y))
                hl.addLine(to: CGPoint(x: cropRect.maxX, y: y))
                ctx.stroke(hl, with: .color(gridColor), lineWidth: 0.75)
            }

            ctx.stroke(
                Path(cropRect),
                with: .color(palette.accentPrimary.swiftUIColor),
                lineWidth: 2
            )
        }
        .allowsHitTesting(false)

        // Centered pixel-size badge inside crop viewport
        Text("\(pxW) × \(pxH)")
            .font(.system(size: 10.5, weight: .bold, design: .monospaced))
            .monospacedDigit()
            .foregroundColor(.white)
            .padding(.horizontal, 8)
            .padding(.vertical, 3)
            .background(Color.black.opacity(0.62))
            .clipShape(Capsule())
            .overlay(Capsule().stroke(palette.accentPrimary.swiftUIColor.opacity(0.6), lineWidth: 1))
            .position(x: cropRect.midX, y: cropRect.midY)
            .allowsHitTesting(false)

        // Pan interior of LED crop
        Rectangle()
            .fill(Color.white.opacity(0.001))
            .frame(width: max(24, cropRect.width - 16), height: max(24, cropRect.height - 16))
            .position(x: cropRect.midX, y: cropRect.midY)
            .gesture(ledCropDragGesture(edge: nil, corner: nil, frameRect: frameRect))

        // 4 Edge resize handles
        ForEach(WarpEdge.allCases) { edge in
            let pt: CGPoint = {
                switch edge {
                case .top:    return CGPoint(x: cropRect.midX, y: cropRect.minY)
                case .bottom: return CGPoint(x: cropRect.midX, y: cropRect.maxY)
                case .left:   return CGPoint(x: cropRect.minX, y: cropRect.midY)
                case .right:  return CGPoint(x: cropRect.maxX, y: cropRect.midY)
                }
            }()
            let horiz = (edge == .top || edge == .bottom)
            RoundedRectangle(cornerRadius: 3)
                .fill(palette.accentPrimary.swiftUIColor)
                .frame(width: horiz ? 22 : 6, height: horiz ? 6 : 22)
                .padding(8)
                .contentShape(Rectangle())
                .position(pt)
                .gesture(ledCropDragGesture(edge: edge, corner: nil, frameRect: frameRect))
        }

        // 4 Corner resize handles
        ForEach(WarpCorner.allCases) { corner in
            let pt: CGPoint = {
                switch corner {
                case .topLeft:     return CGPoint(x: cropRect.minX, y: cropRect.minY)
                case .topRight:    return CGPoint(x: cropRect.maxX, y: cropRect.minY)
                case .bottomRight: return CGPoint(x: cropRect.maxX, y: cropRect.maxY)
                case .bottomLeft:  return CGPoint(x: cropRect.minX, y: cropRect.maxY)
                }
            }()
            Circle()
                .fill(palette.surfacePanel.swiftUIColor)
                .frame(width: 13, height: 13)
                .overlay(Circle().stroke(palette.accentPrimary.swiftUIColor, lineWidth: 2))
                .padding(7)
                .contentShape(Circle())
                .position(pt)
                .gesture(ledCropDragGesture(edge: nil, corner: corner, frameRect: frameRect))
        }
    }

    private func ledCropDragGesture(edge: WarpEdge?, corner: WarpCorner?, frameRect: CGRect) -> some Gesture {
        DragGesture(minimumDistance: 0, coordinateSpace: .named("geometryStage"))
            .onChanged { value in
                if dragStartWarp == nil { dragStartWarp = warp }
                guard let start = dragStartWarp else { return }
                let precision: CGFloat = NSEvent.modifierFlags.contains(.shift) ? 0.2 : 1.0
                let snapOn = !NSEvent.modifierFlags.contains(.option)
                let dNorm = CGSize(
                    width: (value.translation.width * precision) / max(1, frameRect.width),
                    height: (value.translation.height * precision) / max(1, frameRect.height)
                )
                let result = ScreenGeometryMath.adjustLedCrop(
                    from: start,
                    edge: edge,
                    corner: corner,
                    delta: dNorm,
                    snapEnabled: snapOn
                )
                warp = result.warp
                activeGuides = result.guides
                let pxW = Int((warp.ledCropW * 1920).rounded())
                let pxH = Int((warp.ledCropH * 1080).rounded())
                let pxX = Int((warp.ledCropX * 1920).rounded())
                let pxY = Int((warp.ledCropY * 1080).rounded())
                activeDragLabel = "LED \(pxW)×\(pxH) @ (\(pxX), \(pxY))"
                commitWarpThrottled(warp)
            }
            .onEnded { _ in
                dragStartWarp = nil
                activeGuides = []
                activeDragLabel = nil
                commitWarpImmediately(warp)
            }
    }

    // MARK: Bottom Precision Controls Strip

    @ViewBuilder
    private var bottomPrecisionStrip: some View {
        switch mode {
        case .position:
            VStack(alignment: .leading, spacing: 9) {
                // Quick Presets + Uniform Scale + Center
                HStack(spacing: 6) {
                    ForEach(GeometryPreset.allCases) { preset in
                        let isMatch = matchesGeometryPreset(preset)
                        Button(preset.rawValue) {
                            withAnimation(.spring(response: 0.28, dampingFraction: 0.84)) {
                                warp = preset.applying(to: warp)
                            }
                            commitWarpImmediately(warp)
                        }
                        .buttonStyle(.plain)
                        .font(.system(size: 10.5, weight: isMatch ? .semibold : .medium))
                        .foregroundColor(isMatch ? palette.onProminentText : palette.textSecondary.swiftUIColor)
                        .padding(.horizontal, 8)
                        .padding(.vertical, 4)
                        .background(isMatch ? palette.accentPrimary.swiftUIColor : palette.surfaceCanvas.swiftUIColor)
                        .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                        .overlay(
                            RoundedRectangle(cornerRadius: 6, style: .continuous)
                                .stroke(isMatch ? palette.accentPrimary.swiftUIColor : palette.borderSubtle.swiftUIColor, lineWidth: 1)
                        )
                    }

                    Spacer(minLength: 6)

                    Button(action: {
                        withAnimation(.spring(response: 0.26, dampingFraction: 0.84)) {
                            warp = ScreenGeometryMath.centered(warp)
                        }
                        commitWarpImmediately(warp)
                    }) {
                        HStack(spacing: 4) {
                            Image(systemName: "scope")
                                .font(.system(size: 10, weight: .semibold))
                            Text("Center")
                                .font(.system(size: 10.5, weight: .semibold))
                        }
                        .foregroundColor(palette.textPrimary.swiftUIColor)
                        .padding(.horizontal, 8)
                        .padding(.vertical, 4)
                        .background(palette.surfaceCanvas.swiftUIColor)
                        .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                        .overlay(
                            RoundedRectangle(cornerRadius: 6, style: .continuous)
                                .stroke(palette.borderSubtle.swiftUIColor, lineWidth: 1)
                        )
                    }
                    .buttonStyle(.plain)
                }

                // Scale Slider + Compact 4-Corner Coordinate Telemetry
                HStack(spacing: 12) {
                    HStack(spacing: 6) {
                        Text("Scale")
                            .font(.system(size: 11, weight: .medium))
                            .foregroundColor(palette.textSecondary.swiftUIColor)
                        Slider(
                            value: Binding(
                                get: { min(max(warp.averageScale, 0.40), 1.25) },
                                set: { newScale in
                                    warp = ScreenGeometryMath.scaled(warp, to: newScale)
                                    commitWarpThrottled(warp)
                                }
                            ),
                            in: 0.40...1.25,
                            onEditingChanged: { editing in
                                if !editing { commitWarpImmediately(warp) }
                            }
                        )
                        .frame(width: 118)
                        Text("\(Int((warp.averageScale * 100).rounded()))%")
                            .font(.system(size: 10.5, weight: .semibold, design: .monospaced))
                            .monospacedDigit()
                            .foregroundColor(palette.textPrimary.swiftUIColor)
                            .frame(width: 38, alignment: .trailing)
                    }

                    Spacer(minLength: 4)

                    HStack(spacing: 10) {
                        cornerReadout("TL", warp.tl)
                        cornerReadout("TR", warp.tr)
                        cornerReadout("BL", warp.bl)
                        cornerReadout("BR", warp.br)
                    }
                }
            }

        case .blend:
            VStack(alignment: .leading, spacing: 9) {
                HStack(spacing: 10) {
                    blendBadge("L", warp.blendLeft)
                    blendBadge("R", warp.blendRight)
                    blendBadge("T", warp.blendTop)
                    blendBadge("B", warp.blendBottom)

                    Spacer()

                    Button(action: {
                        let avg = (warp.blendLeft + warp.blendRight) * 0.5
                        let target = avg > 0.005 ? avg : 0.15
                        withAnimation(.spring(response: 0.24, dampingFraction: 0.84)) {
                            warp.blendLeft = target
                            warp.blendRight = target
                        }
                        commitWarpImmediately(warp)
                    }) {
                        HStack(spacing: 4) {
                            Image(systemName: "arrow.left.and.right")
                                .font(.system(size: 10, weight: .semibold))
                            Text("Match L/R")
                                .font(.system(size: 10.5, weight: .semibold))
                        }
                        .foregroundColor(palette.textPrimary.swiftUIColor)
                        .padding(.horizontal, 8)
                        .padding(.vertical, 4)
                        .background(palette.surfaceCanvas.swiftUIColor)
                        .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                        .overlay(
                            RoundedRectangle(cornerRadius: 6, style: .continuous)
                                .stroke(palette.borderSubtle.swiftUIColor, lineWidth: 1)
                        )
                    }
                    .buttonStyle(.plain)
                    .help("Mirror Left & Right projector edge blend widths symmetrically")

                    Toggle("Cinema Mask", isOn: Binding(
                        get: { store.isMaskEnabled },
                        set: { store.setMaskEnabled($0) }
                    ))
                    .toggleStyle(.switch)
                    .controlSize(.small)
                    .font(.system(size: 11, weight: .medium))
                }

                HStack(spacing: 18) {
                    HStack(spacing: 8) {
                        Text("Gamma")
                            .font(.system(size: 11, weight: .medium))
                            .foregroundColor(palette.textSecondary.swiftUIColor)
                        Slider(
                            value: Binding(
                                get: { warp.blendGamma },
                                set: { v in
                                    warp.blendGamma = v
                                    commitWarpThrottled(warp)
                                }
                            ),
                            in: 0.5...4.0,
                            onEditingChanged: { editing in
                                if !editing { commitWarpImmediately(warp) }
                            }
                        )
                        Text(String(format: "%.2f", warp.blendGamma))
                            .font(.system(size: 10.5, weight: .semibold, design: .monospaced))
                            .monospacedDigit()
                            .frame(width: 34, alignment: .trailing)
                    }

                    HStack(spacing: 8) {
                        Text("Black Lift")
                            .font(.system(size: 11, weight: .medium))
                            .foregroundColor(palette.textSecondary.swiftUIColor)
                        Slider(
                            value: Binding(
                                get: { warp.blackLevelLift },
                                set: { v in
                                    warp.blackLevelLift = v
                                    commitWarpThrottled(warp)
                                }
                            ),
                            in: 0.0...0.25,
                            onEditingChanged: { editing in
                                if !editing { commitWarpImmediately(warp) }
                            }
                        )
                        Text("\(Int((warp.blackLevelLift * 100).rounded()))%")
                            .font(.system(size: 10.5, weight: .semibold, design: .monospaced))
                            .monospacedDigit()
                            .frame(width: 34, alignment: .trailing)
                    }
                }
            }

        case .crop:
            VStack(alignment: .leading, spacing: 9) {
                HStack(spacing: 6) {
                    ForEach(LedCropPreset.allCases) { preset in
                        let isMatch = matchesCropPreset(preset)
                        Button(preset.rawValue) {
                            withAnimation(.spring(response: 0.28, dampingFraction: 0.84)) {
                                warp = preset.applying(to: warp)
                            }
                            commitWarpImmediately(warp)
                        }
                        .buttonStyle(.plain)
                        .font(.system(size: 10.5, weight: isMatch ? .semibold : .medium))
                        .foregroundColor(isMatch ? palette.onProminentText : palette.textSecondary.swiftUIColor)
                        .padding(.horizontal, 8)
                        .padding(.vertical, 4)
                        .background(isMatch ? palette.accentPrimary.swiftUIColor : palette.surfaceCanvas.swiftUIColor)
                        .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                        .overlay(
                            RoundedRectangle(cornerRadius: 6, style: .continuous)
                                .stroke(isMatch ? palette.accentPrimary.swiftUIColor : palette.borderSubtle.swiftUIColor, lineWidth: 1)
                        )
                    }

                    Spacer()

                    let pxX = Int((warp.ledCropX * 1920).rounded())
                    let pxY = Int((warp.ledCropY * 1080).rounded())
                    let pxW = Int((warp.ledCropW * 1920).rounded())
                    let pxH = Int((warp.ledCropH * 1080).rounded())
                    Text("X \(pxX)  Y \(pxY)  W \(pxW)  H \(pxH) px")
                        .font(.system(size: 10.5, weight: .medium, design: .monospaced))
                        .monospacedDigit()
                        .foregroundColor(palette.textSecondary.swiftUIColor)
                }
            }
        }
    }

    private func cornerReadout(_ label: String, _ pt: CGPoint) -> some View {
        HStack(spacing: 3) {
            Text(label)
                .font(.system(size: 9.5, weight: .bold, design: .monospaced))
                .foregroundColor(palette.textMuted.swiftUIColor)
            Text("\(Int((pt.x * 100).rounded())),\(Int((pt.y * 100).rounded()))")
                .font(.system(size: 10, weight: .medium, design: .monospaced))
                .monospacedDigit()
                .foregroundColor(palette.textSecondary.swiftUIColor)
        }
        .padding(.horizontal, 6)
        .padding(.vertical, 3)
        .background(palette.surfaceCanvas.swiftUIColor)
        .clipShape(RoundedRectangle(cornerRadius: 5, style: .continuous))
    }

    private func blendBadge(_ label: String, _ value: Double) -> some View {
        HStack(spacing: 4) {
            Text(label)
                .font(.system(size: 9.5, weight: .bold, design: .monospaced))
                .foregroundColor(value > 0.004 ? BrandTokens.BrandAccents.prismCoral.swiftUIColor : palette.textMuted.swiftUIColor)
            Text("\(Int((value * 100).rounded()))%")
                .font(.system(size: 10.5, weight: .semibold, design: .monospaced))
                .monospacedDigit()
                .foregroundColor(palette.textPrimary.swiftUIColor)
        }
        .padding(.horizontal, 7)
        .padding(.vertical, 3)
        .background(palette.surfaceCanvas.swiftUIColor)
        .clipShape(RoundedRectangle(cornerRadius: 5, style: .continuous))
    }

    private func matchesGeometryPreset(_ preset: GeometryPreset) -> Bool {
        let p = preset.applying(to: warp)
        let eps = 0.004
        return abs(warp.tlX - p.tlX) < eps && abs(warp.tlY - p.tlY) < eps
            && abs(warp.trX - p.trX) < eps && abs(warp.trY - p.trY) < eps
            && abs(warp.brX - p.brX) < eps && abs(warp.brY - p.brY) < eps
            && abs(warp.blX - p.blX) < eps && abs(warp.blY - p.blY) < eps
    }

    private func matchesCropPreset(_ preset: LedCropPreset) -> Bool {
        let p = preset.applying(to: warp)
        let eps = 0.004
        return abs(warp.ledCropX - p.ledCropX) < eps && abs(warp.ledCropY - p.ledCropY) < eps
            && abs(warp.ledCropW - p.ledCropW) < eps && abs(warp.ledCropH - p.ledCropH) < eps
    }

    // MARK: Engine Sync (Zero-Lag Coalesced GPU Updates)

    private func loadWarpForSelectedScreen() {
        let sid = selectedScreenId.isEmpty ? store.activePreviewScreenId : selectedScreenId
        warp = store.loadScreenWarp(for: sid)
    }

    private func commitWarpThrottled(_ candidate: ScreenWarpModel) {
        let now = CACurrentMediaTime()
        if now - lastGpuCommitAt >= 0.04 {
            lastGpuCommitAt = now
            let sid = selectedScreenId.isEmpty ? store.activePreviewScreenId : selectedScreenId
            store.applyScreenWarp(candidate, for: sid)
        }
    }

    private func commitWarpImmediately(_ candidate: ScreenWarpModel) {
        lastGpuCommitAt = CACurrentMediaTime()
        let sid = selectedScreenId.isEmpty ? store.activePreviewScreenId : selectedScreenId
        store.applyScreenWarp(candidate, for: sid)
    }
}

// MARK: - 5. Shared Optical Backdrop & Quad Hit Shape

private struct OpticalStageBackdrop: View {
    let palette: PrezentSurfacePalette

    var body: some View {
        ZStack {
            palette.surfaceCanvas.swiftUIColor
            Canvas { ctx, size in
                let step: CGFloat = 18
                let dotColor = palette.borderStrong.swiftUIColor.opacity(palette.mode == .light ? 0.45 : 0.34)
                var y: CGFloat = 10
                while y < size.height {
                    var x: CGFloat = 10
                    while x < size.width {
                        ctx.fill(Path(ellipseIn: CGRect(x: x - 0.85, y: y - 0.85, width: 1.7, height: 1.7)), with: .color(dotColor))
                        x += step
                    }
                    y += step
                }
            }
        }
        .allowsHitTesting(false)
    }
}

private struct QuadHitShape: Shape {
    let pTL: CGPoint
    let pTR: CGPoint
    let pBR: CGPoint
    let pBL: CGPoint

    func path(in rect: CGRect) -> Path {
        var path = Path()
        path.move(to: pTL)
        path.addLine(to: pTR)
        path.addLine(to: pBR)
        path.addLine(to: pBL)
        path.closeSubpath()
        return path
    }
}
