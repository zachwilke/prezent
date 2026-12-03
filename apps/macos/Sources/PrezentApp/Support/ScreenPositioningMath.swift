import CoreGraphics
import CPrezentCore
import Foundation

// MARK: - 1. Output Geometry / Warp / Blend / LED Crop Model

/// Pure Swift representation of `PrezentScreenWarpConfig` (matching `compositor.metal` and `edge_blend.cpp` 1:1).
public struct ScreenWarpModel: Equatable, Sendable {
    // 4-corner keystone pins in normalized output coordinates: (0,0) = top-left, (1,1) = bottom-right.
    public var tlX: Double
    public var tlY: Double
    public var trX: Double
    public var trY: Double
    public var brX: Double
    public var brY: Double
    public var blX: Double
    public var blY: Double

    // 4-edge perceptual cosine-gamma feathering widths in [0, 0.5] (engine clamps [0, 1]).
    public var blendLeft: Double
    public var blendRight: Double
    public var blendTop: Double
    public var blendBottom: Double
    public var blendGamma: Double
    public var blackLevelLift: Double

    // LED wall sub-region UV crop inside the [0, 1] x [0, 1] composition canvas.
    public var ledCropX: Double
    public var ledCropY: Double
    public var ledCropW: Double
    public var ledCropH: Double

    public static let identity = ScreenWarpModel(
        tlX: 0.0, tlY: 0.0,
        trX: 1.0, trY: 0.0,
        brX: 1.0, brY: 1.0,
        blX: 0.0, blY: 1.0,
        blendLeft: 0.0, blendRight: 0.0, blendTop: 0.0, blendBottom: 0.0,
        blendGamma: 2.2, blackLevelLift: 0.0,
        ledCropX: 0.0, ledCropY: 0.0, ledCropW: 1.0, ledCropH: 1.0
    )

    public init(
        tlX: Double = 0.0, tlY: Double = 0.0,
        trX: Double = 1.0, trY: Double = 0.0,
        brX: Double = 1.0, brY: Double = 1.0,
        blX: Double = 0.0, blY: Double = 1.0,
        blendLeft: Double = 0.0, blendRight: Double = 0.0,
        blendTop: Double = 0.0, blendBottom: Double = 0.0,
        blendGamma: Double = 2.2, blackLevelLift: Double = 0.0,
        ledCropX: Double = 0.0, ledCropY: Double = 0.0,
        ledCropW: Double = 1.0, ledCropH: Double = 1.0
    ) {
        self.tlX = tlX
        self.tlY = tlY
        self.trX = trX
        self.trY = trY
        self.brX = brX
        self.brY = brY
        self.blX = blX
        self.blY = blY
        self.blendLeft = blendLeft
        self.blendRight = blendRight
        self.blendTop = blendTop
        self.blendBottom = blendBottom
        self.blendGamma = blendGamma
        self.blackLevelLift = blackLevelLift
        self.ledCropX = ledCropX
        self.ledCropY = ledCropY
        self.ledCropW = ledCropW
        self.ledCropH = ledCropH
    }

    public init(cConfig: PrezentScreenWarpConfig) {
        let sanitized = ScreenWarpModel(
            tlX: Double(cConfig.tl_x), tlY: Double(cConfig.tl_y),
            trX: Double(cConfig.tr_x), trY: Double(cConfig.tr_y),
            brX: Double(cConfig.br_x), brY: Double(cConfig.br_y),
            blX: Double(cConfig.bl_x), blY: Double(cConfig.bl_y),
            blendLeft: Double(cConfig.blend_left),
            blendRight: Double(cConfig.blend_right),
            blendTop: Double(cConfig.blend_top),
            blendBottom: Double(cConfig.blend_bottom),
            blendGamma: Double(cConfig.blend_gamma),
            blackLevelLift: Double(cConfig.black_level_lift),
            ledCropX: Double(cConfig.led_crop_x),
            ledCropY: Double(cConfig.led_crop_y),
            ledCropW: Double(cConfig.led_crop_w),
            ledCropH: Double(cConfig.led_crop_h)
        ).sanitized()
        self = sanitized
    }

    public func toCConfig(screenId: String) -> PrezentScreenWarpConfig {
        let s = sanitized()
        var cfg = PrezentScreenWarpConfig()
        withUnsafeMutableBytes(of: &cfg.screen_id) { raw in
            let bytes = Array(screenId.utf8.prefix(63))
            for (i, b) in bytes.enumerated() { raw[i] = b }
        }
        cfg.tl_x = Float(s.tlX)
        cfg.tl_y = Float(s.tlY)
        cfg.tr_x = Float(s.trX)
        cfg.tr_y = Float(s.trY)
        cfg.br_x = Float(s.brX)
        cfg.br_y = Float(s.brY)
        cfg.bl_x = Float(s.blX)
        cfg.bl_y = Float(s.blY)
        cfg.blend_left = Float(s.blendLeft)
        cfg.blend_right = Float(s.blendRight)
        cfg.blend_top = Float(s.blendTop)
        cfg.blend_bottom = Float(s.blendBottom)
        cfg.blend_gamma = Float(s.blendGamma)
        cfg.black_level_lift = Float(s.blackLevelLift)
        cfg.led_crop_x = Float(s.ledCropX)
        cfg.led_crop_y = Float(s.ledCropY)
        cfg.led_crop_w = Float(s.ledCropW)
        cfg.led_crop_h = Float(s.ledCropH)
        return cfg
    }

