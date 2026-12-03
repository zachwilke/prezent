using System.Text;

namespace Prezent.CoreInterop;

// MARK: - Lightweight Framework-Free 2D Primitives

public readonly record struct Point2D(double X, double Y);

public readonly record struct Size2D(double Width, double Height);

public readonly record struct Rect2D(double X, double Y, double Width, double Height)
{
    public double Left => X;
    public double Top => Y;
    public double Right => X + Width;
    public double Bottom => Y + Height;
    public double MidX => X + Width * 0.5;
    public double MidY => Y + Height * 0.5;
    public Point2D Origin => new(X, Y);
    public Size2D Size => new(Width, Height);

    public Rect2D InsetBy(double dx, double dy) =>
        new(X + dx, Y + dy, Math.Max(0.0, Width - dx * 2.0), Math.Max(0.0, Height - dy * 2.0));

    public Rect2D Union(Rect2D other)
    {
        double minX = Math.Min(Left, other.Left);
        double minY = Math.Min(Top, other.Top);
        double maxX = Math.Max(Right, other.Right);
        double maxY = Math.Max(Bottom, other.Bottom);
        return new Rect2D(minX, minY, maxX - minX, maxY - minY);
    }

    public bool Intersects(Rect2D other) =>
        Left < other.Right && Right > other.Left && Top < other.Bottom && Bottom > other.Top;
}

// MARK: - 1. Output Geometry / Warp / Blend / LED Crop Model (1:1 with compositor.hlsl & edge_blend.cpp)

