using System.Runtime.InteropServices;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Foundation;
using Rectangle = Microsoft.UI.Xaml.Shapes.Rectangle;

namespace SnipRecorder;

// Area is in desktop pixels. Screen is null when every screen was picked.
public record SnipResult(System.Drawing.Rectangle Area, Monitor? Screen, System.Drawing.Bitmap Image);

// Frozen screenshot with a floating option bar; drag to pick the area (Esc cancels).
public sealed class RegionOverlay : Window
{
    [StructLayout(LayoutKind.Sequential)] struct POINT { public int X, Y; }
    [DllImport("user32.dll")] static extern bool GetCursorPos(out POINT p);
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);

    bool _closed;

    static System.Drawing.Bitmap Capture(System.Drawing.Rectangle b)
    {
        var shot = new System.Drawing.Bitmap(b.Width, b.Height);
        using var g = System.Drawing.Graphics.FromImage(shot);
        g.CopyFromScreen(b.X, b.Y, 0, 0, b.Size);
        return shot;
    }

    // Covers every screen; the first pick (or Esc) closes them all.
    public static async Task<SnipResult?> SelectAsync()
    {
        // Take all screenshots before any overlay appears
        var shots = Monitors.All().Select(m => (Screen: m, Image: Capture(m.Bounds))).ToList();
        GetCursorPos(out var cursor);
        var active = shots.FindIndex(x => x.Screen.Bounds.Contains(cursor.X, cursor.Y));
        active = Math.Max(0, active);

        SnipResult All()
        {
            var desktop = Monitors.Desktop;
            var image = new System.Drawing.Bitmap(desktop.Width, desktop.Height);
            using var g = System.Drawing.Graphics.FromImage(image);
            foreach (var (m, shot) in shots) g.DrawImage(shot, m.Bounds.X - desktop.X, m.Bounds.Y - desktop.Y, m.Bounds.Width, m.Bounds.Height);
            return new(desktop, null, image);
        }

        var overlays = shots.Select(_ => new RegionOverlay()).ToList();
        var picks = new Task<SnipResult?>[shots.Count];
        // The screen under the mouse opens last so that it has keyboard focus
        foreach (var i in Enumerable.Range(0, shots.Count).OrderBy(i => i == active))
            picks[i] = overlays[i].Open(shots[i].Screen, shots[i].Image, i == active, shots.Count > 1 ? All : null);

        var result = await await Task.WhenAny(picks);
        foreach (var o in overlays) if (!o._closed) o.Close();
        foreach (var x in shots) x.Image.Dispose();
        return result;
    }

    Task<SnipResult?> Open(Monitor screen, System.Drawing.Bitmap shot, bool showBar, Func<SnipResult>? all_screens)
    {
        int w = screen.Bounds.Width, h = screen.Bounds.Height;
        var file = Path.Combine(Path.GetTempPath(), $"snip_bg_{Guid.NewGuid():N}.png");
        shot.Save(file);

        var result = new TaskCompletionSource<SnipResult?>();
        void Finish(int x, int y, int rw, int rh)
        {
            // H.264 needs even dimensions
            if (Settings.Video) { rw &= ~1; rh &= ~1; }
            var area = System.Drawing.Rectangle.Intersect(new(x, y, rw, rh), new(0, 0, w, h));
            var image = shot.Clone(area, shot.PixelFormat);
            area.Offset(screen.Bounds.Location);
            result.TrySetResult(new(area, screen, image));
            Close();
        }

        // Like Snipping Tool: the screen is dimmed, the selection stays clear and has a visible border.
        var all = new RectangleGeometry();
        var hole = new RectangleGeometry();
        var mask = new GeometryGroup { FillRule = FillRule.EvenOdd };
        mask.Children.Add(all);
        mask.Children.Add(hole);
        var dim = new Microsoft.UI.Xaml.Shapes.Path { Data = mask, Fill = new SolidColorBrush(Windows.UI.Color.FromArgb(120, 0, 0, 0)) };
        var edge = new Rectangle { Stroke = new SolidColorBrush(Microsoft.UI.Colors.White), StrokeThickness = 1, Visibility = Visibility.Collapsed };
        var box = new Rectangle { Stroke = Ui.Accent, StrokeThickness = 3, Visibility = Visibility.Collapsed };
        var canvas = new Canvas { Background = new SolidColorBrush(Microsoft.UI.Colors.Transparent) };
        canvas.Children.Add(dim);
        canvas.Children.Add(box);
        canvas.Children.Add(edge);
        canvas.SizeChanged += (_, e) => all.Rect = new Rect(0, 0, e.NewSize.Width, e.NewSize.Height);

        var video = Ui.Row(
            Ui.Choice(new[] { "30 fps", "60 fps" }, Settings.Fps == 60 ? 1 : 0, i => Settings.Fps = i == 1 ? 60 : 30),
            Ui.Choice(Settings.Presets, Settings.Quality, i => Settings.Quality = i));
        video.Visibility = Settings.Video ? Visibility.Visible : Visibility.Collapsed;
        var bar = new Border
        {
            Background = Ui.Container, BorderBrush = Ui.Outline, BorderThickness = new(1),
            CornerRadius = new(32), Padding = new(12), Margin = new(0, 24, 0, 0),
            HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Top,
            Child = Ui.Row(
                Ui.Choice(new[] { "Screenshot", "Video" }, Settings.Video ? 1 : 0, i =>
                {
                    Settings.Video = i == 1;
                    video.Visibility = i == 1 ? Visibility.Visible : Visibility.Collapsed;
                }),
                video, Ui.Pill("Full screen", () => Finish(0, 0, w, h)))
        };
        var items = (StackPanel)bar.Child;
        if (all_screens != null)
            items.Children.Add(Ui.Pill("All screens", () => { result.TrySetResult(all_screens()); Close(); }));
        items.Children.Add(Ui.Pill("✕", Close));
        bar.Visibility = showBar ? Visibility.Visible : Visibility.Collapsed;

        var root = new Grid { RequestedTheme = ElementTheme.Dark };
        root.Children.Add(new Image { Source = new BitmapImage(new Uri(file)), Stretch = Stretch.Fill });
        root.Children.Add(canvas);
        root.Children.Add(bar);
        var esc = new KeyboardAccelerator { Key = Windows.System.VirtualKey.Escape };
        esc.Invoked += (_, e) => { e.Handled = true; Close(); };
        root.KeyboardAccelerators.Add(esc);
        root.KeyboardAcceleratorPlacementMode = KeyboardAcceleratorPlacementMode.Hidden;
        Content = root;

        Point? start = null;
        canvas.PointerPressed += (_, e) =>
        {
            start = e.GetCurrentPoint(canvas).Position;
            canvas.CapturePointer(e.Pointer);
        };
        canvas.PointerMoved += (_, e) =>
        {
            if (start is not Point a) return;
            var r = new Rect(a, e.GetCurrentPoint(canvas).Position);
            hole.Rect = r;
            void Place(Rectangle shape, double grow)
            {
                Canvas.SetLeft(shape, r.X - grow);
                Canvas.SetTop(shape, r.Y - grow);
                shape.Width = r.Width + grow * 2;
                shape.Height = r.Height + grow * 2;
                shape.Visibility = Visibility.Visible;
            }
            Place(box, 3);  // accent border just outside the selection
            Place(edge, 4); // thin white line so it shows on any background
        };
        canvas.PointerReleased += (_, e) =>
        {
            if (start is not Point a) return;
            start = null;
            var r = new Rect(a, e.GetCurrentPoint(canvas).Position);
            double s = canvas.XamlRoot.RasterizationScale;
            if (r.Width * s >= 64 && r.Height * s >= 64)
                Finish((int)(r.X * s), (int)(r.Y * s), (int)(r.Width * s), (int)(r.Height * s));
            else
            {
                hole.Rect = new Rect(0, 0, 0, 0);
                box.Visibility = edge.Visibility = Visibility.Collapsed;
            }
        };
        Closed += (_, _) => { _closed = true; result.TrySetResult(null); };

        AppWindow.Move(new Windows.Graphics.PointInt32(screen.Bounds.X, screen.Bounds.Y));
        AppWindow.SetPresenter(AppWindowPresenterKind.FullScreen);
        Activate();
        SetForegroundWindow(WinRT.Interop.WindowNative.GetWindowHandle(this));
        return result.Task;
    }
}