    public func sanitized() -> ScreenWarpModel {
        func clampCoord(_ v: Double, fallback: Double) -> Double {
            guard v.isFinite else { return fallback }
            return min(max(v, -0.5), 1.5)
        }
        func clampUnit(_ v: Double, fallback: Double) -> Double {
            guard v.isFinite else { return fallback }
            return min(max(v, 0.0), 1.0)
        }
        let cropW = ledCropW.isFinite ? min(max(ledCropW, 0.05), 1.0) : 1.0
        let cropH = ledCropH.isFinite ? min(max(ledCropH, 0.05), 1.0) : 1.0
        let cropX = min(clampUnit(ledCropX, fallback: 0.0), 1.0 - cropW)
        let cropY = min(clampUnit(ledCropY, fallback: 0.0), 1.0 - cropH)
        let gamma = blendGamma.isFinite ? min(max(blendGamma, 0.5), 4.0) : 2.2
        return ScreenWarpModel(
            tlX: clampCoord(tlX, fallback: 0.0),
            tlY: clampCoord(tlY, fallback: 0.0),
            trX: clampCoord(trX, fallback: 1.0),
            trY: clampCoord(trY, fallback: 0.0),
            brX: clampCoord(brX, fallback: 1.0),
            brY: clampCoord(brY, fallback: 1.0),
            blX: clampCoord(blX, fallback: 0.0),
            blY: clampCoord(blY, fallback: 1.0),
            blendLeft: min(clampUnit(blendLeft, fallback: 0.0), 0.5),
            blendRight: min(clampUnit(blendRight, fallback: 0.0), 0.5),
            blendTop: min(clampUnit(blendTop, fallback: 0.0), 0.5),
            blendBottom: min(clampUnit(blendBottom, fallback: 0.0), 0.5),
            blendGamma: gamma,
            blackLevelLift: min(clampUnit(blackLevelLift, fallback: 0.0), 0.35),
            ledCropX: cropX,
            ledCropY: cropY,
            ledCropW: cropW,
            ledCropH: cropH
        )
    }

    public var tl: CGPoint { CGPoint(x: tlX, y: tlY) }
    public var tr: CGPoint { CGPoint(x: trX, y: trY) }
    public var br: CGPoint { CGPoint(x: brX, y: brY) }
    public var bl: CGPoint { CGPoint(x: blX, y: blY) }

    public var centroid: CGPoint {
        CGPoint(
            x: (tlX + trX + brX + blX) * 0.25,
            y: (tlY + trY + brY + blY) * 0.25
        )
    }

    /// Average span (width, height) of the warped quad in normalized coordinates.
    public var averageScale: Double {
        let topW = hypot(trX - tlX, trY - tlY)
        let botW = hypot(brX - blX, brY - blY)
        let leftH = hypot(blX - tlX, blY - tlY)
        let rightH = hypot(brX - trX, brY - trY)
        return (topW + botW + leftH + rightH) * 0.25
    }

    public var isKeystoneModified: Bool {
        let eps = 0.0005
        return abs(tlX - 0.0) > eps || abs(tlY - 0.0) > eps
            || abs(trX - 1.0) > eps || abs(trY - 0.0) > eps
            || abs(brX - 1.0) > eps || abs(brY - 1.0) > eps
            || abs(blX - 0.0) > eps || abs(blY - 1.0) > eps
    }

    public var isBlendModified: Bool {
        let eps = 0.0005
        return blendLeft > eps || blendRight > eps || blendTop > eps || blendBottom > eps
            || abs(blendGamma - 2.2) > 0.01 || blackLevelLift > eps
    }

    public var isCropModified: Bool {
        let eps = 0.0005
        return abs(ledCropX) > eps || abs(ledCropY) > eps
            || abs(ledCropW - 1.0) > eps || abs(ledCropH - 1.0) > eps
    }

    public var isIdentity: Bool {
        !isKeystoneModified && !isBlendModified && !isCropModified
    }

    /// Evaluates the exact bilinear warp matching `prezent_fullscreen_vs` in `compositor.metal`.
    public func bilinearPoint(u: Double, v: Double) -> CGPoint {
        let topX = tlX + (trX - tlX) * u
        let topY = tlY + (trY - tlY) * u
        let botX = blX + (brX - blX) * u
        let botY = blY + (brY - blY) * u
        return CGPoint(
            x: topX + (botX - topX) * v,
            y: topY + (botY - topY) * v
        )
    }

    /// Exact cosine-gamma edge blend ramp matching `edge_ramp` in `compositor.metal`.
    public static func edgeBlendAlpha(distance: Double, width: Double, gamma: Double) -> Double {
        if width <= 0.0001 || distance >= width { return 1.0 }
        let t = min(max(distance / width, 0.0), 1.0)
        let s = 0.5 - 0.5 * cos(t * .pi)
        let g = min(max(gamma, 0.5), 4.0)
        return pow(max(0.0, s), 1.0 / g)
    }

    public func cornerPoint(_ corner: WarpCorner) -> CGPoint {
        switch corner {
        case .topLeft:     return tl
        case .topRight:    return tr
        case .bottomRight: return br
        case .bottomLeft:  return bl
        }
    }

