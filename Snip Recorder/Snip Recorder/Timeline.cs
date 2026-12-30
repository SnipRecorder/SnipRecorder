using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Media.Editing;
using Windows.Storage;
using Rectangle = Microsoft.UI.Xaml.Shapes.Rectangle;
using Ellipse = Microsoft.UI.Xaml.Shapes.Ellipse;
using Polygon = Microsoft.UI.Xaml.Shapes.Polygon;
using Point = Windows.Foundation.Point;

namespace SnipRecorder;

// One piece of an added audio file. From/To are seconds in the file, At is seconds on the timeline.
public sealed record Clip(string Path, double Song)
{
    public double From, To, At, FadeIn, FadeOut;
    public float[] Wave = Array.Empty<float>(); // loudness, 50 values a second
    public double Length => To - From;
    public double End => At + Length;
}

// Two track editor timeline in output seconds: cut video closes up, audio clips move freely.
public sealed class Timeline : StackPanel
{
    const double Pad = 12, Top = 22, Track = 64, Audio = Top + Track + 8, Lane = 54, Knob = 12;
    enum Grab { None, Head, Left, Right, Move, FadeIn, FadeOut }

    readonly Canvas _shapes = new() { IsHitTestVisible = false };
    readonly Canvas _layer = new() { Background = new SolidColorBrush(Microsoft.UI.Colors.Transparent) };
    readonly Rectangle _line = new() { Width = 2, Height = Audio + Lane, Fill = Ui.OnSurface, IsHitTestVisible = false };
    readonly Grid _track = new() { Height = Audio + Lane, HorizontalAlignment = HorizontalAlignment.Left };
    readonly ScrollViewer _scroll = new()
    {
        HorizontalScrollBarVisibility = ScrollBarVisibility.Auto, HorizontalScrollMode = ScrollMode.Auto,
        VerticalScrollMode = ScrollMode.Disabled, VerticalScrollBarVisibility = ScrollBarVisibility.Disabled, Padding = new(0, 0, 0, 14)
    };
    readonly TextBlock _times = Ui.Text("", 12, true);
    readonly List<(double A, double B)> _video = new(); // source seconds, in order
    readonly List<Clip> _audio = new();
    readonly Stack<((double A, double B)[] Video, Clip[] Audio)> _undo = new();
    readonly List<BitmapImage> _thumbs = new();
    float[] _sound = Array.Empty<float>();
    double _duration, _head, _speed = 1, _zoom = 1, _pps = 1, _pressX;
    int _selVideo, _load;
    Clip? _sel, _old; // selected audio clip (null: video is selected), and its values when the drag began
    (double A, double B) _oldPiece;
    Grab _drag;

    public double FadeIn { get; private set; }
    public double FadeOut { get; private set; }
    public event Action<double>? Seek; // source seconds
    public event Action? Changed;
    public List<(double A, double B)> Pieces => _video.ToList();
    public double Length => _video.Sum(p => p.B - p.A) / _speed;
    public double Speed { get => _speed; set { _speed = value; Refresh(); } }
    public double Zoom { set { _zoom = value; Draw(); } }
    // Playhead, in source seconds
    public double Position { get => ToSource(_head); set { _head = ToOutput(value); DrawHead(); } }
    public List<Clip> AudioClips => _audio.Where(c => c.At < Length).Select(c => c with { }).ToList();
    public Clip? AudioAt(double output) => _audio.FirstOrDefault(c => output >= c.At && output < c.End);

    public double ToOutput(double source) => _video.Sum(p => Math.Clamp(source - p.A, 0, p.B - p.A)) / _speed;
    double ToSource(double output)
    {
        double left = output * _speed;
        foreach (var (a, b) in _video)
        {
            if (left < b - a) return a + left;
            left -= b - a;
        }
        return _video.Count > 0 ? _video[^1].B : 0;
    }
    double StartOf(int i) => _video.Take(i).Sum(p => p.B - p.A) / _speed;
    double X(double t) => Pad + t * _pps;