public readonly record struct ScreenWarpModel(
    double TlX, double TlY,
    double TrX, double TrY,
    double BrX, double BrY,
    double BlX, double BlY,
    double BlendLeft, double BlendRight,
    double BlendTop, double BlendBottom,
    double BlendGamma, double BlackLevelLift,
    double LedCropX, double LedCropY,
    double LedCropW, double LedCropH)
{
    public static readonly ScreenWarpModel Identity = new(
        0.0, 0.0,
        1.0, 0.0,
        1.0, 1.0,
        0.0, 1.0,
        0.0, 0.0,
        0.0, 0.0,
        2.2, 0.0,
        0.0, 0.0,
        1.0, 1.0);

    public static ScreenWarpModel FromCConfig(PrezentScreenWarpConfig cfg) =>
        new ScreenWarpModel(
            cfg.TlX, cfg.TlY,
            cfg.TrX, cfg.TrY,
            cfg.BrX, cfg.BrY,
            cfg.BlX, cfg.BlY,
            cfg.BlendLeft, cfg.BlendRight,
            cfg.BlendTop, cfg.BlendBottom,
            cfg.BlendGamma, cfg.BlackLevelLift,
            cfg.LedCropX, cfg.LedCropY,
            cfg.LedCropW, cfg.LedCropH).Sanitized();

    public unsafe PrezentScreenWarpConfig ToCConfig(string screenId)
    {
        var s = Sanitized();
        PrezentScreenWarpConfig cfg = default;
        var bytes = Encoding.UTF8.GetBytes(screenId ?? "screen_main");
        int count = Math.Min(bytes.Length, 63);
        for (int i = 0; i < count; ++i) cfg.ScreenId[i] = bytes[i];
        cfg.ScreenId[count] = 0;

        cfg.TlX = (float)s.TlX;
        cfg.TlY = (float)s.TlY;
        cfg.TrX = (float)s.TrX;
        cfg.TrY = (float)s.TrY;
        cfg.BrX = (float)s.BrX;
        cfg.BrY = (float)s.BrY;
        cfg.BlX = (float)s.BlX;
        cfg.BlY = (float)s.BlY;
        cfg.BlendLeft = (float)s.BlendLeft;
        cfg.BlendRight = (float)s.BlendRight;
        cfg.BlendTop = (float)s.BlendTop;
        cfg.BlendBottom = (float)s.BlendBottom;
        cfg.BlendGamma = (float)s.BlendGamma;
        cfg.BlackLevelLift = (float)s.BlackLevelLift;
        cfg.LedCropX = (float)s.LedCropX;
        cfg.LedCropY = (float)s.LedCropY;
        cfg.LedCropW = (float)s.LedCropW;
        cfg.LedCropH = (float)s.LedCropH;
        return cfg;
    }

    public ScreenWarpModel Sanitized()
    {
        static double ClampCoord(double v, double fallback) =>
            double.IsFinite(v) ? Math.Clamp(v, -0.5, 1.5) : fallback;
        static double ClampUnit(double v, double fallback) =>
            double.IsFinite(v) ? Math.Clamp(v, 0.0, 1.0) : fallback;

        double cropW = double.IsFinite(LedCropW) ? Math.Clamp(LedCropW, 0.05, 1.0) : 1.0;
        double cropH = double.IsFinite(LedCropH) ? Math.Clamp(LedCropH, 0.05, 1.0) : 1.0;
        double cropX = Math.Min(ClampUnit(LedCropX, 0.0), 1.0 - cropW);
        double cropY = Math.Min(ClampUnit(LedCropY, 0.0), 1.0 - cropH);
        double gamma = double.IsFinite(BlendGamma) ? Math.Clamp(BlendGamma, 0.5, 4.0) : 2.2;

        return new ScreenWarpModel(
            ClampCoord(TlX, 0.0), ClampCoord(TlY, 0.0),
            ClampCoord(TrX, 1.0), ClampCoord(TrY, 0.0),
            ClampCoord(BrX, 1.0), ClampCoord(BrY, 1.0),
            ClampCoord(BlX, 0.0), ClampCoord(BlY, 1.0),
            Math.Min(ClampUnit(BlendLeft, 0.0), 0.5),
            Math.Min(ClampUnit(BlendRight, 0.0), 0.5),
            Math.Min(ClampUnit(BlendTop, 0.0), 0.5),
            Math.Min(ClampUnit(BlendBottom, 0.0), 0.5),
            gamma,
            Math.Min(ClampUnit(BlackLevelLift, 0.0), 0.35),
            cropX, cropY, cropW, cropH);
    }

    public Point2D Tl => new(TlX, TlY);
    public Point2D Tr => new(TrX, TrY);
    public Point2D Br => new(BrX, BrY);
    public Point2D Bl => new(BlX, BlY);

    public Point2D Centroid => new(
        (TlX + TrX + BrX + BlX) * 0.25,
        (TlY + TrY + BrY + BlY) * 0.25);

    public double AverageScale
    {
        get
        {
            double topW = double.Hypot(TrX - TlX, TrY - TlY);
            double botW = double.Hypot(BrX - BlX, BrY - BlY);
            double leftH = double.Hypot(BlX - TlX, BlY - TlY);
            double rightH = double.Hypot(BrX - TrX, BrY - TrY);
            return (topW + botW + leftH + rightH) * 0.25;
        }
    }

    public bool IsKeystoneModified
    {
        get
        {
            const double eps = 0.0005;
            return Math.Abs(TlX - 0.0) > eps || Math.Abs(TlY - 0.0) > eps
                || Math.Abs(TrX - 1.0) > eps || Math.Abs(TrY - 0.0) > eps
                || Math.Abs(BrX - 1.0) > eps || Math.Abs(BrY - 1.0) > eps
                || Math.Abs(BlX - 0.0) > eps || Math.Abs(BlY - 1.0) > eps;
        }
    }

    public bool IsBlendModified
    {
        get
        {
            const double eps = 0.0005;
            return BlendLeft > eps || BlendRight > eps || BlendTop > eps || BlendBottom > eps
                || Math.Abs(BlendGamma - 2.2) > 0.01 || BlackLevelLift > eps;
        }
    }

    public bool IsCropModified
    {
        get
        {
            const double eps = 0.0005;
            return Math.Abs(LedCropX) > eps || Math.Abs(LedCropY) > eps
                || Math.Abs(LedCropW - 1.0) > eps || Math.Abs(LedCropH - 1.0) > eps;
        }
    }

    public bool IsIdentity => !IsKeystoneModified && !IsBlendModified && !IsCropModified;

    /// <summary>Exact bilinear warp matching <c>prezent_fullscreen_vs</c> in <c>compositor.hlsl</c>.</summary>
    public Point2D BilinearPoint(double u, double v)
    {
        double topX = TlX + (TrX - TlX) * u;
        double topY = TlY + (TrY - TlY) * u;
        double botX = BlX + (BrX - BlX) * u;
        double botY = BlY + (BrY - BlY) * u;
        return new Point2D(
            topX + (botX - topX) * v,
            topY + (botY - topY) * v);
    }

    /// <summary>Exact cosine-gamma edge blend ramp matching <c>edge_ramp</c> in <c>compositor.hlsl</c>.</summary>
    public static double EdgeBlendAlpha(double distance, double width, double gamma)
    {
        if (width <= 0.0001 || distance >= width) return 1.0;
        double t = Math.Clamp(distance / width, 0.0, 1.0);
        double s = 0.5 - 0.5 * Math.Cos(t * Math.PI);
        double g = Math.Clamp(gamma, 0.5, 4.0);
        return Math.Pow(Math.Max(0.0, s), 1.0 / g);
    }

    public Point2D CornerPoint(WarpCorner corner) => corner switch
    {
        WarpCorner.TopLeft => Tl,
        WarpCorner.TopRight => Tr,
        WarpCorner.BottomRight => Br,
        WarpCorner.BottomLeft => Bl,
        _ => Tl
    };

    public ScreenWarpModel WithCorner(WarpCorner corner, Point2D pt)
    {
        double x = Math.Clamp(pt.X, -0.35, 1.35);
        double y = Math.Clamp(pt.Y, -0.35, 1.35);
        return corner switch
        {
            WarpCorner.TopLeft => this with { TlX = x, TlY = y },
            WarpCorner.TopRight => this with { TrX = x, TrY = y },
            WarpCorner.BottomRight => this with { BrX = x, BrY = y },
            WarpCorner.BottomLeft => this with { BlX = x, BlY = y },
            _ => this
        };
    }

    public Point2D EdgeMidpoint(WarpEdge edge) => edge switch
    {
        WarpEdge.Top => BilinearPoint(0.5, 0.0),
        WarpEdge.Right => BilinearPoint(1.0, 0.5),
        WarpEdge.Bottom => BilinearPoint(0.5, 1.0),
        WarpEdge.Left => BilinearPoint(0.0, 0.5),
        _ => BilinearPoint(0.5, 0.5)
    };

    public ScreenWarpModel ResettingGeometry() =>
        this with { TlX = 0.0, TlY = 0.0, TrX = 1.0, TrY = 0.0, BrX = 1.0, BrY = 1.0, BlX = 0.0, BlY = 1.0 };

    public ScreenWarpModel ResettingBlend() =>
        this with { BlendLeft = 0.0, BlendRight = 0.0, BlendTop = 0.0, BlendBottom = 0.0, BlendGamma = 2.2, BlackLevelLift = 0.0 };

    public ScreenWarpModel ResettingCrop() =>
        this with { LedCropX = 0.0, LedCropY = 0.0, LedCropW = 1.0, LedCropH = 1.0 };
}