    public mutating func setCorner(_ corner: WarpCorner, to point: CGPoint) {
        let x = min(max(Double(point.x), -0.35), 1.35)
        let y = min(max(Double(point.y), -0.35), 1.35)
        switch corner {
        case .topLeft:     tlX = x; tlY = y
        case .topRight:    trX = x; trY = y
        case .bottomRight: brX = x; brY = y
        case .bottomLeft:  blX = x; blY = y
        }
    }

    public func edgeMidpoint(_ edge: WarpEdge) -> CGPoint {
        switch edge {
        case .top:    return bilinearPoint(u: 0.5, v: 0.0)
        case .right:  return bilinearPoint(u: 1.0, v: 0.5)
        case .bottom: return bilinearPoint(u: 0.5, v: 1.0)
        case .left:   return bilinearPoint(u: 0.0, v: 0.5)
        }
    }

    public func resettingGeometry() -> ScreenWarpModel {
        var copy = self
        copy.tlX = 0; copy.tlY = 0
        copy.trX = 1; copy.trY = 0
        copy.brX = 1; copy.brY = 1
        copy.blX = 0; copy.blY = 1
        return copy
    }

    public func resettingBlend() -> ScreenWarpModel {
        var copy = self
        copy.blendLeft = 0; copy.blendRight = 0
        copy.blendTop = 0; copy.blendBottom = 0
        copy.blendGamma = 2.2
        copy.blackLevelLift = 0
        return copy
    }

    public func resettingCrop() -> ScreenWarpModel {
        var copy = self
        copy.ledCropX = 0; copy.ledCropY = 0
        copy.ledCropW = 1; copy.ledCropH = 1
        return copy
    }
}

// MARK: - 2. Handles, Presets & Magnetic Snapping for Output Geometry

public enum WarpCorner: String, CaseIterable, Identifiable, Sendable {
    case topLeft = "TL"
    case topRight = "TR"
    case bottomRight = "BR"
    case bottomLeft = "BL"

    public var id: String { rawValue }

    public var homePoint: CGPoint {
        switch self {
        case .topLeft:     return CGPoint(x: 0.0, y: 0.0)
        case .topRight:    return CGPoint(x: 1.0, y: 0.0)
        case .bottomRight: return CGPoint(x: 1.0, y: 1.0)
        case .bottomLeft:  return CGPoint(x: 0.0, y: 1.0)
        }
    }

    public var horizontalPeer: WarpCorner {
        switch self {
        case .topLeft:     return .topRight
        case .topRight:    return .topLeft
        case .bottomRight: return .bottomLeft
        case .bottomLeft:  return .bottomRight
        }
    }

    public var verticalPeer: WarpCorner {
        switch self {
        case .topLeft:     return .bottomLeft
        case .topRight:    return .bottomRight
        case .bottomRight: return .topRight
        case .bottomLeft:  return .topLeft
        }
    }
}

public enum WarpEdge: String, CaseIterable, Identifiable, Sendable {
    case top = "Top"
    case right = "Right"
    case bottom = "Bottom"
    case left = "Left"

    public var id: String { rawValue }
}

public struct CanvasSnapGuide: Identifiable, Equatable, Sendable {
    public enum Axis: Sendable { case vertical, horizontal }
    public let id: String
    public let axis: Axis
    public let position: Double   // normalized [0, 1] (can slightly exceed for overscan)
    public let isAccent: Bool

    public init(axis: Axis, position: Double, isAccent: Bool = true) {
        self.id = "\(axis)-\(Int((position * 1000).rounded()))"
        self.axis = axis
        self.position = position
        self.isAccent = isAccent
    }
}

public enum GeometryPreset: String, CaseIterable, Identifiable, Sendable {
    case fullFrame = "Fill 100%"
    case tvSafe95 = "95% Safe"
    case centered80 = "80% Center"
    case upperStage = "Upper Stage"
    case lowerThird = "Lower Third"

    public var id: String { rawValue }

    public func applying(to current: ScreenWarpModel) -> ScreenWarpModel {
        var next = current
        switch self {
        case .fullFrame:
            next.tlX = 0.0; next.tlY = 0.0
            next.trX = 1.0; next.trY = 0.0
            next.brX = 1.0; next.brY = 1.0
            next.blX = 0.0; next.blY = 1.0
        case .tvSafe95:
            next.tlX = 0.025; next.tlY = 0.025
            next.trX = 0.975; next.trY = 0.025
            next.brX = 0.975; next.brY = 0.975
            next.blX = 0.025; next.blY = 0.975
        case .centered80:
            next.tlX = 0.10; next.tlY = 0.10
            next.trX = 0.90; next.trY = 0.10
            next.brX = 0.90; next.brY = 0.90
            next.blX = 0.10; next.blY = 0.90
        case .upperStage:
            next.tlX = 0.0; next.tlY = 0.0
            next.trX = 1.0; next.trY = 0.0
            next.brX = 1.0; next.brY = 0.66
            next.blX = 0.0; next.blY = 0.66
        case .lowerThird:
            next.tlX = 0.0; next.tlY = 0.65
            next.trX = 1.0; next.trY = 0.65
            next.brX = 1.0; next.brY = 1.0
            next.blX = 0.0; next.blY = 1.0
        }
        return next
    }
}

