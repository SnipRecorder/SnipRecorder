using System.Runtime.InteropServices;
using Microsoft.UI.Input;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using ScreenRecorderLib;
using Windows.ApplicationModel.DataTransfer;
using Windows.Graphics;
using Windows.Media.Playback;
using Windows.Media.Core;
using Windows.Media.Editing;
using Windows.Storage;
using Windows.Storage.Pickers;
using Windows.Storage.Streams;
using Windows.System;
using Windows.UI.Core;

namespace SnipRecorder;

public sealed partial class MainWindow : Window
{
    delegate IntPtr SubclassProc(IntPtr h, uint msg, IntPtr wp, IntPtr lp, IntPtr id, IntPtr data);
    [DllImport("comctl32.dll")] static extern bool SetWindowSubclass(IntPtr h, SubclassProc proc, IntPtr id, IntPtr data);
    [DllImport("comctl32.dll")] static extern IntPtr DefSubclassProc(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] static extern bool RegisterHotKey(IntPtr h, int id, uint mods, uint key);
    [DllImport("user32.dll")] static extern bool UnregisterHotKey(IntPtr h, int id);
    [DllImport("user32.dll")] static extern bool SetWindowDisplayAffinity(IntPtr h, uint affinity);
    [DllImport("user32.dll")] static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("dwmapi.dll")] static extern int DwmSetWindowAttribute(IntPtr h, int attribute, ref int value, int size);
    void Cloak(int on) => DwmSetWindowAttribute(_hwnd, 13, ref on, 4); // hidden until the first dark frame

    readonly IntPtr _hwnd;
    readonly SubclassProc _proc;
    readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromSeconds(1) };
    const string RepoUrl = "https://github.com/InterCentury/Snip-Recorder";

    readonly StackPanel _home = new() { Spacing = 12 }, _record = new() { Spacing = 14 };
    readonly Grid _result = new() { RowSpacing = 10, Padding = new(20, 4, 20, 16) };
    readonly TextBlock Status = Ui.Text("Ready", 13, true), _clock = Ui.Text("00:00", 64),
        _hotLabel = Ui.Text(""), _folderLabel = Ui.Text("", 13);
    readonly Image _picture = new();
    readonly MediaPlayerElement Player = new() { AreTransportControlsEnabled = false };
    readonly Timeline _timeline = new();
    readonly StackPanel _editor = new() { Spacing = 10 };
    readonly DispatcherTimer _playhead = new() { Interval = TimeSpan.FromMilliseconds(40) };
    AudioMixer _mixer = null!;
    readonly StackPanel _homeAudio = new(), _recordAudio = new();
    readonly RecordingFrame _frame = new();
    Button _startBtn = null!, _pauseBtn = null!, _stopBtn = null!, _cancelBtn = null!, _saveBtn = null!, _saveAsBtn = null!,
        _playBtn = null!, _muteBtn = null!, _folderBtn = null!, _newBtn = null!, _hotBtn = null!, _askBtn = null!;
    Border _footer = null!;
    Recorder? _rec;
    System.Drawing.Rectangle _region;
    Monitor? _screen; // null: every screen
    Grid _scroll = null!;
    bool _mute;
    double _volume = 1, _musicVolume = 0.8;
    MediaPlayer? _music;
    string? _musicPath;
    // Black layer over the preview that shows the picture fades
    readonly Border _shade = new() { Background = new SolidColorBrush(Microsoft.UI.Colors.Black), Opacity = 0, IsHitTestVisible = false };
    Panel _speeds = null!;
    static readonly double[] Speeds = { 0.5, 1, 1.25, 1.5, 2, 4 };
    Slider _volumeSlider = null!;
    string? _savedPath;
    StorageFile? _video, _shot;
    TimeSpan _duration;
    int _seconds;
    bool _paused, _busy, _listening;
    Action? _sync;
    void SyncHome() => _sync?.Invoke();

    public MainWindow()
    {
        InitializeComponent();
        Title = "Snip Recorder";
        _hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        Cloak(1);
        Root.Loaded += async (_, _) => { await Task.Delay(120); Cloak(0); };
        Settings.Load();
        ApplyVisibility();
        Ui.SetTheme(Settings.Theme);
        Build();
        _timer.Tick += (_, _) => _clock.Text = TimeSpan.FromSeconds(++_seconds).ToString(@"mm\:ss");

        _proc = (h, msg, wp, lp, id, data) =>
        {
            if (msg == 0x0312) DispatcherQueue.TryEnqueue(Hotkey); // WM_HOTKEY
            return DefSubclassProc(h, msg, wp, lp);
        };
        SetWindowSubclass(_hwnd, _proc, 1, 0);
        if (!Register()) Status.Text = $"{Settings.HotText} is taken by another app";
        Root.PreviewKeyDown += ListenForShortcut;
        _playhead.Tick += (_, _) => FollowPlayback();
        Closed += (_, _) => { _frame.Hide(); _playhead.Stop(); _mixer.Stop(); _music?.Dispose(); };
        Resize(460, 680);
    }

    void Build()
    {
        var presenter = (OverlappedPresenter)AppWindow.Presenter;
        ExtendsContentIntoTitleBar = true;
        presenter.SetBorderAndTitleBar(true, false);

        var drag = Ui.Row(Ui.Text("Snip Recorder"));
        drag.Background = Ui.Surface;
        Root.Background = Ui.Surface;
        drag.Padding = new(16, 0, 0, 0);
        var logo = Path.Combine(AppContext.BaseDirectory, "logo.png");
        if (File.Exists(logo))
        {
            drag.Children.Insert(0, new Image { Source = new BitmapImage(new Uri(logo)), Width = 22, Height = 22 });
            AppWindow.SetIcon(MakeIcon(logo));
        }
        Button Dot(string color, string name, Action act)
        {
            var b = Ui.Pill("", act);
            b.Padding = new(0); b.MinHeight = 0; b.Width = b.Height = 16;
            b.CornerRadius = new(8);
            b.Background = b.BorderBrush = Ui.Hex(color);
            ToolTipService.SetToolTip(b, name);
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, name);
            return b;
        }
        var dots = Ui.Row(
            Dot("#D9BC7C", "Minimize", () => presenter.Minimize()),
            Dot("#A6C07F", "Maximize", () => { if (presenter.State == OverlappedPresenterState.Maximized) presenter.Restore(); else presenter.Maximize(); }),
            Dot("#E67E80", "Close", Close));
        dots.Spacing = 20; dots.Margin = new(0, 0, 18, 0);
        var github = Ui.Pill("GitHub", async () => await Launcher.LaunchUriAsync(new Uri(RepoUrl)));
        github.Padding = new(12, 4, 12, 4);
        github.MinHeight = 32;
        github.CornerRadius = new(16);
        github.FontSize = 12;
        github.Margin = new(0, 0, 18, 0);
        github.VerticalAlignment = VerticalAlignment.Center;
        var bar = new Grid { Height = 48 };
        bar.ColumnDefinitions.Add(new ColumnDefinition());
        bar.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        bar.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(github, 1);
        Grid.SetColumn(dots, 2);
        bar.Children.Add(drag);
        bar.Children.Add(github);
        bar.Children.Add(dots);
        SetTitleBar(drag);

        void Add(StackPanel p, params UIElement[] items) { foreach (var i in items) p.Children.Add(i); }

        // Capture tab: two large mode tiles, then the options that apply to the mode
        var tiles = new Grid { ColumnSpacing = 10 };
        var options = new StackPanel();
        void PickMode(bool video)
        {
            Settings.Video = video;
            Settings.Save();
            SyncHome();
        }
        Button Tile(int column, string glyph, string text, bool video)
        {
            var b = Ui.Pill(text, () => PickMode(video));
            var content = new StackPanel { Spacing = 8 };
            content.Children.Add(new FontIcon { Glyph = glyph, FontSize = 24 });
            content.Children.Add(new TextBlock { Text = text, HorizontalAlignment = HorizontalAlignment.Center });
            b.Content = content;
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, text);
            b.HorizontalAlignment = HorizontalAlignment.Stretch;
            b.Padding = new(16, 18, 16, 16);
            tiles.ColumnDefinitions.Add(new ColumnDefinition());
            Grid.SetColumn(b, column);
            tiles.Children.Add(b);
            return b;
        }
        var shotTile = Tile(0, "\uE722", "Screenshot", false);
        var videoTile = Tile(1, "\uE714", "Video", true);

        var fps = Ui.Choice(new[] { "30 fps", "60 fps" }, Settings.Fps == 60 ? 1 : 0, i => Settings.Fps = i == 1 ? 60 : 30);
        var quality = Ui.Choice(Settings.Presets, Settings.Quality, i => Settings.Quality = i);
        var size = Ui.Text("", 12, true);
        var ultraLabel = Ui.Text("");
        var slider = new Slider
        {
            Minimum = Settings.UltraMin, Maximum = Settings.UltraMax, StepFrequency = 2, Value = Settings.UltraMbps
        };
        Ui.StyleSlider(slider);
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(slider, "Ultra bitrate in Mbps");
        void ShowBitrate()
        {
            ultraLabel.Text = $"Ultra bitrate: {Settings.UltraMbps} Mbps";
            size.Text = $"About {Settings.Bitrate / 1_000_000 * 7.5:0} MB per minute of video";
        }
        slider.ValueChanged += (_, e) => { Settings.UltraMbps = (int)e.NewValue; Settings.Save(); ShowBitrate(); };
        var suggestions = Ui.Row();
        foreach (var (label, mbps) in new[] { ("1080p: 28", 28), ("2K: 40", 40), ("4K: 70", 70) })
            suggestions.Children.Add(Ui.Pill(label, () => slider.Value = mbps));
        var ultra = new StackPanel { Spacing = 8 };
        Add(ultra, ultraLabel, slider,
            Ui.Text("Suggested for 60 fps (Mbps). Tap to apply:", 12, true), suggestions,
            Ui.Text($"Note: Ultra starts at {Settings.UltraMin} Mbps. You can go higher, not lower. Higher values make bigger files and need a faster PC.", 12, true));

        var countdowns = new[] { 0, 3, 5, 10 };
        var countdown = Ui.Choice(new[] { "Off", "3s", "5s", "10s" }, Math.Max(0, Array.IndexOf(countdowns, Settings.Countdown)),
            i => Settings.Countdown = countdowns[i]);
        var cursor = Ui.Choice(new[] { "Show", "Hide" }, Settings.Cursor ? 0 : 1, i => Settings.Cursor = i == 0);
        var appWindow = Ui.Choice(new[] { "Hide", "Show" }, Settings.ShowApp ? 1 : 0, i => { Settings.ShowApp = i == 1; ApplyVisibility(); });
        var screens = Monitors.All();
        Add(options, Ui.Section("Recording",
            Ui.Setting("Frame rate", fps),
            Ui.Setting("Quality", quality),
            ultra, size,
            Ui.Setting("Countdown", countdown),
            Ui.Setting("Mouse pointer", cursor),
            Ui.Setting("App window in video", appWindow),
            Ui.Text("Screens: " + string.Join(", ", screens.Select(m => $"{m.Bounds.Width}×{m.Bounds.Height}")), 12, true)));
        _mixer = new AudioMixer(() => AppWindow.IsVisible && presenter.State != OverlappedPresenterState.Minimized);
        _mixer.Changed += AudioChanged;
        PlaceMixer(_homeAudio);
        Add(options, Ui.Section("Audio", _homeAudio));
        options.Spacing = 12;
        var captureTab = new StackPanel { Spacing = 12 };
        Add(captureTab, tiles, options);

        // More tab: shortcut and save location
        _hotBtn = Ui.Pill("Change", () => { if (_listening) EndListening(); else BeginListening(); });
        var choose = Ui.Pill("Choose folder", ChooseFolder);
        _askBtn = Ui.Pill("Ask every time", () => { Settings.Folder = ""; Settings.Save(); ShowSettings(); });
        var moreTab = new StackPanel { Spacing = 12 };
        Add(moreTab,
            Ui.Section("Shortcut", _hotLabel, _hotBtn),
            Ui.Section("Save location", _folderLabel, Ui.Row(choose, _askBtn)));

        // Theme tab: one swatch per theme
        var swatches = new Grid { RowSpacing = 10, ColumnSpacing = 8 };
        for (int k = 0; k < 4; k++) swatches.ColumnDefinitions.Add(new ColumnDefinition());
        for (int k = 0; k < (Ui.Themes.Length + 3) / 4; k++) swatches.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        var swatchButtons = new List<Button>();
        void MarkTheme()
        {
            for (int k = 0; k < swatchButtons.Count; k++)
                swatchButtons[k].BorderBrush = k == Settings.Theme ? Ui.Accent : Ui.Clear;
        }
        for (int i = 0; i < Ui.Themes.Length; i++)
        {
            int n = i;
            var theme = Ui.Themes[n];
            var b = Ui.Pill(theme.Name, () => { Ui.SetTheme(n); Settings.Save(); MarkTheme(); });
            var dot = new Microsoft.UI.Xaml.Shapes.Ellipse
            {
                Width = 36, Height = 36,
                Fill = new LinearGradientBrush
                {
                    EndPoint = new(1, 1),
                    GradientStops =
                    {
                        new GradientStop { Offset = 0, Color = Ui.Hex(theme.A).Color },
                        new GradientStop { Offset = 1, Color = Ui.Hex(theme.B).Color }
                    }
                }
            };
            var content = new StackPanel { Spacing = 8 };
            content.Children.Add(dot);
            content.Children.Add(new TextBlock { Text = theme.Name, FontSize = 12, HorizontalAlignment = HorizontalAlignment.Center });
            b.Content = content;
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, theme.Name);
            b.Height = 84;
            b.HorizontalAlignment = HorizontalAlignment.Stretch;
            Grid.SetColumn(b, n % 4);
            Grid.SetRow(b, n / 4);
            b.Padding = new(4);
            b.BorderThickness = new(2);
            b.CornerRadius = new(28);
            swatchButtons.Add(b);
            swatches.Children.Add(b);
        }
        MarkTheme();
        var themeTab = Ui.Section("Theme", swatches);

        moreTab.Children.Add(themeTab);

        var editorTab = new StackPanel { Spacing = 12, AllowDrop = true, Background = Ui.Surface };
        Add(editorTab, Ui.Section("Editor",
            Ui.Text("Drop a video here, with audio files if you like.", 14),
            Ui.Text("Cut, split, fade, change speed and add music.", 12, true),
            Ui.Pill("Open video", OpenVideo, true)));
        editorTab.DragOver += DragFiles;
        editorTab.Drop += DropFiles;

        // Tab bar
        var pages = new FrameworkElement[] { captureTab, moreTab, editorTab };
        void OpenTab(int tab)
        {
            EndListening();
            for (int k = 0; k < pages.Length; k++) pages[k].Visibility = k == tab ? Visibility.Visible : Visibility.Collapsed;
        }
        Add(_home, Ui.Tabs(new[] { "Capture", "More", "Editor" }, OpenTab), captureTab, moreTab, editorTab);
        OpenTab(0);

        _sync = () =>
        {
            Ui.Paint(shotTile, !Settings.Video);
            Ui.Paint(videoTile, Settings.Video);
            shotTile.CornerRadius = new(Settings.Video ? 36 : 20);
            videoTile.CornerRadius = new(Settings.Video ? 20 : 36);
            options.Visibility = Settings.Video ? Visibility.Visible : Visibility.Collapsed;
            Ui.Select(fps, Settings.Fps == 60 ? 1 : 0);
            Ui.Select(quality, Settings.Quality);
            ultra.Visibility = Settings.Quality == 2 ? Visibility.Visible : Visibility.Collapsed;
            ShowBitrate();
        };
        foreach (Button b in quality.Children) b.Click += (_, _) => SyncHome();
        SyncHome();

        // Record page
        _startBtn = Ui.Pill("Start", StartRecording, true);
        _pauseBtn = Ui.Pill("Pause", Pause);
        _stopBtn = Ui.Pill("Stop", Stop);
        _cancelBtn = Ui.Pill("Cancel", () => { _busy = false; Show(_home, 460, 680); Status.Text = "Ready"; });
        _clock.HorizontalAlignment = HorizontalAlignment.Center;
        Add(_record, _clock, Ui.Row(_startBtn, _pauseBtn, _stopBtn, _cancelBtn), _recordAudio);

        // Result page: preview, then the video editor, then actions
        _playBtn = Ui.Pill("Play", TogglePlay, true);
        _timeline.Seek += Seek;
        _timeline.Changed += Preview;
        _speeds = Ui.Choice(Speeds.Select(v => $"{v}×").ToArray(), 1, i => _timeline.Speed = Speeds[i]);
        _volumeSlider = Volume("Recording volume", _volume, v => { _volume = v; Preview(); });
        var zoom = new Slider { Minimum = 1, Maximum = 16, StepFrequency = 0.1, Value = 1, Width = 160, VerticalAlignment = VerticalAlignment.Center };
        Ui.StyleSlider(zoom);
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(zoom, "Timeline zoom");
        zoom.ValueChanged += (_, e) => _timeline.Zoom = e.NewValue;
        _timeline.Spacing = 4;
        Border Card(UIElement child) => new() { Background = Ui.Container, CornerRadius = new(24), Padding = new(12, 8, 12, 8), Child = child };
        var tools = Ui.Row(_playBtn,
            Ui.Pill("Split", _timeline.Split), Ui.Pill("Delete", _timeline.Delete),
            Ui.Pill("Undo", _timeline.Undo), Ui.Pill("Reset", _timeline.Reset),
            Ui.Pill("Add audio", ImportAudio), Ui.Text("Zoom"), zoom);
        var levels = Ui.Row(Ui.Text("Speed"), _speeds, Ui.Text("Video volume"), _volumeSlider,
            Ui.Text("Audio volume"), Volume("Added audio volume", _musicVolume, v => { _musicVolume = v; Preview(); }));
        Add(_editor, Card(tools), Card(_timeline), Card(levels));
        _result.AllowDrop = true;
        _result.Background = Ui.Surface;
        _result.DragOver += DragFiles;
        _result.Drop += DropFiles;
        _saveBtn = Ui.Pill("Save", () => Save(false), true);
        _saveAsBtn = Ui.Pill("Save as", () => Save(true));
        _muteBtn = Ui.Pill("Mute audio", () => SetMute(!_mute));
        _folderBtn = Ui.Pill("Show in folder", () =>
            System.Diagnostics.Process.Start("explorer.exe", $"/select,\"{_savedPath}\""));
        var actions = Ui.Row(_saveBtn, _saveAsBtn, _muteBtn, _folderBtn, Ui.Pill("New snip", NewSnip),
            Ui.Pill("Back", () => Show(_home, 460, 680)));
        _result.RowDefinitions.Add(new RowDefinition());
        _result.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        _result.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        Grid.SetRow(_editor, 1);
        Grid.SetRow(actions, 2);
        foreach (var e in new FrameworkElement[] { _picture, Player, _shade, _editor, actions }) _result.Children.Add(e);

        var body = new StackPanel { Spacing = 12, Padding = new(20, 4, 24, 20) };
        Add(body, _home, _record);
        Status.Margin = new(20, 0, 20, 4);

        // The main action stays pinned at the bottom of the home page
        _newBtn = Ui.Pill("New snip", NewSnip, true);
        _newBtn.HorizontalAlignment = HorizontalAlignment.Stretch;
        _newBtn.Padding = new(16, 16, 16, 16);
        _newBtn.CornerRadius = new(28);
        _newBtn.FontSize = 16;
        _footer = new Border { Padding = new(20, 12, 24, 16), Child = _newBtn };

        _scroll = Ui.Scroll(body);
        foreach (var height in new[] { GridLength.Auto, GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto })
            Root.RowDefinitions.Add(new RowDefinition { Height = height });
        Grid.SetRow(Status, 1);
        Grid.SetRow(_scroll, 2);
        Grid.SetRow(_result, 2);
        Grid.SetRow(_footer, 3);
        foreach (var e in new FrameworkElement[] { bar, Status, _scroll, _result, _footer }) Root.Children.Add(e);
        _record.Visibility = _result.Visibility = Visibility.Collapsed;
        ShowSettings();
    }

    // One mixer, shown on the home page and moved to the record page
    void PlaceMixer(StackPanel target)
    {
        _homeAudio.Children.Clear();
        _recordAudio.Children.Clear();
        target.Children.Add(_mixer);
    }

    void ShowSettings()
    {
        _hotLabel.Text = _listening ? "Press the new shortcut (Esc cancels)" : Settings.HotText;
        _hotBtn.Content = _listening ? "Cancel" : "Change";
        _newBtn.Content = $"New snip  ({Settings.HotText})";
        _folderLabel.Text = Settings.Folder.Length == 0 ? "Ask every time" : Settings.Folder;
        Ui.Paint(_askBtn, Settings.Folder.Length == 0);
    }

    // ----- Shortcut -----

    // 0x4000 = no auto-repeat
    bool Register() => RegisterHotKey(_hwnd, 1, Settings.HotMods | 0x4000, Settings.HotKey);

    void BeginListening()
    {
        UnregisterHotKey(_hwnd, 1);
        _listening = true;
        ShowSettings();
    }

    void EndListening()
    {
        if (!_listening) return;
        _listening = false;
        if (!Register()) Status.Text = $"{Settings.HotText} is taken by another app";
        ShowSettings();
    }

    static bool Down(VirtualKey k) => InputKeyboardSource.GetKeyStateForCurrentThread(k).HasFlag(CoreVirtualKeyStates.Down);

    void ListenForShortcut(object sender, KeyRoutedEventArgs e)
    {
        if (!_listening) return;
        e.Handled = true;
        if (e.Key == VirtualKey.Escape) { EndListening(); return; }

        uint mods = 0;
        if (Down(VirtualKey.Menu)) mods |= 1;
        if (Down(VirtualKey.Control)) mods |= 2;
        if (Down(VirtualKey.Shift)) mods |= 4;
        if (Down(VirtualKey.LeftWindows) || Down(VirtualKey.RightWindows)) mods |= 8;

        bool function = e.Key >= VirtualKey.F1 && e.Key <= VirtualKey.F24;
        bool plain = (e.Key >= VirtualKey.A && e.Key <= VirtualKey.Z) || (e.Key >= VirtualKey.Number0 && e.Key <= VirtualKey.Number9);
        // Letters and digits need Ctrl, Alt or Win; F keys work alone. Modifier keys are ignored.
        if (!function && !(plain && (mods & 0b1011) != 0)) return;

        uint key = (uint)e.Key;
        if (!RegisterHotKey(_hwnd, 1, mods | 0x4000, key))
        {
            Status.Text = $"{Settings.Hotkey(mods, key)} is taken. Try another.";
            return;
        }
        Settings.HotMods = mods;
        Settings.HotKey = key;
        Settings.Save();
        _listening = false;
        Status.Text = "Shortcut updated";
        ShowSettings();
    }

    static string MakeIcon(string png)
    {
        using var src = System.Drawing.Image.FromFile(png);
        using var small = new System.Drawing.Bitmap(src, 256, 256);
        using var data = new MemoryStream();
        small.Save(data, System.Drawing.Imaging.ImageFormat.Png);
        var path = Path.Combine(Path.GetTempPath(), "snip_logo.ico");
        using var w = new BinaryWriter(File.Create(path));
        w.Write(new byte[] { 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 1, 0, 32, 0 });
        w.Write((int)data.Length);
        w.Write(22);
        w.Write(data.ToArray());
        return path;
    }

    void Resize(int w, int h)
    {
        double s = GetDpiForWindow(_hwnd) / 96.0;
        if (((OverlappedPresenter)AppWindow.Presenter).State == OverlappedPresenterState.Maximized) return;
        var work = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Primary).WorkArea;
        int width = Math.Min((int)(w * s), work.Width), height = Math.Min((int)(h * s), work.Height);
        var at = AppWindow.Position;
        AppWindow.MoveAndResize(new RectInt32(
            Math.Clamp(at.X, work.X, work.X + work.Width - width),
            Math.Clamp(at.Y, work.Y, work.Y + work.Height - height), width, height));
    }

    void Show(FrameworkElement page, int w, int h)
    {
        foreach (var p in new FrameworkElement[] { _home, _record, _result }) p.Visibility = p == page ? Visibility.Visible : Visibility.Collapsed;
        if (page == _home) { SyncHome(); PlaceMixer(_homeAudio); } else EndListening();
        if (page == _record) PlaceMixer(_recordAudio);
        if (page != _record) _frame.Hide();
        if (page != _result) { Player.MediaPlayer?.Pause(); _music?.Pause(); _playhead.Stop(); }
        else if (_video != null) _playhead.Start();
        _scroll.Visibility = page == _result ? Visibility.Collapsed : Visibility.Visible;
        _footer.Visibility = page == _home ? Visibility.Visible : Visibility.Collapsed;
        Resize(w, h);
    }

    void Hotkey()
    {
        if (_stopBtn.IsEnabled) Stop(); else NewSnip();
    }

    async void NewSnip()
    {
        if (_busy) return;
        _busy = true;
        EndListening();
        _playhead.Stop();
        Player.Source = null;
        ClearMusic();
        AppWindow.Hide();
        await Task.Delay(300);
        var snip = await RegionOverlay.SelectAsync();
        AppWindow.Show();
        ((OverlappedPresenter)AppWindow.Presenter).Restore();
        Activate();
        _busy = false;
        Settings.Save();
        if (snip == null) { Show(_home, 460, 680); return; }

        _region = snip.Area;
        _screen = snip.Screen;
        _savedPath = null;
        _folderBtn.Visibility = Visibility.Collapsed;
        using var image = snip.Image;
        Status.Text = $"{_region.Width} × {_region.Height}";
        if (Settings.Video)
        {
            _busy = true;
            _clock.Text = "00:00";
            _startBtn.IsEnabled = _cancelBtn.IsEnabled = true;
            _pauseBtn.IsEnabled = _stopBtn.IsEnabled = false;
            _video = null;
            Show(_record, 460, 620);
            _frame.Show(_region);
            return;
        }

        var path = Path.Combine(Path.GetTempPath(), $"snip_{DateTime.Now:yyyyMMdd_HHmmss_fff}.png");
        image.Save(path);
        _shot = await StorageFile.GetFileFromPathAsync(path);
        _video = null;
        var clip = new DataPackage();
        clip.SetBitmap(RandomAccessStreamReference.CreateFromFile(_shot));
        Clipboard.SetContent(clip);
        Status.Text += ", copied to clipboard";
        _picture.Source = new BitmapImage(new Uri(path));
        _picture.Visibility = Visibility.Visible;
        Player.Visibility = _editor.Visibility = _muteBtn.Visibility = _shade.Visibility = Visibility.Collapsed;
        Show(_result, 800, 620);
    }

    async void StartRecording()
    {
        _startBtn.IsEnabled = _cancelBtn.IsEnabled = false;
        for (int i = Settings.Countdown; i > 0; i--) { Status.Text = $"Starting in {i}"; await Task.Delay(1000); }

        var sources = new List<RecordingSourceBase>();
        var output = new OutputOptions { RecorderMode = RecorderMode.Video };
        if (_screen is { } screen)
        {
            sources.Add(new DisplayRecordingSource(screen.Device) { Position = new ScreenPoint(0, 0) });
            output.SourceRect = new ScreenRect(_region.X - screen.Bounds.X, _region.Y - screen.Bounds.Y, _region.Width, _region.Height);
        }
        else
            foreach (var m in Monitors.All()) sources.Add(new DisplayRecordingSource(m.Device));

        // H.264 tops out around 4096 x 2304, so scale down anything larger
        double scale = Math.Min(4096.0 / _region.Width, 2304.0 / _region.Height);
        if (scale < 1)
            output.OutputFrameSize = new ScreenSize((int)(_region.Width * scale) & ~1, (int)(_region.Height * scale) & ~1);

        _rec = Recorder.CreateRecorder(new RecorderOptions
        {
            SourceOptions = new SourceOptions { RecordingSources = sources },
            OutputOptions = output,
            MouseOptions = new MouseOptions { IsMousePointerEnabled = Settings.Cursor },
            VideoEncoderOptions = new VideoEncoderOptions
            {
                Framerate = Settings.Fps,
                IsFixedFramerate = true,
                Bitrate = Settings.Bitrate,
                Encoder = new H264VideoEncoder()
            },
            AudioOptions = new AudioOptions
            {
                IsAudioEnabled = true,
                IsInputDeviceEnabled = Settings.Mic,
                IsOutputDeviceEnabled = Settings.Sound,
                AudioInputDevice = _mixer.MicDevice,
                AudioOutputDevice = _mixer.SystemDevice,
                InputVolume = Settings.MicVolume / 100f,
                OutputVolume = Settings.SystemVolume / 100f
            }
        });
        _mixer.LockDevices(true);
        _rec.OnRecordingComplete += (_, a) => DispatcherQueue.TryEnqueue(async () => await ShowResult(a.FilePath));
        _rec.OnRecordingFailed += (_, a) => DispatcherQueue.TryEnqueue(() => { Reset(); Show(_home, 460, 680); Status.Text = a.Error; });
        _rec.Record(Path.Combine(Path.GetTempPath(), $"snip_{DateTime.Now:yyyyMMdd_HHmmss}.mp4"));

        _seconds = 0;
        _paused = false;
        Status.Text = $"Recording. {Settings.HotText} stops.";
        _timer.Start();
        _pauseBtn.IsEnabled = _stopBtn.IsEnabled = true;
    }

    void Pause()
    {
        _paused = !_paused;
        if (_paused) { _rec?.Pause(); _timer.Stop(); } else { _rec?.Resume(); _timer.Start(); }
        _pauseBtn.Content = _paused ? "Resume" : "Pause";
    }

    void Stop()
    {
        _pauseBtn.IsEnabled = _stopBtn.IsEnabled = false;
        _timer.Stop();
        _rec?.Stop();
    }

    void AudioChanged()
    {
        Settings.Save();
        _rec?.GetDynamicOptionsBuilder().SetDynamicAudioOptions(new DynamicAudioOptions
        {
            IsInputDeviceEnabled = Settings.Mic,
            IsOutputDeviceEnabled = Settings.Sound,
            InputVolume = Settings.MicVolume / 100f,
            OutputVolume = Settings.SystemVolume / 100f
        }).Apply();
    }

    void Reset()
    {
        _timer.Stop();
        _rec?.Dispose();
        _rec = null;
        _busy = false;
        _mixer.LockDevices(false);
        _pauseBtn.IsEnabled = _stopBtn.IsEnabled = false;
        _pauseBtn.Content = "Pause";
    }

    async Task ShowResult(string path)
    {
        Reset();
        var file = await StorageFile.GetFileFromPathAsync(path);
        _duration = (await MediaClip.CreateFromFileAsync(file)).OriginalDuration;
        _video = file;
        Player.Source = MediaSource.CreateFromStorageFile(_video);
        _picture.Visibility = Visibility.Collapsed;
        Player.Visibility = _editor.Visibility = _muteBtn.Visibility = _shade.Visibility = Visibility.Visible;
        _picture.Source = null;
        SetMute(false);
        ClearMusic();
        _volumeSlider.Value = 100;
        Ui.Select(_speeds, 1);
        Status.Text = "Click a clip to select it. Drag edges to trim, corner dots to fade";
        Show(_result, 960, 900);
        await _timeline.LoadAsync(_video, _duration);
    }

    bool Playing => Player.MediaPlayer?.PlaybackSession.PlaybackState == MediaPlaybackState.Playing;

    void TogglePlay()
    {
        var player = Player.MediaPlayer;
        var pieces = _timeline.Pieces;
        if (player == null || pieces.Count == 0) return;
        if (Playing) { player.Pause(); _music?.Pause(); return; }
        var at = _timeline.Position;
        if (at < pieces[0].A || at >= pieces[^1].B - 0.05) Seek(pieces[0].A);
        player.Play();
        Preview();
    }

    void FollowPlayback()
    {
        bool playing = Playing;
        _playBtn.Content = playing ? "Pause" : "Play";
        if (!playing) { _music?.Pause(); return; }
        var at = Player.MediaPlayer.PlaybackSession.Position.TotalSeconds;
        var pieces = _timeline.Pieces;
        int i = pieces.FindIndex(p => at < p.B);
        if (i < 0) { Player.MediaPlayer.Pause(); _music?.Pause(); at = pieces[^1].B; }
        else if (at < pieces[i].A - 0.05) { Seek(pieces[i].A); return; } // skip a deleted part
        _timeline.Position = at;
        Preview();
    }

    void Seek(double seconds)
    {
        _timeline.Position = seconds;
        if (Player.MediaPlayer != null)
            Player.MediaPlayer.PlaybackSession.Position = TimeSpan.FromSeconds(seconds);
        Preview();
    }

    // Makes the player sound and look like the export: speed, volume, fades and added audio
    void Preview()
    {
        var player = Player.MediaPlayer;
        if (player == null || _video == null) return;
        double at = _timeline.ToOutput(_timeline.Position);
        double gain = Edit.Gain(at, _timeline.FadeIn, _timeline.FadeOut, _timeline.Length);
        _shade.Opacity = 1 - gain;
        player.PlaybackSession.PlaybackRate = _timeline.Speed;
        player.Volume = Math.Min(1, _volume * gain); // the preview cannot go above 100%
        var clip = _timeline.AudioAt(at);
        if (!Playing || clip == null) { _music?.Pause(); return; }
        if (_musicPath != clip.Path)
        {
            ClearMusic();
            _musicPath = clip.Path;
            _music = new MediaPlayer { Source = MediaSource.CreateFromUri(new Uri(clip.Path)) };
        }
        double song = at - clip.At + clip.From;
        _music!.Volume = Math.Min(1, _musicVolume * Edit.Gain(at - clip.At, clip.FadeIn, clip.FadeOut, clip.Length));
        if (Math.Abs(_music.PlaybackSession.Position.TotalSeconds - song) > 0.3)
            _music.PlaybackSession.Position = TimeSpan.FromSeconds(song);
        _music.Play();
    }

    // 0x11 leaves this window out of screen capture, 0 includes it
    void ApplyVisibility() => SetWindowDisplayAffinity(_hwnd, Settings.ShowApp ? 0u : 0x11u);

    void SetMute(bool mute)
    {
        _mute = mute;
        Ui.Paint(_muteBtn, mute);
        _muteBtn.Content = mute ? "Audio muted" : "Mute audio";
        if (Player.MediaPlayer != null) Player.MediaPlayer.IsMuted = mute;
    }

    async void ChooseFolder()
    {
        var picker = new FolderPicker { SuggestedStartLocation = PickerLocationId.VideosLibrary };
        picker.FileTypeFilter.Add("*");
        WinRT.Interop.InitializeWithWindow.Initialize(picker, _hwnd);
        var folder = await picker.PickSingleFolderAsync();
        if (folder == null) return;
        Settings.Folder = folder.Path;
        Settings.Save();
        ShowSettings();
    }

    // The default folder if one is set, otherwise a Save dialog.
    async Task<StorageFile?> Target(StorageFile source, string extension, string kind, PickerLocationId start, bool ask)
    {
        var name = Path.GetFileNameWithoutExtension(source.Name);
        if (!ask && Settings.Folder.Length > 0)
        {
            Directory.CreateDirectory(Settings.Folder);
            var folder = await StorageFolder.GetFolderFromPathAsync(Settings.Folder);
            return await folder.CreateFileAsync(name + extension, CreationCollisionOption.GenerateUniqueName);
        }
        var picker = new FileSavePicker { SuggestedStartLocation = start, SuggestedFileName = name };
        picker.FileTypeChoices.Add(kind, new List<string> { extension });
        WinRT.Interop.InitializeWithWindow.Initialize(picker, _hwnd);
        return await picker.PickSaveFileAsync();
    }

    Edit CurrentEdit() => new(_timeline.Pieces, _timeline.Speed, _timeline.FadeIn, _timeline.FadeOut, _mute ? 0 : _volume,
        _musicVolume, _timeline.AudioClips);

    async void Save(bool ask)
    {
        var source = _video ?? _shot;
        if (source == null) return;
        bool video = _video != null;
        // Read the edit before any await, so a new snip cannot change it
        var edit = video ? CurrentEdit() : null;
        var duration = _duration.TotalSeconds;

        _saveBtn.IsEnabled = _saveAsBtn.IsEnabled = false;
        try
        {
            var target = video
                ? await Target(source, ".mp4", "MP4 video", PickerLocationId.VideosLibrary, ask)
                : await Target(source, ".png", "PNG image", PickerLocationId.PicturesLibrary, ask);
            if (target != null)
            {
                Status.Text = "Saving…";
                if (video && target.Path == source.Path) throw new Exception("choose a different file name than the original");
                if (edit == null || edit.Untouched(duration) && source.FileType.Equals(".mp4", StringComparison.OrdinalIgnoreCase))
                    await source.CopyAndReplaceAsync(target);
                else
                    await Exporter.RenderAsync(source, target, edit);
                Status.Text = "Saved to " + target.Path;
                _savedPath = target.Path;
                _folderBtn.Visibility = Visibility.Visible;
            }
        }
        catch (Exception ex) { Status.Text = "Save failed: " + ex.Message; }
        _saveBtn.IsEnabled = _saveAsBtn.IsEnabled = true;
    }

    // ----- Imported audio -----

    static readonly string[] AudioTypes = { ".mp3", ".wav", ".m4a", ".aac", ".wma", ".flac" };

    static readonly string[] VideoTypes = { ".mp4", ".mov", ".m4v", ".wmv", ".avi", ".mkv" };

    async Task<StorageFile?> Pick(string[] types)
    {
        var picker = new FileOpenPicker();
        foreach (var type in types) picker.FileTypeFilter.Add(type);
        WinRT.Interop.InitializeWithWindow.Initialize(picker, _hwnd);
        return await picker.PickSingleFileAsync();
    }

    async void ImportAudio() { if (await Pick(AudioTypes) is { } file) AddAudio(file); }

    async void OpenVideo() { if (await Pick(VideoTypes) is { } file) await OpenFiles(new[] { file }); }

    void DragFiles(object sender, DragEventArgs e)
    {
        if (e.DataView.Contains(StandardDataFormats.StorageItems)) e.AcceptedOperation = DataPackageOperation.Copy;
    }

    async void DropFiles(object sender, DragEventArgs e)
    {
        if (!e.DataView.Contains(StandardDataFormats.StorageItems)) return;
        e.Handled = true;
        await OpenFiles((await e.DataView.GetStorageItemsAsync()).OfType<StorageFile>().ToArray());
    }

    // A video opens in the editor (replacing the current one), audio files go on the audio track
    async Task OpenFiles(StorageFile[] files)
    {
        var video = files.FirstOrDefault(f => VideoTypes.Contains(f.FileType.ToLowerInvariant()));
        if (video != null)
        {
            try
            {
                _savedPath = null;
                _folderBtn.Visibility = Visibility.Collapsed;
                await ShowResult(video.Path);
            }
            catch (Exception ex) { Status.Text = "Could not open the video: " + ex.Message; return; }
        }
        if (_video == null) { Status.Text = "Add a video first"; return; }
        foreach (var file in files.Where(f => AudioTypes.Contains(f.FileType.ToLowerInvariant()))) AddAudio(file);
    }

    void AddAudio(StorageFile file)
    {
        try
        {
            using var reader = new NAudio.Wave.MediaFoundationReader(file.Path);
            _timeline.AddAudio(file.Path, reader.TotalTime.TotalSeconds);
            Status.Text = "Added " + file.Name;
        }
        catch { Status.Text = "Could not read " + file.Name; }
    }

    void ClearMusic()
    {
        _music?.Dispose();
        _music = null;
        _musicPath = null;
    }

    static Slider Volume(string name, double value, Action<double> changed)
    {
        var slider = new Slider { Minimum = 0, Maximum = 200, Value = value * 100, Width = 130, VerticalAlignment = VerticalAlignment.Center };
        Ui.StyleSlider(slider);
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(slider, name);
        slider.ValueChanged += (_, e) => changed(e.NewValue / 100);
        return slider;
    }
}