// MARK: - 2. Handles, Presets & Magnetic Snapping

public enum WarpCorner
{
    TopLeft,
    TopRight,
    BottomRight,
    BottomLeft
}

public enum WarpEdge
{
    Top,
    Right,
    Bottom,
    Left
}

public enum SnapAxis
{
    Vertical,
    Horizontal
}

public readonly record struct CanvasSnapGuide(SnapAxis Axis, double Position);

public enum GeometryPreset
{
    FullFrame,
    TvSafe95,
    Centered80,
    UpperStage,
    LowerThird
}

public enum LedCropPreset
{
    Full16x9,
    LeftHalf,
    RightHalf,
    Banner32x9,
    UpperStrip
}

public static class ScreenGeometryMath
{
    public static string Label(this WarpCorner corner) => corner switch
    {
        WarpCorner.TopLeft => "TL",
        WarpCorner.TopRight => "TR",
        WarpCorner.BottomRight => "BR",
        WarpCorner.BottomLeft => "BL",
        _ => ""
    };

    public static Point2D HomePoint(this WarpCorner corner) => corner switch
    {
        WarpCorner.TopLeft => new(0.0, 0.0),
        WarpCorner.TopRight => new(1.0, 0.0),
        WarpCorner.BottomRight => new(1.0, 1.0),
        WarpCorner.BottomLeft => new(0.0, 1.0),
        _ => new(0.0, 0.0)
    };

    public static WarpCorner HorizontalPeer(this WarpCorner corner) => corner switch
    {
        WarpCorner.TopLeft => WarpCorner.TopRight,
        WarpCorner.TopRight => WarpCorner.TopLeft,
        WarpCorner.BottomRight => WarpCorner.BottomLeft,
        WarpCorner.BottomLeft => WarpCorner.BottomRight,
        _ => WarpCorner.TopRight
    };

    public static WarpCorner VerticalPeer(this WarpCorner corner) => corner switch
    {
        WarpCorner.TopLeft => WarpCorner.BottomLeft,
        WarpCorner.TopRight => WarpCorner.BottomRight,
        WarpCorner.BottomRight => WarpCorner.TopRight,
        WarpCorner.BottomLeft => WarpCorner.TopLeft,
        _ => WarpCorner.BottomLeft
    };

    public static string Label(this GeometryPreset preset) => preset switch
    {
        GeometryPreset.FullFrame => "Fill 100%",
        GeometryPreset.TvSafe95 => "95% Safe",
        GeometryPreset.Centered80 => "80% Center",
        GeometryPreset.UpperStage => "Upper Stage",
        GeometryPreset.LowerThird => "Lower Third",
        _ => ""
    };

    public static ScreenWarpModel Apply(this GeometryPreset preset, ScreenWarpModel current) => preset switch
    {
        GeometryPreset.FullFrame => current with { TlX = 0.0, TlY = 0.0, TrX = 1.0, TrY = 0.0, BrX = 1.0, BrY = 1.0, BlX = 0.0, BlY = 1.0 },
        GeometryPreset.TvSafe95 => current with { TlX = 0.025, TlY = 0.025, TrX = 0.975, TrY = 0.025, BrX = 0.975, BrY = 0.975, BlX = 0.025, BlY = 0.975 },
        GeometryPreset.Centered80 => current with { TlX = 0.10, TlY = 0.10, TrX = 0.90, TrY = 0.10, BrX = 0.90, BrY = 0.90, BlX = 0.10, BlY = 0.90 },
        GeometryPreset.UpperStage => current with { TlX = 0.0, TlY = 0.0, TrX = 1.0, TrY = 0.0, BrX = 1.0, BrY = 0.66, BlX = 0.0, BlY = 0.66 },
        GeometryPreset.LowerThird => current with { TlX = 0.0, TlY = 0.65, TrX = 1.0, TrY = 0.65, BrX = 1.0, BrY = 1.0, BlX = 0.0, BlY = 1.0 },
        _ => current
    };