public enum LedCropPreset: String, CaseIterable, Identifiable, Sendable {
    case full16x9 = "Full 16:9"
    case leftHalf = "Left Half"
    case rightHalf = "Right Half"
    case banner32x9 = "32:9 Banner"
    case upperStrip = "Upper Strip"

    public var id: String { rawValue }

    public func applying(to current: ScreenWarpModel) -> ScreenWarpModel {
        var next = current
        switch self {
        case .full16x9:
            next.ledCropX = 0.0; next.ledCropY = 0.0; next.ledCropW = 1.0; next.ledCropH = 1.0
        case .leftHalf:
            next.ledCropX = 0.0; next.ledCropY = 0.0; next.ledCropW = 0.5; next.ledCropH = 1.0
        case .rightHalf:
            next.ledCropX = 0.5; next.ledCropY = 0.0; next.ledCropW = 0.5; next.ledCropH = 1.0
        case .banner32x9:
            next.ledCropX = 0.0; next.ledCropY = 0.25; next.ledCropW = 1.0; next.ledCropH = 0.5
        case .upperStrip:
            next.ledCropX = 0.0; next.ledCropY = 0.0; next.ledCropW = 1.0; next.ledCropH = 0.3333
        }
        return next
    }
}

public enum ScreenGeometryMath {
    /// Moves a single corner pin with magnetic snapping to frame borders, safe margins, and peer corners.
    public static func moveCorner(
        _ corner: WarpCorner,
        in start: ScreenWarpModel,
        to proposed: CGPoint,
        snapEnabled: Bool = true,
        threshold: Double = 0.018
    ) -> (warp: ScreenWarpModel, guides: [CanvasSnapGuide]) {
        var x = min(max(Double(proposed.x), -0.35), 1.35)
        var y = min(max(Double(proposed.y), -0.35), 1.35)
        var guides: [CanvasSnapGuide] = []

        if snapEnabled {
            let vPeer = start.cornerPoint(corner.verticalPeer)
            let hPeer = start.cornerPoint(corner.horizontalPeer)
            let xTargets: [Double] = [0.0, 0.025, 0.05, 0.5, 0.95, 0.975, 1.0, Double(vPeer.x)]
            let yTargets: [Double] = [0.0, 0.025, 0.05, 0.5, 0.95, 0.975, 1.0, Double(hPeer.y)]

            if let bestX = nearestTarget(to: x, in: xTargets, threshold: threshold) {
                x = bestX
                guides.append(CanvasSnapGuide(axis: .vertical, position: bestX))
            }
            if let bestY = nearestTarget(to: y, in: yTargets, threshold: threshold) {
                y = bestY
                guides.append(CanvasSnapGuide(axis: .horizontal, position: bestY))
            }
        }

        var next = start
        next.setCorner(corner, to: CGPoint(x: x, y: y))
        return (next, guides)
    }

    /// Translates all 4 corners together with magnetic snapping of centroid and bounding box to frame center/edges.
    public static func panQuad(
        from start: ScreenWarpModel,
        delta: CGSize,
        snapEnabled: Bool = true,
        threshold: Double = 0.018
    ) -> (warp: ScreenWarpModel, guides: [CanvasSnapGuide]) {
        var dx = Double(delta.width)
        var dy = Double(delta.height)
        var guides: [CanvasSnapGuide] = []

        if snapEnabled {
            let c = start.centroid
            let minX = min(start.tlX, start.trX, start.brX, start.blX)
            let maxX = max(start.tlX, start.trX, start.brX, start.blX)
            let minY = min(start.tlY, start.trY, start.brY, start.blY)
            let maxY = max(start.tlY, start.trY, start.brY, start.blY)

            // Snap X: center -> 0.5, left -> 0.0, right -> 1.0
            let xCandidates: [(offset: Double, guide: Double)] = [
                (0.5 - Double(c.x), 0.5),
                (0.0 - minX, 0.0),
                (1.0 - maxX, 1.0)
            ]
            if let best = xCandidates.min(by: { abs(dx - $0.offset) < abs(dx - $1.offset) }),
               abs(dx - best.offset) <= threshold {
                dx = best.offset
                guides.append(CanvasSnapGuide(axis: .vertical, position: best.guide))
            }

            // Snap Y: center -> 0.5, top -> 0.0, bottom -> 1.0
            let yCandidates: [(offset: Double, guide: Double)] = [
                (0.5 - Double(c.y), 0.5),
                (0.0 - minY, 0.0),
                (1.0 - maxY, 1.0)
            ]
            if let best = yCandidates.min(by: { abs(dy - $0.offset) < abs(dy - $1.offset) }),
               abs(dy - best.offset) <= threshold {
                dy = best.offset
                guides.append(CanvasSnapGuide(axis: .horizontal, position: best.guide))
            }
        }

        // Clamp translation so quad stays within editable bounds.
        let minAllowedX = -0.35 - min(start.tlX, start.trX, start.brX, start.blX)
        let maxAllowedX = 1.35 - max(start.tlX, start.trX, start.brX, start.blX)
        let minAllowedY = -0.35 - min(start.tlY, start.trY, start.brY, start.blY)
        let maxAllowedY = 1.35 - max(start.tlY, start.trY, start.brY, start.blY)
        if minAllowedX <= maxAllowedX { dx = min(max(dx, minAllowedX), maxAllowedX) }
        if minAllowedY <= maxAllowedY { dy = min(max(dy, minAllowedY), maxAllowedY) }

        var next = start
        next.tlX += dx; next.tlY += dy
        next.trX += dx; next.trY += dy
        next.brX += dx; next.brY += dy
        next.blX += dx; next.blY += dy
        return (next, guides)
    }