    public Timeline()
    {
        _layer.Children.Add(_line);
        _track.Children.Add(_shapes);
        _track.Children.Add(_layer);
        _scroll.Content = _track;
        Children.Add(_scroll);
        Children.Add(_times);
        _scroll.SizeChanged += (_, _) => Draw();
        _scroll.ViewChanged += (_, _) => { if (_drag == Grab.None) Draw(); };
        _layer.PointerPressed += (_, e) =>
        {
            var p = e.GetCurrentPoint(_layer).Position;
            Press(p.X, p.Y);
            _layer.CapturePointer(e.Pointer);
        };
        _layer.PointerMoved += (_, e) => { if (_drag != Grab.None) Move(e.GetCurrentPoint(_layer).Position.X); };
        _layer.PointerReleased += (_, e) => { Release(); _layer.ReleasePointerCapture(e.Pointer); };
        _layer.PointerCaptureLost += (_, _) => Release();
    }

    void Press(double x, double y)
    {
        _pressX = x;
        _drag = Grab.Head;
        bool top = y < Audio ? y <= Top + 18 : y <= Audio + 18;
        bool Near(double t) => Math.Abs(x - X(t)) <= Knob;
        if (y >= Audio)
        {
            var c = _audio.FirstOrDefault(k => x >= X(k.At) - 6 && x <= X(k.End) + 6);
            if (c != null)
            {
                _sel = c;
                _drag = top && Near(c.At + c.FadeIn) ? Grab.FadeIn : top && Near(c.End - c.FadeOut) ? Grab.FadeOut
                      : Near(c.At) ? Grab.Left : Near(c.End) ? Grab.Right : Grab.Move;
                Remember();
                _old = c with { };
            }
        }
        else if (y >= Top)
        {
            _sel = null;
            if (top && Near(FadeIn)) _drag = Grab.FadeIn;
            else if (top && Near(Length - FadeOut)) _drag = Grab.FadeOut;
            else
                for (int i = 0; i < _video.Count; i++)
                {
                    double a = X(StartOf(i)), b = X(StartOf(i + 1));
                    if (x < a || x > b) continue;
                    _selVideo = i;
                    _drag = x - a <= Knob ? Grab.Left : b - x <= Knob ? Grab.Right : Grab.Head;
                    if (_drag != Grab.Head) { Remember(); _oldPiece = _video[i]; }
                    break;
                }
        }
        if (_drag is Grab.Head or Grab.Move) Move(x);
        Draw();
    }

    void Move(double x)
    {
        double t = Math.Max(0, (x - Pad) / _pps), delta = (x - _pressX) / _pps;
        if (_drag == Grab.Head)
        {
            _head = Math.Min(t, Length);
            Seek?.Invoke(ToSource(_head));
            DrawHead();
            return;
        }
        if (_sel is { } c && _old is { } o)
        {
            if (_drag == Grab.Move) c.At = Math.Max(0, o.At + delta);
            else if (_drag == Grab.Right) c.To = Math.Clamp(o.To + delta, Math.Min(c.Song, c.From + 0.2), c.Song);
            else if (_drag == Grab.Left)
            {
                double d = Math.Clamp(delta, Math.Max(-o.From, -o.At), Math.Max(0, o.Length - 0.2));
                c.From = o.From + d;
                c.At = o.At + d;
            }
            else if (_drag == Grab.FadeIn) c.FadeIn = Math.Clamp(t - c.At, 0, Math.Max(0, c.Length - c.FadeOut));
            else c.FadeOut = Math.Clamp(c.End - t, 0, Math.Max(0, c.Length - c.FadeIn));
        }
        else if (_drag == Grab.FadeIn) FadeIn = Math.Clamp(t, 0, Math.Max(0, Length - FadeOut));
        else if (_drag == Grab.FadeOut) FadeOut = Math.Clamp(Length - t, 0, Math.Max(0, Length - FadeIn));
        else
        {
            var (a, b) = _oldPiece;
            if (_drag == Grab.Left)
            {
                double min = _selVideo > 0 ? _video[_selVideo - 1].B : 0;
                a = Math.Clamp(a + delta * _speed, min, Math.Max(min, b - 0.2));
            }
            else
            {
                double max = _selVideo < _video.Count - 1 ? _video[_selVideo + 1].A : _duration;
                b = Math.Clamp(b + delta * _speed, Math.Min(max, a + 0.2), max);
            }
            _video[_selVideo] = (a, b);
            Seek?.Invoke(_drag == Grab.Left ? a : Math.Max(a, b - 0.05));
        }
        Draw();
    }