    public static string Label(this LedCropPreset preset) => preset switch
    {
        LedCropPreset.Full16x9 => "Full 16:9",
        LedCropPreset.LeftHalf => "Left Half",
        LedCropPreset.RightHalf => "Right Half",
        LedCropPreset.Banner32x9 => "32:9 Banner",
        LedCropPreset.UpperStrip => "Upper Strip",
        _ => ""
    };

    public static ScreenWarpModel Apply(this LedCropPreset preset, ScreenWarpModel current) => preset switch
    {
        LedCropPreset.Full16x9 => current with { LedCropX = 0.0, LedCropY = 0.0, LedCropW = 1.0, LedCropH = 1.0 },
        LedCropPreset.LeftHalf => current with { LedCropX = 0.0, LedCropY = 0.0, LedCropW = 0.5, LedCropH = 1.0 },
        LedCropPreset.RightHalf => current with { LedCropX = 0.5, LedCropY = 0.0, LedCropW = 0.5, LedCropH = 1.0 },
        LedCropPreset.Banner32x9 => current with { LedCropX = 0.0, LedCropY = 0.25, LedCropW = 1.0, LedCropH = 0.5 },
        LedCropPreset.UpperStrip => current with { LedCropX = 0.0, LedCropY = 0.0, LedCropW = 1.0, LedCropH = 0.3333 },
        _ => current
    };

    public static (ScreenWarpModel Warp, List<CanvasSnapGuide> Guides) MoveCorner(
        WarpCorner corner,
        ScreenWarpModel start,
        Point2D proposed,
        bool snapEnabled = true,
        double threshold = 0.018)
    {
        double x = Math.Clamp(proposed.X, -0.35, 1.35);
        double y = Math.Clamp(proposed.Y, -0.35, 1.35);
        var guides = new List<CanvasSnapGuide>(2);

        if (snapEnabled)
        {
            var vPeer = start.CornerPoint(corner.VerticalPeer());
            var hPeer = start.CornerPoint(corner.HorizontalPeer());
            ReadOnlySpan<double> xTargets = [0.0, 0.025, 0.05, 0.5, 0.95, 0.975, 1.0, vPeer.X];
            ReadOnlySpan<double> yTargets = [0.0, 0.025, 0.05, 0.5, 0.95, 0.975, 1.0, hPeer.Y];

            if (NearestTarget(x, xTargets, threshold) is double sx)
            {
                x = sx;
                guides.Add(new CanvasSnapGuide(SnapAxis.Vertical, sx));
            }
            if (NearestTarget(y, yTargets, threshold) is double sy)
            {
                y = sy;
                guides.Add(new CanvasSnapGuide(SnapAxis.Horizontal, sy));
            }
        }

        return (start.WithCorner(corner, new Point2D(x, y)), guides);
    }

    public static (ScreenWarpModel Warp, List<CanvasSnapGuide> Guides) PanQuad(
        ScreenWarpModel start,
        Size2D delta,
        bool snapEnabled = true,
        double threshold = 0.018)
    {
        double dx = delta.Width;
        double dy = delta.Height;
        var guides = new List<CanvasSnapGuide>(2);

        double minX = Math.Min(Math.Min(start.TlX, start.TrX), Math.Min(start.BrX, start.BlX));
        double maxX = Math.Max(Math.Max(start.TlX, start.TrX), Math.Max(start.BrX, start.BlX));
        double minY = Math.Min(Math.Min(start.TlY, start.TrY), Math.Min(start.BrY, start.BlY));
        double maxY = Math.Max(Math.Max(start.TlY, start.TrY), Math.Max(start.BrY, start.BlY));

        if (snapEnabled)
        {
            var c = start.Centroid;
            (double Offset, double Guide)[] xCandidates =
            [
                (0.5 - c.X, 0.5),
                (0.0 - minX, 0.0),
                (1.0 - maxX, 1.0)
            ];
            var bestX = xCandidates.MinBy(item => Math.Abs(dx - item.Offset));
            if (Math.Abs(dx - bestX.Offset) <= threshold)
            {
                dx = bestX.Offset;
                guides.Add(new CanvasSnapGuide(SnapAxis.Vertical, bestX.Guide));
            }

            (double Offset, double Guide)[] yCandidates =
            [
                (0.5 - c.Y, 0.5),
                (0.0 - minY, 0.0),
                (1.0 - maxY, 1.0)
            ];
            var bestY = yCandidates.MinBy(item => Math.Abs(dy - item.Offset));
            if (Math.Abs(dy - bestY.Offset) <= threshold)
            {
                dy = bestY.Offset;
                guides.Add(new CanvasSnapGuide(SnapAxis.Horizontal, bestY.Guide));
            }
        }

        double minAllowedX = -0.35 - minX;
        double maxAllowedX = 1.35 - maxX;
        double minAllowedY = -0.35 - minY;
        double maxAllowedY = 1.35 - maxY;
        if (minAllowedX <= maxAllowedX) dx = Math.Clamp(dx, minAllowedX, maxAllowedX);
        if (minAllowedY <= maxAllowedY) dy = Math.Clamp(dy, minAllowedY, maxAllowedY);

        var next = start with
        {
            TlX = start.TlX + dx,
            TlY = start.TlY + dy,
            TrX = start.TrX + dx,
            TrY = start.TrY + dy,
            BrX = start.BrX + dx,
            BrY = start.BrY + dy,
            BlX = start.BlX + dx,
            BlY = start.BlY + dy
        };
        return (next, guides);
    }