    /// Moves an entire edge (2 corners together along the edge's normal axis) with magnetic snapping.
    public static func moveEdge(
        _ edge: WarpEdge,
        from start: ScreenWarpModel,
        delta: CGSize,
        snapEnabled: Bool = true,
        threshold: Double = 0.018
    ) -> (warp: ScreenWarpModel, guides: [CanvasSnapGuide]) {
        var next = start
        var guides: [CanvasSnapGuide] = []
        let targets: [Double] = [0.0, 0.025, 0.05, 0.1, 0.5, 0.9, 0.95, 0.975, 1.0]

        switch edge {
        case .top:
            var dy = Double(delta.height)
            let midY = (start.tlY + start.trY) * 0.5 + dy
            if snapEnabled, let s = nearestTarget(to: midY, in: targets, threshold: threshold) {
                dy = s - (start.tlY + start.trY) * 0.5
                guides.append(CanvasSnapGuide(axis: .horizontal, position: s))
            }
            next.tlY = min(max(start.tlY + dy, -0.35), 1.35)
            next.trY = min(max(start.trY + dy, -0.35), 1.35)
        case .bottom:
            var dy = Double(delta.height)
            let midY = (start.blY + start.brY) * 0.5 + dy
            if snapEnabled, let s = nearestTarget(to: midY, in: targets, threshold: threshold) {
                dy = s - (start.blY + start.brY) * 0.5
                guides.append(CanvasSnapGuide(axis: .horizontal, position: s))
            }
            next.blY = min(max(start.blY + dy, -0.35), 1.35)
            next.brY = min(max(start.brY + dy, -0.35), 1.35)
        case .left:
            var dx = Double(delta.width)
            let midX = (start.tlX + start.blX) * 0.5 + dx
            if snapEnabled, let s = nearestTarget(to: midX, in: targets, threshold: threshold) {
                dx = s - (start.tlX + start.blX) * 0.5
                guides.append(CanvasSnapGuide(axis: .vertical, position: s))
            }
            next.tlX = min(max(start.tlX + dx, -0.35), 1.35)
            next.blX = min(max(start.blX + dx, -0.35), 1.35)
        case .right:
            var dx = Double(delta.width)
            let midX = (start.trX + start.brX) * 0.5 + dx
            if snapEnabled, let s = nearestTarget(to: midX, in: targets, threshold: threshold) {
                dx = s - (start.trX + start.brX) * 0.5
                guides.append(CanvasSnapGuide(axis: .vertical, position: s))
            }
            next.trX = min(max(start.trX + dx, -0.35), 1.35)
            next.brX = min(max(start.brX + dx, -0.35), 1.35)
        }
        return (next, guides)
    }

    /// Scales the warped quad uniformly around its current centroid to achieve `targetScale`.
    public static func scaled(_ warp: ScreenWarpModel, to targetScale: Double) -> ScreenWarpModel {
        let clampedTarget = min(max(targetScale, 0.30), 1.30)
        let current = max(warp.averageScale, 0.05)
        let ratio = clampedTarget / current
        let c = warp.centroid
        var next = warp
        next.tlX = Double(c.x) + (warp.tlX - Double(c.x)) * ratio
        next.tlY = Double(c.y) + (warp.tlY - Double(c.y)) * ratio
        next.trX = Double(c.x) + (warp.trX - Double(c.x)) * ratio
        next.trY = Double(c.y) + (warp.trY - Double(c.y)) * ratio
        next.brX = Double(c.x) + (warp.brX - Double(c.x)) * ratio
        next.brY = Double(c.y) + (warp.brY - Double(c.y)) * ratio
        next.blX = Double(c.x) + (warp.blX - Double(c.x)) * ratio
        next.blY = Double(c.y) + (warp.blY - Double(c.y)) * ratio
        return next.sanitized()
    }

    /// Centers the quad's centroid at `(0.5, 0.5)` while preserving any keystone shape.
    public static func centered(_ warp: ScreenWarpModel) -> ScreenWarpModel {
        let c = warp.centroid
        let dx = 0.5 - Double(c.x)
        let dy = 0.5 - Double(c.y)
        var next = warp
        next.tlX += dx; next.tlY += dy
        next.trX += dx; next.trY += dy
        next.brX += dx; next.brY += dy
        next.blX += dx; next.blY += dy
        return next.sanitized()
    }

    /// Snaps a blend feather depth to clean broadcast stops (`0%, 5%, 10%, 15%, 20%, 25%, 30%`).
    public static func snapBlendWidth(_ value: Double, snapEnabled: Bool = true, threshold: Double = 0.012) -> Double {
        let clamped = min(max(value, 0.0), 0.5)
        guard snapEnabled else { return clamped }
        let stops: [Double] = [0.0, 0.05, 0.10, 0.15, 0.20, 0.25, 0.30, 0.35, 0.40, 0.50]
        return nearestTarget(to: clamped, in: stops, threshold: threshold) ?? clamped
    }

