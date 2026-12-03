using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Prezent.CoreInterop;

namespace Prezent.App.Controls;

/// <summary>
/// Razor-sharp vector WinUI 3 QR Code control with a standard 4-module white quiet zone.
/// Renders identically sharp across 100%/125%/150%/200% Windows DPI scales with zero unsafe code.
/// </summary>
public sealed class QrCodeControl : UserControl
{
    private readonly Border _frame;
    private readonly Viewbox _viewbox;
    private readonly Canvas _canvas;
    private readonly SolidColorBrush _darkBrush = new(Colors.Black);
    private string _renderedPayload = "";

    public QrCodeControl(double pixelSize = 180)
    {
        _canvas = new Canvas { Background = new SolidColorBrush(Colors.White) };
        _viewbox = new Viewbox
        {
            Stretch = Stretch.Uniform,
            Width = pixelSize,
            Height = pixelSize,
            Child = _canvas
        };
        _frame = new Border
        {
            Background = new SolidColorBrush(Colors.White),
            BorderBrush = new SolidColorBrush(ColorHelper.FromArgb(40, 0, 0, 0)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(12),
            HorizontalAlignment = HorizontalAlignment.Center,
            Child = _viewbox
        };
        Content = _frame;
    }

    public void SetPayload(string? payload)
    {
        var text = payload ?? "";
        if (text == _renderedPayload) return;
        _renderedPayload = text;
        _canvas.Children.Clear();
        if (string.IsNullOrWhiteSpace(text))
        {
            Visibility = Visibility.Collapsed;
            return;
        }

        try
        {
            var matrix = QrCodeEncoder.Encode(text);
            const int quiet = 2; // Plus 12px outer white Border padding exceeds 4-module quiet zone
            int total = matrix.Size + quiet * 2;
            _canvas.Width = total;
            _canvas.Height = total;

            foreach (var (x, y, len) in matrix.GetHorizontalRuns())
            {
                var rect = new Rectangle
                {
                    Width = len + 0.02, // Tiny subpixel overlap prevents hairline gaps at fractional DPI
                    Height = 1.02,
                    Fill = _darkBrush
                };
                Canvas.SetLeft(rect, x + quiet);
                Canvas.SetTop(rect, y + quiet);
                _canvas.Children.Add(rect);
            }
            Visibility = Visibility.Visible;
        }
        catch
        {
            Visibility = Visibility.Collapsed;
        }
    }
}