    void Release()
    {
        if (_drag == Grab.None) return;
        _drag = Grab.None;
        Settle();
        // A click that changed nothing is not an undo step
        if (_undo.TryPeek(out var last) && last.Video.SequenceEqual(_video) && last.Audio.SequenceEqual(_audio)) _undo.Pop();
        Refresh();
    }

    // Audio clips share one track: a clip dropped onto another slides after it
    void Settle()
    {
        _audio.Sort((a, b) => a.At.CompareTo(b.At));
        for (int i = 1; i < _audio.Count; i++) _audio[i].At = Math.Max(_audio[i].At, _audio[i - 1].End);
    }

    void Remember() => _undo.Push((_video.ToArray(), _audio.Select(c => c with { }).ToArray()));

    public void Split()
    {
        if (_sel is { } c)
        {
            double cut = c.From + _head - c.At;
            if (cut < c.From + 0.1 || cut > c.To - 0.1) return;
            Remember();
            var right = c with { };
            right.From = cut;
            right.At = _head;
            right.FadeIn = 0;
            c.To = cut;
            c.FadeOut = 0;
            _audio.Insert(_audio.IndexOf(c) + 1, right);
        }
        else
        {
            double s = ToSource(_head);
            int i = _video.FindIndex(p => s > p.A + 0.1 && s < p.B - 0.1);
            if (i < 0) return;
            Remember();
            var (a, b) = _video[i];
            _video[i] = (a, s);
            _video.Insert(i + 1, (s, b));
            _selVideo = i + 1;
        }
        Refresh();
    }

    // Removes the selected clip
    public void Delete()
    {
        if (_sel != null) { Remember(); _audio.Remove(_sel); _sel = null; }
        else if (_video.Count > 1 && _selVideo < _video.Count)
        {
            Remember();
            _video.RemoveAt(_selVideo);
            _selVideo = Math.Max(0, _selVideo - 1);
        }
        Refresh();
        Seek?.Invoke(ToSource(_head));
    }

    public void Undo()
    {
        if (!_undo.TryPop(out var state)) return;
        _video.Clear();
        _video.AddRange(state.Video);
        _audio.Clear();
        _audio.AddRange(state.Audio);
        _sel = null;
        _selVideo = 0;
        Refresh();
    }

    public void Reset()
    {
        Remember();
        _video.Clear();
        _video.Add((0, _duration));
        _audio.Clear();
        _sel = null;
        _selVideo = 0;
        FadeIn = FadeOut = 0;
        Refresh();
    }

    public async void AddAudio(string path, double song)
    {
        Remember();
        var clip = new Clip(path, song) { To = song, At = _audio.Count > 0 ? _audio.Max(c => c.End) : 0 };
        _audio.Add(clip);
        _sel = clip;
        Refresh();
        var wave = await Task.Run(() => Peaks(path));
        foreach (var c in _audio.Where(c => c.Path == path)) c.Wave = wave;
        Draw();
    }