    /// Moves or resizes the LED crop rectangle inside `[0, 1] x [0, 1]` with snapping to halves/thirds/quarters.
    public static func adjustLedCrop(
        from start: ScreenWarpModel,
        edge: WarpEdge? = nil,
        corner: WarpCorner? = nil,
        delta: CGSize,
        snapEnabled: Bool = true,
        threshold: Double = 0.018
    ) -> (warp: ScreenWarpModel, guides: [CanvasSnapGuide]) {
        let minSize = 0.10
        let stops: [Double] = [0.0, 0.25, 1.0 / 3.0, 0.5, 2.0 / 3.0, 0.75, 1.0]
        var left = start.ledCropX
        var top = start.ledCropY
        var right = start.ledCropX + start.ledCropW
        var bottom = start.ledCropY + start.ledCropH
        var guides: [CanvasSnapGuide] = []

        func snapAxis(_ v: Double, axis: CanvasSnapGuide.Axis) -> Double {
            guard snapEnabled, let s = nearestTarget(to: v, in: stops, threshold: threshold) else { return v }
            guides.append(CanvasSnapGuide(axis: axis, position: s))
            return s
        }

        if let corner {
            switch corner {
            case .topLeft:
                left = min(max(snapAxis(left + Double(delta.width), axis: .vertical), 0.0), right - minSize)
                top = min(max(snapAxis(top + Double(delta.height), axis: .horizontal), 0.0), bottom - minSize)
            case .topRight:
                right = max(min(snapAxis(right + Double(delta.width), axis: .vertical), 1.0), left + minSize)
                top = min(max(snapAxis(top + Double(delta.height), axis: .horizontal), 0.0), bottom - minSize)
            case .bottomRight:
                right = max(min(snapAxis(right + Double(delta.width), axis: .vertical), 1.0), left + minSize)
                bottom = max(min(snapAxis(bottom + Double(delta.height), axis: .horizontal), 1.0), top + minSize)
            case .bottomLeft:
                left = min(max(snapAxis(left + Double(delta.width), axis: .vertical), 0.0), right - minSize)
                bottom = max(min(snapAxis(bottom + Double(delta.height), axis: .horizontal), 1.0), top + minSize)
            }
        } else if let edge {
            switch edge {
            case .left:
                left = min(max(snapAxis(left + Double(delta.width), axis: .vertical), 0.0), right - minSize)
            case .right:
                right = max(min(snapAxis(right + Double(delta.width), axis: .vertical), 1.0), left + minSize)
            case .top:
                top = min(max(snapAxis(top + Double(delta.height), axis: .horizontal), 0.0), bottom - minSize)
            case .bottom:
                bottom = max(min(snapAxis(bottom + Double(delta.height), axis: .horizontal), 1.0), top + minSize)
            }
        } else {
            // Pan entire LED slice while preserving width & height.
            let w = start.ledCropW
            let h = start.ledCropH
            var nx = min(max(left + Double(delta.width), 0.0), 1.0 - w)
            var ny = min(max(top + Double(delta.height), 0.0), 1.0 - h)

            if snapEnabled {
                let cx = nx + w * 0.5
                if abs(cx - 0.5) <= threshold {
                    nx = 0.5 - w * 0.5
                    guides.append(CanvasSnapGuide(axis: .vertical, position: 0.5))
                } else if let s = nearestTarget(to: nx, in: stops, threshold: threshold), s <= 1.0 - w {
                    nx = s
                    guides.append(CanvasSnapGuide(axis: .vertical, position: s))
                } else if let s = nearestTarget(to: nx + w, in: stops, threshold: threshold), s - w >= 0.0 {
                    nx = s - w
                    guides.append(CanvasSnapGuide(axis: .vertical, position: s))
                }

                let cy = ny + h * 0.5
                if abs(cy - 0.5) <= threshold {
                    ny = 0.5 - h * 0.5
                    guides.append(CanvasSnapGuide(axis: .horizontal, position: 0.5))
                } else if let s = nearestTarget(to: ny, in: stops, threshold: threshold), s <= 1.0 - h {
                    ny = s
                    guides.append(CanvasSnapGuide(axis: .horizontal, position: s))
                } else if let s = nearestTarget(to: ny + h, in: stops, threshold: threshold), s - h >= 0.0 {
                    ny = s - h
                    guides.append(CanvasSnapGuide(axis: .horizontal, position: s))
                }
            }
            left = nx; right = nx + w
            top = ny; bottom = ny + h
        }

        var next = start
        next.ledCropX = left
        next.ledCropY = top
        next.ledCropW = max(minSize, right - left)
        next.ledCropH = max(minSize, bottom - top)
        return (next.sanitized(), guides)
    }

    private static func nearestTarget(to value: Double, in targets: [Double], threshold: Double) -> Double? {
        var best: Double?
        var bestDist = threshold
        for t in targets {
            let d = abs(value - t)
            if d <= bestDist {
                bestDist = d
                best = t
            }
        }
        return best
    }
}

// MARK: - 3. Physical macOS Display Arrangement Geometry & Magnetic Snapping

/// Spatial rectangle for a physical display in CoreGraphics global top-left-origin points.
public struct DisplayLayoutRect: Identifiable, Equatable, Sendable {
    public let id: UInt32
    public var frame: CGRect
    public let isPrimary: Bool