    public static (ScreenWarpModel Warp, List<CanvasSnapGuide> Guides) MoveEdge(
        WarpEdge edge,
        ScreenWarpModel start,
        Size2D delta,
        bool snapEnabled = true,
        double threshold = 0.018)
    {
        var guides = new List<CanvasSnapGuide>(1);
        ReadOnlySpan<double> targets = [0.0, 0.025, 0.05, 0.1, 0.5, 0.9, 0.95, 0.975, 1.0];

        switch (edge)
        {
            case WarpEdge.Top:
            {
                double dy = delta.Height;
                double midY = (start.TlY + start.TrY) * 0.5 + dy;
                if (snapEnabled && NearestTarget(midY, targets, threshold) is double s)
                {
                    dy = s - (start.TlY + start.TrY) * 0.5;
                    guides.Add(new CanvasSnapGuide(SnapAxis.Horizontal, s));
                }
                return (start with { TlY = Math.Clamp(start.TlY + dy, -0.35, 1.35), TrY = Math.Clamp(start.TrY + dy, -0.35, 1.35) }, guides);
            }
            case WarpEdge.Bottom:
            {
                double dy = delta.Height;
                double midY = (start.BlY + start.BrY) * 0.5 + dy;
                if (snapEnabled && NearestTarget(midY, targets, threshold) is double s)
                {
                    dy = s - (start.BlY + start.BrY) * 0.5;
                    guides.Add(new CanvasSnapGuide(SnapAxis.Horizontal, s));
                }
                return (start with { BlY = Math.Clamp(start.BlY + dy, -0.35, 1.35), BrY = Math.Clamp(start.BrY + dy, -0.35, 1.35) }, guides);
            }
            case WarpEdge.Left:
            {
                double dx = delta.Width;
                double midX = (start.TlX + start.BlX) * 0.5 + dx;
                if (snapEnabled && NearestTarget(midX, targets, threshold) is double s)
                {
                    dx = s - (start.TlX + start.BlX) * 0.5;
                    guides.Add(new CanvasSnapGuide(SnapAxis.Vertical, s));
                }
                return (start with { TlX = Math.Clamp(start.TlX + dx, -0.35, 1.35), BlX = Math.Clamp(start.BlX + dx, -0.35, 1.35) }, guides);
            }
            case WarpEdge.Right:
            {
                double dx = delta.Width;
                double midX = (start.TrX + start.BrX) * 0.5 + dx;
                if (snapEnabled && NearestTarget(midX, targets, threshold) is double s)
                {
                    dx = s - (start.TrX + start.BrX) * 0.5;
                    guides.Add(new CanvasSnapGuide(SnapAxis.Vertical, s));
                }
                return (start with { TrX = Math.Clamp(start.TrX + dx, -0.35, 1.35), BrX = Math.Clamp(start.BrX + dx, -0.35, 1.35) }, guides);
            }
            default:
                return (start, guides);
        }
    }

    public static ScreenWarpModel Scaled(ScreenWarpModel warp, double targetScale)
    {
        double clamped = Math.Clamp(targetScale, 0.30, 1.30);
        double current = Math.Max(warp.AverageScale, 0.05);
        double ratio = clamped / current;
        var c = warp.Centroid;
        return (warp with
        {
            TlX = c.X + (warp.TlX - c.X) * ratio,
            TlY = c.Y + (warp.TlY - c.Y) * ratio,
            TrX = c.X + (warp.TrX - c.X) * ratio,
            TrY = c.Y + (warp.TrY - c.Y) * ratio,
            BrX = c.X + (warp.BrX - c.X) * ratio,
            BrY = c.Y + (warp.BrY - c.Y) * ratio,
            BlX = c.X + (warp.BlX - c.X) * ratio,
            BlY = c.Y + (warp.BlY - c.Y) * ratio
        }).Sanitized();
    }

    public static ScreenWarpModel Centered(ScreenWarpModel warp)
    {
        var c = warp.Centroid;
        double dx = 0.5 - c.X;
        double dy = 0.5 - c.Y;
        return (warp with
        {
            TlX = warp.TlX + dx,
            TlY = warp.TlY + dy,
            TrX = warp.TrX + dx,
            TrY = warp.TrY + dy,
            BrX = warp.BrX + dx,
            BrY = warp.BrY + dy,
            BlX = warp.BlX + dx,
            BlY = warp.BlY + dy
        }).Sanitized();
    }