    static float[] Peaks(string path)
    {
        var peaks = new List<float>();
        try
        {
            using var reader = new NAudio.Wave.MediaFoundationReader(path);
            var samples = NAudio.Wave.WaveExtensionMethods.ToSampleProvider(reader);
            var block = new float[samples.WaveFormat.SampleRate / 50 * samples.WaveFormat.Channels];
            int read;
            while ((read = samples.Read(block, 0, block.Length)) > 0)
            {
                float max = 0;
                for (int i = 0; i < read; i++) max = Math.Max(max, Math.Abs(block[i]));
                peaks.Add(Math.Min(1, max));
            }
        }
        catch { /* no sound: no waveform */ }
        return peaks.ToArray();
    }

    void Refresh()
    {
        _head = Math.Min(_head, Length);
        FadeIn = Math.Min(FadeIn, Length);
        FadeOut = Math.Min(FadeOut, Length - FadeIn);
        foreach (var c in _audio)
        {
            c.FadeIn = Math.Min(c.FadeIn, c.Length);
            c.FadeOut = Math.Min(c.FadeOut, c.Length - c.FadeIn);
        }
        Draw();
        Changed?.Invoke();
    }

    void Add(UIElement e, double x, double y)
    {
        Canvas.SetLeft(e, x);
        Canvas.SetTop(e, y);
        _shapes.Children.Add(e);
    }

    void Box(double x, double y, double w, double h, Brush? fill, Brush? stroke = null) =>
        Add(new Rectangle { Width = Math.Max(0, w), Height = h, Fill = fill, Stroke = stroke, StrokeThickness = 2, RadiusX = 10, RadiusY = 10 }, x, y);

    bool Visible(double x) => x > _scroll.HorizontalOffset - 100 && x < _scroll.HorizontalOffset + _scroll.ActualWidth + 100;

    void Wave(float[] peaks, double left, double right, double middle, double half, Func<double, double> time)
    {
        var shape = new Polygon { Fill = Ui.OnSurface, Opacity = 0.6 };
        var lower = new List<Point>();
        for (double x = left + 2; x <= right - 2; x += 3)
        {
            if (!Visible(x)) continue;
            int i = (int)(time((x - Pad) / _pps) * 50);
            double h = Math.Max(0.5, (i >= 0 && i < peaks.Length ? peaks[i] : 0) * half);
            shape.Points.Add(new Point(x, middle - h));
            lower.Add(new Point(x, middle + h));
        }
        for (int i = lower.Count - 1; i >= 0; i--) shape.Points.Add(lower[i]);
        Add(shape, 0, 0);
    }

    void Fade(double edge, double knob, double y, double h)
    {
        var ramp = new Polygon { Fill = new SolidColorBrush(Windows.UI.Color.FromArgb(150, 0, 0, 0)) };
        foreach (var p in new[] { new Point(edge, y), new Point(knob, y), new Point(edge, y + h) }) ramp.Points.Add(p);
        Add(ramp, 0, 0);
        Add(new Ellipse { Width = Knob, Height = Knob, Fill = Ui.OnSurface, Stroke = Ui.OnAccent, StrokeThickness = 2 }, knob - Knob / 2, y);
    }