    public init(id: UInt32, frame: CGRect, isPrimary: Bool) {
        self.id = id
        self.frame = frame
        self.isPrimary = isPrimary
    }
}

public struct DisplaySnapGuide: Identifiable, Equatable, Sendable {
    public enum Axis: Sendable { case vertical, horizontal }
    public let id: String
    public let axis: Axis
    /// Coordinate in CoreGraphics global space (x for vertical, y for horizontal).
    public let coordinate: CGFloat

    public init(axis: Axis, coordinate: CGFloat) {
        self.id = "\(axis)-\(Int(coordinate.rounded()))"
        self.axis = axis
        self.coordinate = coordinate
    }
}

public struct DisplayStageTransform: Equatable, Sendable {
    public let worldBounds: CGRect
    public let scale: CGFloat
    public let canvasOrigin: CGPoint

    public func toCanvas(_ worldRect: CGRect) -> CGRect {
        CGRect(
            x: canvasOrigin.x + (worldRect.minX - worldBounds.minX) * scale,
            y: canvasOrigin.y + (worldRect.minY - worldBounds.minY) * scale,
            width: worldRect.width * scale,
            height: worldRect.height * scale
        )
    }

    public func toCanvasX(_ worldX: CGFloat) -> CGFloat {
        canvasOrigin.x + (worldX - worldBounds.minX) * scale
    }

    public func toCanvasY(_ worldY: CGFloat) -> CGFloat {
        canvasOrigin.y + (worldY - worldBounds.minY) * scale
    }

    public func worldDelta(fromCanvasDelta delta: CGSize) -> CGSize {
        guard scale > 0.0001 else { return .zero }
        return CGSize(width: delta.width / scale, height: delta.height / scale)
    }
}

public enum DisplayArrangementMath {
    /// Computes an aspect-preserving world->canvas transform that centers all displays cleanly inside `canvasSize`.
    /// When only 1 display is connected and `includeGhostExternal` is true, reserves space beside it for a ghost projector slot.
    public static func fitTransform(
        for rects: [DisplayLayoutRect],
        in canvasSize: CGSize,
        padding: CGFloat = 28,
        includeGhostExternal: Bool = true
    ) -> (transform: DisplayStageTransform, ghostRect: CGRect?) {
        var allFrames = rects.map(\.frame)
        var ghost: CGRect?
        if includeGhostExternal, rects.count == 1, let only = rects.first {
            // Place a proportional 16:9 ghost external projector slot cleanly to the right of the primary display.
            let ghostH = max(only.frame.height * 0.92, 900)
            let ghostW = (ghostH * 16.0 / 9.0).rounded()
            let gRect = CGRect(
                x: only.frame.maxX + max(80, only.frame.width * 0.06),
                y: only.frame.midY - ghostH * 0.5,
                width: ghostW,
                height: ghostH
            )
            ghost = gRect
            allFrames.append(gRect)
        }

        guard let first = allFrames.first else {
            let fallback = CGRect(x: 0, y: 0, width: 1920, height: 1080)
            let scale = min(max(1, canvasSize.width - padding * 2) / fallback.width,
                            max(1, canvasSize.height - padding * 2) / fallback.height)
            let ox = (canvasSize.width - fallback.width * scale) * 0.5
            let oy = (canvasSize.height - fallback.height * scale) * 0.5
            return (DisplayStageTransform(worldBounds: fallback, scale: scale, canvasOrigin: CGPoint(x: ox, y: oy)), nil)
        }

        let union = allFrames.dropFirst().reduce(first) { $0.union($1) }
        // Give generous world margin so dragging displays outward feels airy and never clips prematurely.
        let marginX = max(union.width * 0.14, 220)
        let marginY = max(union.height * 0.22, 180)
        let worldBounds = union.insetBy(dx: -marginX, dy: -marginY)

        let availW = max(1, canvasSize.width - padding * 2)
        let availH = max(1, canvasSize.height - padding * 2)
        let scale = min(availW / max(1, worldBounds.width), availH / max(1, worldBounds.height))

        let fittedW = worldBounds.width * scale
        let fittedH = worldBounds.height * scale
        let origin = CGPoint(
            x: (canvasSize.width - fittedW) * 0.5,
            y: (canvasSize.height - fittedH) * 0.5
        )
        return (DisplayStageTransform(worldBounds: worldBounds, scale: scale, canvasOrigin: origin), ghost)
    }

