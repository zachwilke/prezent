using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;

namespace Prezent.App.Shells;

/// <summary>
/// Zero-dependency native WinUI 3 Grid splitter helper for resizing every workspace section
/// (Columns and Rows) with Prism Cyan hover glow and double-tap-to-reset.
/// </summary>
internal static class PanelSplitterHelper
{
    private static readonly SolidColorBrush IdleBrush = new(ColorHelper.FromArgb(40, 148, 163, 184));
    private static readonly SolidColorBrush ActiveBrush = new(ColorHelper.FromArgb(255, 34, 211, 238));

    public static void AttachColumnSplitter(
        Border handle,
        ColumnDefinition targetColumn,
        double minWidth,
        double maxWidth,
        double defaultWidth,
        bool inverted = false,
        UIElement? referenceFrame = null)
    {
        bool dragging = false;
        double startX = 0;
        double startW = defaultWidth;
        handle.Background = IdleBrush;

        handle.PointerEntered += (_, _) => handle.Background = ActiveBrush;
        handle.PointerExited += (_, _) => { if (!dragging) handle.Background = IdleBrush; };
        handle.DoubleTapped += (_, _) => targetColumn.Width = new GridLength(defaultWidth, GridUnitType.Pixel);

        handle.PointerPressed += (_, e) =>
        {
            dragging = true;
            startX = e.GetCurrentPoint(referenceFrame).Position.X;
            startW = targetColumn.ActualWidth > 0 ? targetColumn.ActualWidth : defaultWidth;
            handle.CapturePointer(e.Pointer);
            handle.Background = ActiveBrush;
            e.Handled = true;
        };

        handle.PointerMoved += (_, e) =>
        {
            if (!dragging) return;
            double dx = e.GetCurrentPoint(referenceFrame).Position.X - startX;
            double next = Math.Clamp(startW + (inverted ? -dx : dx), minWidth, maxWidth);
            targetColumn.Width = new GridLength(next, GridUnitType.Pixel);
            e.Handled = true;
        };

        void EndDrag(PointerRoutedEventArgs e)
        {
            if (!dragging) return;
            dragging = false;
            handle.ReleasePointerCapture(e.Pointer);
            handle.Background = IdleBrush;
        }

        handle.PointerReleased += (_, e) => EndDrag(e);
        handle.PointerCanceled += (_, e) => EndDrag(e);
        handle.PointerCaptureLost += (_, _) => { dragging = false; handle.Background = IdleBrush; };
    }

    public static void AttachRowSplitter(
        Border handle,
        RowDefinition targetRow,
        double minHeight,
        double maxHeight,
        double defaultHeight,
        bool inverted = false,
        UIElement? referenceFrame = null)
    {
        bool dragging = false;
        double startY = 0;
        double startH = defaultHeight;
        handle.Background = IdleBrush;

        handle.PointerEntered += (_, _) => handle.Background = ActiveBrush;
        handle.PointerExited += (_, _) => { if (!dragging) handle.Background = IdleBrush; };
        handle.DoubleTapped += (_, _) => targetRow.Height = new GridLength(defaultHeight, GridUnitType.Pixel);

        handle.PointerPressed += (_, e) =>
        {
            dragging = true;
            startY = e.GetCurrentPoint(referenceFrame).Position.Y;
            startH = targetRow.ActualHeight > 0 ? targetRow.ActualHeight : defaultHeight;
            handle.CapturePointer(e.Pointer);
            handle.Background = ActiveBrush;
            e.Handled = true;
        };

        handle.PointerMoved += (_, e) =>
        {
            if (!dragging) return;
            double dy = e.GetCurrentPoint(referenceFrame).Position.Y - startY;
            double next = Math.Clamp(startH + (inverted ? -dy : dy), minHeight, maxHeight);
            targetRow.Height = new GridLength(next, GridUnitType.Pixel);
            e.Handled = true;
        };

        void EndDrag(PointerRoutedEventArgs e)
        {
            if (!dragging) return;
            dragging = false;
            handle.ReleasePointerCapture(e.Pointer);
            handle.Background = IdleBrush;
        }

        handle.PointerReleased += (_, e) => EndDrag(e);
        handle.PointerCanceled += (_, e) => EndDrag(e);
        handle.PointerCaptureLost += (_, _) => { dragging = false; handle.Background = IdleBrush; };
    }
}