    public static double SnapBlendWidth(double value, bool snapEnabled = true, double threshold = 0.012)
    {
        double clamped = Math.Clamp(value, 0.0, 0.5);
        if (!snapEnabled) return clamped;
        ReadOnlySpan<double> stops = [0.0, 0.05, 0.10, 0.15, 0.20, 0.25, 0.30, 0.35, 0.40, 0.50];
        return NearestTarget(clamped, stops, threshold) ?? clamped;
    }

    public static (ScreenWarpModel Warp, List<CanvasSnapGuide> Guides) AdjustLedCrop(
        ScreenWarpModel start,
        Size2D delta,
        WarpEdge? edge = null,
        WarpCorner? corner = null,
        bool snapEnabled = true,
        double threshold = 0.018)
    {
        const double minSize = 0.10;
        ReadOnlySpan<double> stops = [0.0, 0.25, 1.0 / 3.0, 0.5, 2.0 / 3.0, 0.75, 1.0];
        double left = start.LedCropX;
        double top = start.LedCropY;
        double right = start.LedCropX + start.LedCropW;
        double bottom = start.LedCropY + start.LedCropH;
        var guides = new List<CanvasSnapGuide>(2);

        double SnapAxisVal(double v, SnapAxis axis, ReadOnlySpan<double> sList)
        {
            if (snapEnabled && NearestTarget(v, sList, threshold) is double s)
            {
                guides.Add(new CanvasSnapGuide(axis, s));
                return s;
            }
            return v;
        }

        if (corner is WarpCorner c)
        {
            switch (c)
            {
                case WarpCorner.TopLeft:
                    left = Math.Clamp(SnapAxisVal(left + delta.Width, SnapAxis.Vertical, stops), 0.0, right - minSize);
                    top = Math.Clamp(SnapAxisVal(top + delta.Height, SnapAxis.Horizontal, stops), 0.0, bottom - minSize);
                    break;
                case WarpCorner.TopRight:
                    right = Math.Clamp(SnapAxisVal(right + delta.Width, SnapAxis.Vertical, stops), left + minSize, 1.0);
                    top = Math.Clamp(SnapAxisVal(top + delta.Height, SnapAxis.Horizontal, stops), 0.0, bottom - minSize);
                    break;
                case WarpCorner.BottomRight:
                    right = Math.Clamp(SnapAxisVal(right + delta.Width, SnapAxis.Vertical, stops), left + minSize, 1.0);
                    bottom = Math.Clamp(SnapAxisVal(bottom + delta.Height, SnapAxis.Horizontal, stops), top + minSize, 1.0);
                    break;
                case WarpCorner.BottomLeft:
                    left = Math.Clamp(SnapAxisVal(left + delta.Width, SnapAxis.Vertical, stops), 0.0, right - minSize);
                    bottom = Math.Clamp(SnapAxisVal(bottom + delta.Height, SnapAxis.Horizontal, stops), top + minSize, 1.0);
                    break;
            }
        }
        else if (edge is WarpEdge e)
        {
            switch (e)
            {
                case WarpEdge.Left:
                    left = Math.Clamp(SnapAxisVal(left + delta.Width, SnapAxis.Vertical, stops), 0.0, right - minSize);
                    break;
                case WarpEdge.Right:
                    right = Math.Clamp(SnapAxisVal(right + delta.Width, SnapAxis.Vertical, stops), left + minSize, 1.0);
                    break;
                case WarpEdge.Top:
                    top = Math.Clamp(SnapAxisVal(top + delta.Height, SnapAxis.Horizontal, stops), 0.0, bottom - minSize);
                    break;
                case WarpEdge.Bottom:
                    bottom = Math.Clamp(SnapAxisVal(bottom + delta.Height, SnapAxis.Horizontal, stops), top + minSize, 1.0);
                    break;
            }
        }
        else
        {
            double w = start.LedCropW;
            double h = start.LedCropH;
            double nx = Math.Clamp(left + delta.Width, 0.0, 1.0 - w);
            double ny = Math.Clamp(top + delta.Height, 0.0, 1.0 - h);

            if (snapEnabled)
            {
                double cx = nx + w * 0.5;
                if (Math.Abs(cx - 0.5) <= threshold)
                {
                    nx = 0.5 - w * 0.5;
                    guides.Add(new CanvasSnapGuide(SnapAxis.Vertical, 0.5));
                }
                else if (NearestTarget(nx, stops, threshold) is double sl && sl <= 1.0 - w)
                {
                    nx = sl;
                    guides.Add(new CanvasSnapGuide(SnapAxis.Vertical, sl));
                }
                else if (NearestTarget(nx + w, stops, threshold) is double sr && sr - w >= 0.0)
                {
                    nx = sr - w;
                    guides.Add(new CanvasSnapGuide(SnapAxis.Vertical, sr));
                }

                double cy = ny + h * 0.5;
                if (Math.Abs(cy - 0.5) <= threshold)
                {
                    ny = 0.5 - h * 0.5;
                    guides.Add(new CanvasSnapGuide(SnapAxis.Horizontal, 0.5));
                }
                else if (NearestTarget(ny, stops, threshold) is double st && st <= 1.0 - h)
                {
                    ny = st;
                    guides.Add(new CanvasSnapGuide(SnapAxis.Horizontal, st));
                }
                else if (NearestTarget(ny + h, stops, threshold) is double sb && sb - h >= 0.0)
                {
                    ny = sb - h;
                    guides.Add(new CanvasSnapGuide(SnapAxis.Horizontal, sb));
                }
            }
            left = nx;
            right = nx + w;
            top = ny;
            bottom = ny + h;
        }

        var next = (start with
        {
            LedCropX = left,
            LedCropY = top,
            LedCropW = Math.Max(minSize, right - left),
            LedCropH = Math.Max(minSize, bottom - top)
        }).Sanitized();
        return (next, guides);
    }

