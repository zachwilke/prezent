import CoreGraphics
import Foundation
import CPrezentEngine
import XCTest
@testable import PrezentApp

final class ScreenPositioningTests: XCTestCase {
    func testScreenWarpIdentityAndCConfigRoundTrip() {
        let model = ScreenWarpModel(
            tlX: 0.05, tlY: 0.02,
            trX: 0.96, trY: 0.04,
            brX: 0.94, brY: 0.98,
            blX: 0.03, blY: 0.95,
            blendLeft: 0.15, blendRight: 0.20, blendTop: 0.05, blendBottom: 0.10,
            blendGamma: 2.4, blackLevelLift: 0.04,
            ledCropX: 0.25, ledCropY: 0.10, ledCropW: 0.50, ledCropH: 0.75
        )
        XCTAssertTrue(ScreenWarpModel.identity.isIdentity)
        XCTAssertFalse(model.isIdentity)
        XCTAssertTrue(model.isKeystoneModified)
        XCTAssertTrue(model.isBlendModified)
        XCTAssertTrue(model.isCropModified)

        let cCfg = model.toCConfig(screenId: "screen_main")
        let restored = ScreenWarpModel(cConfig: cCfg)
        XCTAssertEqual(restored.tlX, model.tlX, accuracy: 0.0001)
        XCTAssertEqual(restored.brY, model.brY, accuracy: 0.0001)
        XCTAssertEqual(restored.blendLeft, model.blendLeft, accuracy: 0.0001)
        XCTAssertEqual(restored.blendGamma, model.blendGamma, accuracy: 0.0001)
        XCTAssertEqual(restored.blackLevelLift, model.blackLevelLift, accuracy: 0.0001)
        XCTAssertEqual(restored.ledCropX, model.ledCropX, accuracy: 0.0001)
        XCTAssertEqual(restored.ledCropW, model.ledCropW, accuracy: 0.0001)
    }

    func testBilinearEvaluationAndCosineGammaRamp() {
        let keystone = ScreenWarpModel(
            tlX: 0.10, tlY: 0.05,
            trX: 0.90, trY: 0.05,
            brX: 1.00, brY: 1.00,
            blX: 0.00, blY: 1.00
        )
        let topMid = keystone.bilinearPoint(u: 0.5, v: 0.0)
        XCTAssertEqual(topMid.x, 0.5, accuracy: 0.0001)
        XCTAssertEqual(topMid.y, 0.05, accuracy: 0.0001)

        let center = keystone.bilinearPoint(u: 0.5, v: 0.5)
        XCTAssertEqual(center.x, 0.5, accuracy: 0.0001)
        XCTAssertEqual(center.y, 0.525, accuracy: 0.0001)

        // Edge blend ramp is 0 at distance 0, 1 at distance >= width, and strictly monotonic in between.
        XCTAssertEqual(ScreenWarpModel.edgeBlendAlpha(distance: 0.0, width: 0.2, gamma: 2.2), 0.0, accuracy: 0.0001)
        XCTAssertEqual(ScreenWarpModel.edgeBlendAlpha(distance: 0.2, width: 0.2, gamma: 2.2), 1.0, accuracy: 0.0001)
        let q1 = ScreenWarpModel.edgeBlendAlpha(distance: 0.05, width: 0.2, gamma: 2.2)
        let q2 = ScreenWarpModel.edgeBlendAlpha(distance: 0.10, width: 0.2, gamma: 2.2)
        let q3 = ScreenWarpModel.edgeBlendAlpha(distance: 0.15, width: 0.2, gamma: 2.2)
        XCTAssertGreaterThan(q2, q1)
        XCTAssertGreaterThan(q3, q2)
    }

    func testCornerAndPanMagneticSnapping() {
        // Dragging TL near (0, 0) snaps cleanly to (0, 0) and emits both guides.
        let nearOrigin = ScreenGeometryMath.moveCorner(
            .topLeft,
            in: .identity,
            to: CGPoint(x: 0.008, y: 0.007),
            snapEnabled: true
        )
        XCTAssertEqual(nearOrigin.warp.tlX, 0.0, accuracy: 0.0001)
        XCTAssertEqual(nearOrigin.warp.tlY, 0.0, accuracy: 0.0001)
        XCTAssertEqual(nearOrigin.guides.count, 2)

        // Dragging TL near TR's custom Y aligns horizontally with its peer corner.
        var slanted = ScreenWarpModel.identity
        slanted.trY = 0.18
        let peerSnap = ScreenGeometryMath.moveCorner(
            .topLeft,
            in: slanted,
            to: CGPoint(x: 0.12, y: 0.172),
            snapEnabled: true
        )
        XCTAssertEqual(peerSnap.warp.tlY, 0.18, accuracy: 0.0001)

        // Panning an 80% quad near center snaps centroid cleanly to (0.5, 0.5).
        let centered80 = GeometryPreset.centered80.applying(to: .identity)
        var offset = centered80
        offset.tlX += 0.06; offset.trX += 0.06; offset.brX += 0.06; offset.blX += 0.06
        let panned = ScreenGeometryMath.panQuad(from: offset, delta: CGSize(width: -0.055, height: 0.004), snapEnabled: true)
        XCTAssertEqual(Double(panned.warp.centroid.x), 0.5, accuracy: 0.0001)
        XCTAssertEqual(Double(panned.warp.centroid.y), 0.5, accuracy: 0.0001)
    }

