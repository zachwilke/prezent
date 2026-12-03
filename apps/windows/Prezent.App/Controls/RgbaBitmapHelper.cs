using System.Runtime.InteropServices.WindowsRuntime;
using Microsoft.UI.Xaml.Media.Imaging;

namespace Prezent.App.Controls;

/// <summary>
/// Safe (non-unsafe) RGBA8 -> BGRA8 uploader for WinUI 3 WriteableBitmap previews.
/// </summary>
public static class RgbaBitmapHelper
{
    public static bool UploadRgba(WriteableBitmap bitmap, byte[]? rgba, int width, int height)
    {
        int expected = width * height * 4;
        if (rgba is null || rgba.Length != expected) return false;

        var bgra = new byte[expected];
        for (int i = 0; i < expected; i += 4)
        {
            bgra[i + 0] = rgba[i + 2];
            bgra[i + 1] = rgba[i + 1];
            bgra[i + 2] = rgba[i + 0];
            bgra[i + 3] = rgba[i + 3];
        }

        using var stream = bitmap.PixelBuffer.AsStream();
        stream.Position = 0;
        stream.Write(bgra, 0, bgra.Length);
        bitmap.Invalidate();
        return true;
    }
}
