using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using NAudio.CoreAudioApi;
using Rectangle = Microsoft.UI.Xaml.Shapes.Rectangle;

namespace SnipRecorder;

// Microphone and system sound: on/off, device, volume and a live level meter.
sealed class AudioMixer : StackPanel
{
    readonly Channel _mic, _system;
    readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromMilliseconds(50) };

    public event Action? Changed;

    public AudioMixer(Func<bool> windowShown)
    {
        Spacing = 14;
        _mic = new Channel("Microphone", DataFlow.Capture,
            () => Settings.Mic, v => Settings.Mic = v,
            () => Settings.MicId, v => Settings.MicId = v,
            () => Settings.MicVolume, v => Settings.MicVolume = v, () => Changed?.Invoke());
        _system = new Channel("System sound", DataFlow.Render,
            () => Settings.Sound, v => Settings.Sound = v,
            () => Settings.SpeakerId, v => Settings.SpeakerId = v,
            () => Settings.SystemVolume, v => Settings.SystemVolume = v, () => Changed?.Invoke());
        Children.Add(_mic.View);
        Children.Add(_system.View);

        // Listen only while the meters are on screen, so the mic is not held open otherwise
        _timer.Tick += (_, _) =>
        {
            bool shown = windowShown() && IsOnScreen();
            _mic.Update(shown);
            _system.Update(shown);
        };
        _timer.Start();
    }

    // Chosen device ids for the recorder; null means the Windows default.
    public string? MicDevice => _mic.ChosenId;
    public string? SystemDevice => _system.ChosenId;

    // Devices cannot be switched in the middle of a recording
    public void LockDevices(bool locked) { _mic.Lock(locked); _system.Lock(locked); }

    public void Stop() { _timer.Stop(); _mic.Update(false); _system.Update(false); }

    bool IsOnScreen()
    {
        if (!IsLoaded) return false;
        for (DependencyObject? e = this; e != null; e = VisualTreeHelper.GetParent(e))
            if (e is UIElement { Visibility: Visibility.Collapsed }) return false;
        return true;
    }

    sealed class Channel
    {
        const int Bars = 28;
        sealed record Item(string Id, string Name)
        {
            public override string ToString() => Name;
        }

        public readonly StackPanel View = new() { Spacing = 8 };
        readonly DataFlow _flow;
        readonly Func<bool> _on;
        readonly Func<string> _id;
        readonly Func<int> _volume;
        readonly ComboBox _devices = new() { HorizontalAlignment = HorizontalAlignment.Stretch };
        readonly Rectangle[] _bars = new Rectangle[Bars];
        readonly TextBlock _state = Ui.Text("", 12, true), _percent = Ui.Text("", 12);
        readonly SolidColorBrush _unlit = Ui.High;
        MMDevice? _device;
        WasapiCapture? _capture;
        double _level;
        int _ticks, _heard;
        bool _filling, _failed;

        public Channel(string name, DataFlow flow, Func<bool> on, Action<bool> setOn,
            Func<string> id, Action<string> setId, Func<int> volume, Action<int> setVolume, Action changed)
        {
            _flow = flow; _on = on; _id = id; _volume = volume;

            Button toggle = null!;
            toggle = Ui.Pill(name, () => { setOn(!on()); Ui.Paint(toggle, on()); Release(); changed(); }, on());
            var head = new Grid();
            head.ColumnDefinitions.Add(new ColumnDefinition());
            head.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            Grid.SetColumn(_state, 1);
            head.Children.Add(toggle);
            head.Children.Add(_state);

            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(_devices, name + " device");
            Fill();
            _devices.DropDownOpened += (_, _) => Fill(); // picks up newly plugged devices
            _devices.SelectionChanged += (_, _) =>
            {
                if (_filling || _devices.SelectedItem is not Item item) return;
                setId(item.Id);
                Release();
                changed();
            };

            var slider = new Slider { Minimum = 0, Maximum = 100, Value = volume() };
            Ui.StyleSlider(slider);
            _devices.CornerRadius = new(16);
            _devices.Background = Ui.High;
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(slider, name + " volume");
            _percent.Text = $"{volume()}%";
            slider.ValueChanged += (_, e) => { setVolume((int)e.NewValue); _percent.Text = $"{volume()}%"; changed(); };
            var level = new Grid { ColumnSpacing = 10 };
            level.ColumnDefinitions.Add(new ColumnDefinition());
            level.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(40) });
            Grid.SetColumn(_percent, 1);
            level.Children.Add(slider);
            level.Children.Add(_percent);

            var meter = new Grid { ColumnSpacing = 3, Height = 14 };
            for (int i = 0; i < Bars; i++)
            {
                meter.ColumnDefinitions.Add(new ColumnDefinition());
                _bars[i] = new Rectangle { RadiusX = 4, RadiusY = 4, Fill = _unlit };
                Grid.SetColumn(_bars[i], i);
                meter.Children.Add(_bars[i]);
            }

            View.Children.Add(head);
            View.Children.Add(_devices);
            View.Children.Add(level);
            View.Children.Add(meter);
        }

        public string? ChosenId => _id().Length > 0 && _devices.SelectedItem is Item { Id.Length: > 0 } item ? item.Id : null;

        public void Lock(bool locked) => _devices.IsEnabled = !locked;

        void Fill()
        {
            _filling = true;
            var items = new List<Item> { new("", "Default device") };
            try
            {
                using var all = new MMDeviceEnumerator();
                foreach (var d in all.EnumerateAudioEndPoints(_flow, DeviceState.Active))
                    using (d) items.Add(new(d.ID, d.FriendlyName));
            }
            catch { /* no audio service: only the default entry */ }
            _devices.ItemsSource = items;
            _devices.SelectedItem = items.FirstOrDefault(x => x.Id == _id()) ?? items[0];
            _filling = false;
        }

        void Release()
        {
            try { _capture?.StopRecording(); _capture?.Dispose(); }
            catch { /* device was unplugged */ }
            _device?.Dispose();
            _capture = null;
            _device = null;
            _failed = false;
        }

        void Open()
        {
            try
            {
                using var all = new MMDeviceEnumerator();
                var id = ChosenId;
                _device = id != null ? all.GetDevice(id) : all.GetDefaultAudioEndpoint(_flow, Role.Multimedia);
                // A microphone only reports levels while something is capturing it
                if (_flow == DataFlow.Capture)
                {
                    _capture = new WasapiCapture(_device);
                    _capture.StartRecording();
                }
            }
            catch { _failed = true; }
        }

        public void Update(bool shown)
        {
            // Reopen every few seconds to follow unplugging and default device changes
            if (!shown || !_on() || ++_ticks % 100 == 0) Release();
            double peak = 0;
            if (shown && _on())
            {
                if (_device == null && !_failed) Open();
                try { if (!_failed && _device != null) peak = _device.AudioMeterInformation.MasterPeakValue * _volume() / 100.0; }
                catch { _failed = true; }
            }
            // Decibel scale from -50 to 0, rising at once and falling smoothly
            double target = peak > 0 ? Math.Clamp(1 + 20 * Math.Log10(peak) / 50, 0, 1) : 0;
            _level = Math.Max(target, _level - 0.06);
            _heard = target > 0.05 ? 12 : Math.Max(0, _heard - 1);
            int lit = (int)Math.Round(_level * Bars);
            for (int i = 0; i < Bars; i++) _bars[i].Fill = i < lit ? Ui.Accent : _unlit;
            _state.Text = !_on() ? "Off" : _failed ? "Device unavailable" : _heard > 0 ? "Receiving audio" : "No sound";
        }
    }
}