    private static double? NearestTarget(double value, ReadOnlySpan<double> targets, double threshold)
    {
        double? best = null;
        double bestDist = threshold;
        foreach (double t in targets)
        {
            double d = Math.Abs(value - t);
            if (d <= bestDist)
            {
                bestDist = d;
                best = t;
            }
        }
        return best;
    }
}

// MARK: - 3. Physical Windows Display Arrangement Math & Magnetic Snapping

public readonly record struct DisplayLayoutRect(uint Id, Rect2D Frame, bool IsPrimary);

public readonly record struct DisplaySnapGuide(SnapAxis Axis, double Coordinate);

public readonly record struct DisplayStageTransform(Rect2D WorldBounds, double Scale, Point2D CanvasOrigin)
{
    public Rect2D ToCanvas(Rect2D worldRect) => new(
        CanvasOrigin.X + (worldRect.Left - WorldBounds.Left) * Scale,
        CanvasOrigin.Y + (worldRect.Top - WorldBounds.Top) * Scale,
        worldRect.Width * Scale,
        worldRect.Height * Scale);

    public double ToCanvasX(double worldX) => CanvasOrigin.X + (worldX - WorldBounds.Left) * Scale;
    public double ToCanvasY(double worldY) => CanvasOrigin.Y + (worldY - WorldBounds.Top) * Scale;

    public Size2D WorldDelta(Size2D canvasDelta) =>
        Scale > 0.0001 ? new Size2D(canvasDelta.Width / Scale, canvasDelta.Height / Scale) : new Size2D(0, 0);
}

public static class DisplayArrangementMath
{
    public static (DisplayStageTransform Transform, Rect2D? GhostRect) FitTransform(
        IReadOnlyList<DisplayLayoutRect> rects,
        Size2D canvasSize,
        double padding = 24.0,
        bool includeGhostExternal = true)
    {
        var allFrames = new List<Rect2D>(rects.Count + 1);
        foreach (var r in rects) allFrames.Add(r.Frame);

        Rect2D? ghost = null;
        if (includeGhostExternal && rects.Count == 1)
        {
            var only = rects[0].Frame;
            double ghostH = Math.Max(only.Height * 0.92, 900.0);
            double ghostW = Math.Round(ghostH * 16.0 / 9.0);
            var gRect = new Rect2D(
                only.Right + Math.Max(80.0, only.Width * 0.06),
                only.MidY - ghostH * 0.5,
                ghostW,
                ghostH);
            ghost = gRect;
            allFrames.Add(gRect);
        }

        if (allFrames.Count == 0)
        {
            var fallback = new Rect2D(0, 0, 1920, 1080);
            double s = Math.Min(
                Math.Max(1.0, canvasSize.Width - padding * 2.0) / fallback.Width,
                Math.Max(1.0, canvasSize.Height - padding * 2.0) / fallback.Height);
            double ox = (canvasSize.Width - fallback.Width * s) * 0.5;
            double oy = (canvasSize.Height - fallback.Height * s) * 0.5;
            return (new DisplayStageTransform(fallback, s, new Point2D(ox, oy)), null);
        }

        var union = allFrames[0];
        for (int i = 1; i < allFrames.Count; ++i) union = union.Union(allFrames[i]);

        double marginX = Math.Max(union.Width * 0.14, 220.0);
        double marginY = Math.Max(union.Height * 0.22, 180.0);
        var worldBounds = union.InsetBy(-marginX, -marginY);

        double availW = Math.Max(1.0, canvasSize.Width - padding * 2.0);
        double availH = Math.Max(1.0, canvasSize.Height - padding * 2.0);
        double scale = Math.Min(availW / Math.Max(1.0, worldBounds.Width), availH / Math.Max(1.0, worldBounds.Height));

        double fittedW = worldBounds.Width * scale;
        double fittedH = worldBounds.Height * scale;
        var origin = new Point2D(
            (canvasSize.Width - fittedW) * 0.5,
            (canvasSize.Height - fittedH) * 0.5);
        return (new DisplayStageTransform(worldBounds, scale, origin), ghost);
    }