    /// Snaps a dragged display to neighboring displays' edges (flush contact) and centerlines,
    /// returning the snapped origin and active alignment guides.
    public static func snapDisplayOrigin(
        movingId: UInt32,
        proposedOrigin: CGPoint,
        in rects: [DisplayLayoutRect],
        threshold: CGFloat = 110
    ) -> (origin: CGPoint, guides: [DisplaySnapGuide]) {
        guard let moving = rects.first(where: { $0.id == movingId }) else {
            return (proposedOrigin, [])
        }
        let others = rects.filter { $0.id != movingId }
        guard !others.isEmpty else { return (proposedOrigin, []) }

        let w = moving.frame.width
        let h = moving.frame.height
        var x = proposedOrigin.x
        var y = proposedOrigin.y
        var guides: [DisplaySnapGuide] = []

        var bestXDist = threshold
        var snappedX: CGFloat?
        var xGuideCoord: CGFloat?

        var bestYDist = threshold
        var snappedY: CGFloat?
        var yGuideCoord: CGFloat?

        for other in others {
            let of = other.frame
            // Horizontal snap targets for moving.minX:
            // flush right of other, flush left of other, left-aligned, right-aligned, center-aligned
            let xCandidates: [(originX: CGFloat, guideX: CGFloat)] = [
                (of.maxX, of.maxX),               // moving.minX == other.maxX (flush right)
                (of.minX - w, of.minX),           // moving.maxX == other.minX (flush left)
                (of.minX, of.minX),               // left edges aligned
                (of.maxX - w, of.maxX),           // right edges aligned
                (of.midX - w * 0.5, of.midX)      // horizontal centers aligned
            ]
            for c in xCandidates {
                let d = abs(x - c.originX)
                if d < bestXDist {
                    bestXDist = d
                    snappedX = c.originX
                    xGuideCoord = c.guideX
                }
            }

            // Vertical snap targets for moving.minY:
            // flush below other, flush above other, top-aligned, bottom-aligned, center-aligned
            let yCandidates: [(originY: CGFloat, guideY: CGFloat)] = [
                (of.maxY, of.maxY),               // moving.minY == other.maxY (flush below)
                (of.minY - h, of.minY),           // moving.maxY == other.minY (flush above)
                (of.minY, of.minY),               // top edges aligned
                (of.maxY - h, of.maxY),           // bottom edges aligned
                (of.midY - h * 0.5, of.midY)      // vertical centers aligned
            ]
            for c in yCandidates {
                let d = abs(y - c.originY)
                if d < bestYDist {
                    bestYDist = d
                    snappedY = c.originY
                    yGuideCoord = c.guideY
                }
            }
        }

        if let sx = snappedX, let gx = xGuideCoord {
            x = sx
            guides.append(DisplaySnapGuide(axis: .vertical, coordinate: gx))
        }
        if let sy = snappedY, let gy = yGuideCoord {
            y = sy
            guides.append(DisplaySnapGuide(axis: .horizontal, coordinate: gy))
        }

        return (CGPoint(x: x.rounded(), y: y.rounded()), guides)
    }

    /// Resolves any overlap or floating gap on release so macOS `CGConfigureDisplayOrigin`
    /// always receives clean, flush, non-overlapping monitor coordinates.
    public static func resolveContactOrigin(
        movingId: UInt32,
        proposedOrigin: CGPoint,
        in rects: [DisplayLayoutRect]
    ) -> CGPoint {
        guard let moving = rects.first(where: { $0.id == movingId }) else {
            return proposedOrigin
        }
        let others = rects.filter { $0.id != movingId }
        guard let anchor = others.min(by: {
            let p1 = CGPoint(x: proposedOrigin.x + moving.frame.width * 0.5, y: proposedOrigin.y + moving.frame.height * 0.5)
            let d1 = hypot(p1.x - $0.frame.midX, p1.y - $0.frame.midY)
            let d2 = hypot(p1.x - $1.frame.midX, p1.y - $1.frame.midY)
            return d1 < d2
        }) else {
            return proposedOrigin
        }

        let proposedRect = CGRect(origin: proposedOrigin, size: moving.frame.size)
        let af = anchor.frame

        // Compute the 4 edge-flush candidate placements around the nearest anchor display,
        // preserving tangential alignment while eliminating overlap or air gaps.
        let clampX = min(max(proposedOrigin.x, af.minX - moving.frame.width + 64), af.maxX - 64)
        let clampY = min(max(proposedOrigin.y, af.minY - moving.frame.height + 64), af.maxY - 64)

        let candidates: [CGPoint] = [
            CGPoint(x: af.maxX, y: clampY),                          // flush right of anchor
            CGPoint(x: af.minX - moving.frame.width, y: clampY),     // flush left of anchor
            CGPoint(x: clampX, y: af.minY - moving.frame.height),    // flush above anchor
            CGPoint(x: clampX, y: af.maxY)                           // flush below anchor
        ]

        // Prefer a candidate that does not overlap any other monitor, closest to proposedOrigin.
        let nonOverlapping = candidates.filter { cand in
            let rect = CGRect(origin: cand, size: moving.frame.size).insetBy(dx: 1, dy: 1)
            return !others.contains(where: { $0.frame.intersects(rect) })
        }

        // If already touching an edge with no overlap, keep as-is.
        let hasOverlap = others.contains { $0.frame.intersects(proposedRect.insetBy(dx: 1, dy: 1)) }
        let isTouching = others.contains { other in
            let expanded = other.frame.insetBy(dx: -2, dy: -2)
            return expanded.intersects(proposedRect)
        }
        if !hasOverlap && isTouching {
            return CGPoint(x: proposedOrigin.x.rounded(), y: proposedOrigin.y.rounded())
        }

        let pool = nonOverlapping.isEmpty ? candidates : nonOverlapping
        let best = pool.min(by: {
            hypot($0.x - proposedOrigin.x, $0.y - proposedOrigin.y) <
            hypot($1.x - proposedOrigin.x, $1.y - proposedOrigin.y)
        }) ?? proposedOrigin

        return CGPoint(x: best.x.rounded(), y: best.y.rounded())
    }
}
