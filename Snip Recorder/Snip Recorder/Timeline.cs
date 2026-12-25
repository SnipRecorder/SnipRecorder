using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Media.Editing;
using Windows.Storage;
using Rectangle = Microsoft.UI.Xaml.Shapes.Rectangle;

namespace SnipRecorder;

// Video editor timeline: filmstrip, two trim handles and a playhead.
public sealed class Timeline : StackPanel
{
    const double Handle = 14, Track = 64;
    const int Frames = 10;

    readonly Grid _strip = new() { Margin = new(Handle, 3, Handle, 3), Background = Ui.High };
    readonly Canvas _layer = new() { Background = new SolidColorBrush(Microsoft.UI.Colors.Transparent) };
    readonly Rectangle _dimLeft = Dim(), _dimRight = Dim();
    readonly Rectangle _selection = new() { Stroke = Ui.Accent, StrokeThickness = 3, Height = Track };
    readonly Border _left = Grip(new(12, 0, 0, 12)), _right = Grip(new(0, 12, 12, 0));
    readonly Rectangle _head = new() { Width = 2, Height = Track, Fill = Ui.OnSurface };
    readonly TextBlock _times = Ui.Text("", 12, true);
    double _duration, _position;
    int _drag; // 0 none, 1 start, 2 end, 3 playhead
    int _load;

    public double Start { get; private set; }
    public double End { get; private set; }
    public double Position { get => _position; set { _position = Math.Clamp(value, 0, _duration); Draw(); } }
    public event Action<double>? Seek;

    public Timeline()
    {
        Spacing = 6;
        for (int i = 0; i < Frames; i++) _strip.ColumnDefinitions.Add(new ColumnDefinition());
        foreach (var e in new UIElement[] { _dimLeft, _dimRight, _selection, _head, _left, _right })
        {
            e.IsHitTestVisible = false; // the layer handles all pointer input
            _layer.Children.Add(e);
        }
        var track = new Grid { Height = Track };
        track.Children.Add(_strip);
        track.Children.Add(_layer);
        Children.Add(track);
        Children.Add(_times);

        _layer.SizeChanged += (_, _) => Draw();
        _layer.PointerPressed += (_, e) =>
        {
            double x = e.GetCurrentPoint(_layer).Position.X;
            // Each handle is grabbed from its outer side; anywhere else moves the playhead
            _drag = x >= X(Start) - Handle - 4 && x <= X(Start) + 4 ? 1
                  : x >= X(End) - 4 && x <= X(End) + Handle + 4 ? 2 : 3;
            _layer.CapturePointer(e.Pointer);
            Move(x);
        };
        _layer.PointerMoved += (_, e) => { if (_drag != 0) Move(e.GetCurrentPoint(_layer).Position.X); };
        _layer.PointerReleased += (_, e) => { _drag = 0; _layer.ReleasePointerCapture(e.Pointer); };
        _layer.PointerCaptureLost += (_, _) => _drag = 0;
    }

    static Rectangle Dim() => new() { Height = Track - 6, Fill = new SolidColorBrush(Windows.UI.Color.FromArgb(170, 14, 15, 20)) };

    static Border Grip(CornerRadius corners) => new()
    {
        Width = Handle, Height = Track, Background = Ui.Accent, CornerRadius = corners,
        Child = new Rectangle
        {
            Width = 4, Height = 22, RadiusX = 2, RadiusY = 2, Fill = Ui.OnAccent,
            HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center
        }
    };

    double Usable => Math.Max(1, _layer.ActualWidth - Handle * 2);
    double X(double t) => Handle + (_duration > 0 ? t / _duration : 0) * Usable;

    void Move(double x)
    {
        double t = Math.Clamp((x - Handle) / Usable, 0, 1) * _duration;
        // The pointer is on the outer side of a handle, so offset by half a handle
        double half = Handle / 2 / Usable * _duration;
        if (_drag == 1) { SetStart(t + half); Seek?.Invoke(Start); }
        else if (_drag == 2) { SetEnd(t - half); Seek?.Invoke(End); }
        else Seek?.Invoke(t);
    }

    double MinLength => Math.Min(0.5, _duration);
    public void SetStart(double t) { Start = Math.Clamp(t, 0, Math.Max(0, End - MinLength)); Draw(); }
    public void SetEnd(double t) { End = Math.Clamp(t, Math.Min(_duration, Start + MinLength), _duration); Draw(); }
    public void ResetTrim() { Start = 0; End = _duration; Draw(); }

    void Draw()
    {
        double a = X(Start), b = X(End);
        Canvas.SetLeft(_dimLeft, Handle);
        Canvas.SetTop(_dimLeft, 3);
        _dimLeft.Width = Math.Max(0, a - Handle);
        Canvas.SetLeft(_dimRight, b);
        Canvas.SetTop(_dimRight, 3);
        _dimRight.Width = Math.Max(0, Handle + Usable - b);
        Canvas.SetLeft(_selection, a);
        _selection.Width = Math.Max(0, b - a);
        Canvas.SetLeft(_left, a - Handle);
        Canvas.SetLeft(_right, b);
        Canvas.SetLeft(_head, X(_position) - 1);
        _times.Text = $"{Time(_position)}    Start {Time(Start)}    End {Time(End)}    Length {Time(End - Start)}";
    }

    static string Time(double s) => TimeSpan.FromSeconds(Math.Max(0, s)).ToString(@"mm\:ss\.f");

    public async Task LoadAsync(StorageFile video, TimeSpan duration)
    {
        int load = ++_load; // a newer recording cancels this one
        _duration = duration.TotalSeconds;
        _position = 0;
        ResetTrim();
        _strip.Children.Clear();
        try
        {
            var composition = new MediaComposition();
            composition.Clips.Add(await MediaClip.CreateFromFileAsync(video));
            var times = Enumerable.Range(0, Frames).Select(i => TimeSpan.FromSeconds(_duration * (i + 0.5) / Frames)).ToList();
            var thumbs = await composition.GetThumbnailsAsync(times, 160, 0, VideoFramePrecision.NearestFrame);
            for (int i = 0; i < thumbs.Count; i++)
            {
                var bitmap = new BitmapImage();
                await bitmap.SetSourceAsync(thumbs[i]);
                if (load != _load) return;
                var image = new Image { Source = bitmap, Stretch = Stretch.UniformToFill };
                Grid.SetColumn(image, i);
                _strip.Children.Add(image);
            }
        }
        catch { /* no thumbnails: the timeline still trims */ }
    }
}