    func testScaleCenterAndLedCropClamping() {
        let scaled = ScreenGeometryMath.scaled(.identity, to: 0.80)
        XCTAssertEqual(scaled.averageScale, 0.80, accuracy: 0.002)
        XCTAssertEqual(Double(scaled.centroid.x), 0.5, accuracy: 0.001)

        let leftHalf = LedCropPreset.leftHalf.applying(to: .identity)
        XCTAssertEqual(leftHalf.ledCropX, 0.0, accuracy: 0.0001)
        XCTAssertEqual(leftHalf.ledCropW, 0.5, accuracy: 0.0001)

        // Panning leftHalf right near the right edge snaps to X = 0.5 and stays within [0, 1].
        let slid = ScreenGeometryMath.adjustLedCrop(from: leftHalf, delta: CGSize(width: 0.495, height: 0.2), snapEnabled: true)
        XCTAssertEqual(slid.warp.ledCropX, 0.5, accuracy: 0.0001)
        XCTAssertEqual(slid.warp.ledCropY, 0.0, accuracy: 0.0001)
        XCTAssertEqual(slid.warp.ledCropW, 0.5, accuracy: 0.0001)
        XCTAssertEqual(slid.warp.ledCropH, 1.0, accuracy: 0.0001)
    }

    func testDisplayArrangementFitSnapAndContactResolution() {
        let primary = DisplayLayoutRect(id: 1, frame: CGRect(x: 0, y: 0, width: 1512, height: 982), isPrimary: true)

        // Single display reserves a ghost external projector slot to the right.
        let singleFit = DisplayArrangementMath.fitTransform(for: [primary], in: CGSize(width: 640, height: 220))
        XCTAssertNotNil(singleFit.ghostRect)
        XCTAssertGreaterThan(singleFit.ghostRect!.minX, primary.frame.maxX)

        // Multi-display snapping aligns flush right + top edge cleanly.
        let external = DisplayLayoutRect(id: 2, frame: CGRect(x: 1512, y: 0, width: 1920, height: 1080), isPrimary: false)
        let snapped = DisplayArrangementMath.snapDisplayOrigin(
            movingId: 2,
            proposedOrigin: CGPoint(x: 1545, y: 24),
            in: [primary, external]
        )
        XCTAssertEqual(snapped.origin.x, 1512, accuracy: 0.5)
        XCTAssertEqual(snapped.origin.y, 0, accuracy: 0.5)
        XCTAssertEqual(snapped.guides.count, 2)

        // Dropping an overlapping display resolves to a clean non-overlapping flush contact edge.
        let resolved = DisplayArrangementMath.resolveContactOrigin(
            movingId: 2,
            proposedOrigin: CGPoint(x: 900, y: 80),
            in: [primary, external]
        )
        let resolvedRect = CGRect(origin: resolved, size: external.frame.size).insetBy(dx: 1, dy: 1)
        XCTAssertFalse(resolvedRect.intersects(primary.frame))
        XCTAssertEqual(resolved.x, primary.frame.maxX, accuracy: 0.5)
    }

    func testProjectorCalibrationPatternCatalogAndPngExport() throws {
        XCTAssertEqual(PrezentTestPatternKind.allCases.count, 9)
        XCTAssertEqual(PrezentTestPatternKind.allCases.filter(\.isProcedural).count, 7)
        XCTAssertEqual(PrezentTestPatternKind.alignmentGrid.rawValue, Int32(PREZENT_TEST_PATTERN_ALIGNMENT_GRID.rawValue))
        XCTAssertEqual(PrezentTestPatternKind.smpteBars.rawValue, Int32(PREZENT_TEST_PATTERN_SMPTE_BARS.rawValue))
        XCTAssertEqual(PrezentTestPatternKind.edgeBlend.rawValue, Int32(PREZENT_TEST_PATTERN_EDGE_BLEND.rawValue))
        XCTAssertEqual(PrezentTestPatternKind.focusLedMap.rawValue, Int32(PREZENT_TEST_PATTERN_FOCUS_LED_MAP.rawValue))
        XCTAssertEqual(PrezentTestPatternKind.grayscaleRgb.rawValue, Int32(PREZENT_TEST_PATTERN_GRAYSCALE_RGB.rawValue))
        XCTAssertEqual(PrezentTestPatternKind.safeAreas.rawValue, Int32(PREZENT_TEST_PATTERN_SAFE_AREAS.rawValue))
        XCTAssertEqual(PrezentTestPatternKind.customImage.rawValue, Int32(PREZENT_TEST_PATTERN_CUSTOM_IMAGE.rawValue))
        XCTAssertEqual(PrezentTestPatternKind.avSync.rawValue, Int32(PREZENT_TEST_PATTERN_AV_SYNC.rawValue))

        let outUrl = FileManager.default.temporaryDirectory
            .appendingPathComponent("prezent_swift_pattern_\(UUID().uuidString).png")
        defer { try? FileManager.default.removeItem(at: outUrl) }

        let status = prezent_render_export_test_pattern_png(
            PrezentTestPatternKind.alignmentGrid.rawValue,
            640,
            360,
            "MAIN SANCTUARY",
            outUrl.path
        )
        XCTAssertEqual(status, PREZENT_OK)
        let data = try Data(contentsOf: outUrl)
        XCTAssertGreaterThan(data.count, 640 * 360 * 4)
        XCTAssertEqual(Array(data.prefix(4)), [0x89, 0x50, 0x4E, 0x47])
    }
}