    void Draw()
    {
        _shapes.Children.Clear();
        if (_scroll.ActualWidth <= Pad * 2) return;
        // Scale holds still while dragging
        if (_drag == Grab.None)
        {
            double span = Math.Max(1, Math.Max(Length, _audio.Count > 0 ? _audio.Max(c => c.End) : 0));
            _pps = (_scroll.ActualWidth - Pad * 2) / span * _zoom;
            _track.Width = X(span) + Pad;
        }
        double[] steps = { 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300 };
        double step = steps.FirstOrDefault(v => v * _pps >= 70, 600);
        for (double t = 0; X(t) <= _track.Width; t += step)
        {
            if (!Visible(X(t))) continue;
            Box(X(t), Top - 7, 1, 5, Ui.OnSurface);
            Add(Ui.Text(Time(t), 10, true), X(t) + 3, 0);
        }

        Box(Pad, Audio, _track.Width - Pad * 2, Lane, Ui.High);
        if (_audio.Count == 0) Add(Ui.Text("Audio track: drop a file here or press Add audio", 12, true), Pad + 12, Audio + 18);

        for (int i = 0; i < _video.Count; i++)
        {
            var (a, b) = _video[i];
            double left = X(StartOf(i)), right = X(StartOf(i + 1));
            Box(left, Top, right - left, Track, Ui.High);
            for (double x = left; x < right && _thumbs.Count > 0; x += 96)
            {
                if (!Visible(x)) continue;
                double source = a + (x - left) / _pps * _speed;
                int n = Math.Clamp((int)(source / _duration * _thumbs.Count), 0, _thumbs.Count - 1);
                Add(new Image { Source = _thumbs[n], Width = Math.Min(96, right - x), Height = Track, Stretch = Stretch.UniformToFill }, x, Top);
            }
            Wave(_sound, left, right, Top + Track - 11, 9, t => a + (t - StartOf(i)) * _speed);
            bool on = _sel == null && i == _selVideo;
            Box(left + 1, Top, right - left - 2, Track, null, on ? Ui.Accent : Ui.OnSurface);
            if (on) { Box(left, Top + 20, 6, 24, Ui.Accent); Box(right - 6, Top + 20, 6, 24, Ui.Accent); }
        }
        Fade(X(0), X(FadeIn), Top, Track);
        Fade(X(Length), X(Length - FadeOut), Top, Track);

        foreach (var c in _audio)
        {
            double left = X(c.At), right = X(c.End);
            Box(left + 1, Audio, right - left - 2, Lane, Ui.Container, c == _sel ? Ui.Accent : Ui.OnSurface);
            Wave(c.Wave, left, right, Audio + Lane / 2, Lane / 2 - 5, t => c.From + t - c.At);
            Fade(left, X(c.At + c.FadeIn), Audio, Lane);
            Fade(right, X(c.End - c.FadeOut), Audio, Lane);
        }
        // Anything after the video ends is not exported
        Add(new Rectangle { Width = Math.Max(0, _track.Width - X(Length)), Height = Lane, Fill = Ui.Surface, Opacity = 0.7 }, X(Length), Audio);
        DrawHead();
    }

    void DrawHead()
    {
        double x = X(_head);
        Canvas.SetLeft(_line, x - 1);
        if (_drag == Grab.None && _zoom > 1 && !(x >= _scroll.HorizontalOffset && x <= _scroll.HorizontalOffset + _scroll.ViewportWidth))
            _scroll.ChangeView(Math.Max(0, x - 40), null, null);
        _times.Text = $"{Time(_head)} / {Time(Length)}    Video fade {FadeIn:0.0}s / {FadeOut:0.0}s" +
            (_sel is { } c ? $"    Audio clip fade {c.FadeIn:0.0}s / {c.FadeOut:0.0}s" : "");
    }

    static string Time(double s) => TimeSpan.FromSeconds(Math.Max(0, s)).ToString(@"mm\:ss\.f");

    public async Task LoadAsync(StorageFile video, TimeSpan duration)
    {
        int load = ++_load;
        _duration = duration.TotalSeconds;
        _head = 0;
        _speed = 1;
        _thumbs.Clear();
        _sound = Array.Empty<float>();
        Reset();
        _undo.Clear();
        var sound = await Task.Run(() => Peaks(video.Path));
        if (load != _load) return;
        _sound = sound;
        try
        {
            var composition = new MediaComposition();
            composition.Clips.Add(await MediaClip.CreateFromFileAsync(video));
            var times = Enumerable.Range(0, 20).Select(i => TimeSpan.FromSeconds(_duration * (i + 0.5) / 20)).ToList();
            foreach (var stream in await composition.GetThumbnailsAsync(times, 160, 0, VideoFramePrecision.NearestFrame))
            {
                var bitmap = new BitmapImage();
                await bitmap.SetSourceAsync(stream);
                if (load != _load) return;
                _thumbs.Add(bitmap);
            }
        }
        catch { /* no thumbnails: editing still works */ }
        Draw();
    }
}