    public static (Point2D Origin, List<DisplaySnapGuide> Guides) SnapDisplayOrigin(
        uint movingId,
        Point2D proposedOrigin,
        IReadOnlyList<DisplayLayoutRect> rects,
        double threshold = 110.0)
    {
        DisplayLayoutRect? movingOpt = null;
        var others = new List<DisplayLayoutRect>(rects.Count);
        foreach (var r in rects)
        {
            if (r.Id == movingId) movingOpt = r;
            else others.Add(r);
        }
        if (movingOpt is not DisplayLayoutRect moving || others.Count == 0)
            return (proposedOrigin, new List<DisplaySnapGuide>());

        double w = moving.Frame.Width;
        double h = moving.Frame.Height;
        double x = proposedOrigin.X;
        double y = proposedOrigin.Y;
        var guides = new List<DisplaySnapGuide>(2);

        double bestXDist = threshold;
        double? snappedX = null;
        double? xGuideCoord = null;

        double bestYDist = threshold;
        double? snappedY = null;
        double? yGuideCoord = null;

        foreach (var other in others)
        {
            var of = other.Frame;
            ReadOnlySpan<(double OriginX, double GuideX)> xCandidates =
            [
                (of.Right, of.Right),
                (of.Left - w, of.Left),
                (of.Left, of.Left),
                (of.Right - w, of.Right),
                (of.MidX - w * 0.5, of.MidX)
            ];
            foreach (var c in xCandidates)
            {
                double d = Math.Abs(x - c.OriginX);
                if (d < bestXDist)
                {
                    bestXDist = d;
                    snappedX = c.OriginX;
                    xGuideCoord = c.GuideX;
                }
            }

            ReadOnlySpan<(double OriginY, double GuideY)> yCandidates =
            [
                (of.Bottom, of.Bottom),
                (of.Top - h, of.Top),
                (of.Top, of.Top),
                (of.Bottom - h, of.Bottom),
                (of.MidY - h * 0.5, of.MidY)
            ];
            foreach (var c in yCandidates)
            {
                double d = Math.Abs(y - c.OriginY);
                if (d < bestYDist)
                {
                    bestYDist = d;
                    snappedY = c.OriginY;
                    yGuideCoord = c.GuideY;
                }
            }
        }

        if (snappedX is double sx && xGuideCoord is double gx)
        {
            x = sx;
            guides.Add(new DisplaySnapGuide(SnapAxis.Vertical, gx));
        }
        if (snappedY is double sy && yGuideCoord is double gy)
        {
            y = sy;
            guides.Add(new DisplaySnapGuide(SnapAxis.Horizontal, gy));
        }

        return (new Point2D(Math.Round(x), Math.Round(y)), guides);
    }

    public static Point2D ResolveContactOrigin(
        uint movingId,
        Point2D proposedOrigin,
        IReadOnlyList<DisplayLayoutRect> rects)
    {
        DisplayLayoutRect? movingOpt = null;
        var others = new List<DisplayLayoutRect>(rects.Count);
        foreach (var r in rects)
        {
            if (r.Id == movingId) movingOpt = r;
            else others.Add(r);
        }
        if (movingOpt is not DisplayLayoutRect moving || others.Count == 0)
            return proposedOrigin;

        double propMidX = proposedOrigin.X + moving.Frame.Width * 0.5;
        double propMidY = proposedOrigin.Y + moving.Frame.Height * 0.5;
        var anchor = others.MinBy(o => double.Hypot(propMidX - o.Frame.MidX, propMidY - o.Frame.MidY));
        var af = anchor.Frame;
        var proposedRect = new Rect2D(proposedOrigin.X, proposedOrigin.Y, moving.Frame.Width, moving.Frame.Height);

        bool hasOverlap = others.Any(o => o.Frame.Intersects(proposedRect.InsetBy(1.0, 1.0)));
        bool isTouching = others.Any(o => o.Frame.InsetBy(-2.0, -2.0).Intersects(proposedRect));
        if (!hasOverlap && isTouching)
            return new Point2D(Math.Round(proposedOrigin.X), Math.Round(proposedOrigin.Y));

        double clampX = Math.Clamp(proposedOrigin.X, af.Left - moving.Frame.Width + 64.0, af.Right - 64.0);
        double clampY = Math.Clamp(proposedOrigin.Y, af.Top - moving.Frame.Height + 64.0, af.Bottom - 64.0);

        Point2D[] candidates =
        [
            new(af.Right, clampY),
            new(af.Left - moving.Frame.Width, clampY),
            new(clampX, af.Top - moving.Frame.Height),
            new(clampX, af.Bottom)
        ];

        var nonOverlapping = candidates
            .Where(c => !others.Any(o => o.Frame.Intersects(new Rect2D(c.X, c.Y, moving.Frame.Width, moving.Frame.Height).InsetBy(1.0, 1.0))))
            .ToList();

        var pool = nonOverlapping.Count > 0 ? nonOverlapping : candidates.ToList();
        var best = pool.MinBy(c => double.Hypot(c.X - proposedOrigin.X, c.Y - proposedOrigin.Y));
        return new Point2D(Math.Round(best.X), Math.Round(best.Y));
    }
}
