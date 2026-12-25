using System.Runtime.InteropServices;

namespace SnipRecorder;

// Dashed border around the area being recorded, like Snipping Tool.
// It is a click-through native window that is left out of the recording.
sealed class RecordingFrame
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct WNDCLASS
    {
        public uint style;
        public IntPtr lpfnWndProc;
        public int cbClsExtra, cbWndExtra;
        public IntPtr hInstance, hIcon, hCursor, hbrBackground;
        public string? lpszMenuName;
        public string lpszClassName;
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern ushort RegisterClassW(ref WNDCLASS c);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr CreateWindowExW(uint ex, string cls, string? title, uint style, int x, int y, int w, int h,
        IntPtr parent, IntPtr menu, IntPtr instance, IntPtr param);
    [DllImport("user32.dll")] static extern bool DestroyWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] static extern int SetWindowRgn(IntPtr h, IntPtr rgn, bool redraw);
    [DllImport("user32.dll")] static extern bool SetLayeredWindowAttributes(IntPtr h, uint key, byte alpha, uint flags);
    [DllImport("user32.dll")] static extern bool SetWindowDisplayAffinity(IntPtr h, uint affinity);
    [DllImport("gdi32.dll")] static extern IntPtr CreateSolidBrush(uint color);
    [DllImport("gdi32.dll")] static extern IntPtr CreateRectRgn(int l, int t, int r, int b);
    [DllImport("gdi32.dll")] static extern int CombineRgn(IntPtr dest, IntPtr a, IntPtr b, int mode);
    [DllImport("gdi32.dll")] static extern bool DeleteObject(IntPtr o);

    const int Thick = 3, Dash = 14, Gap = 6;
    static readonly HashSet<string> Registered = new();
    IntPtr _window;

    public void Show(System.Drawing.Rectangle area)
    {
        Hide();
        // Just outside the area, but never off the desktop
        var screen = Monitors.Desktop;
        var outer = System.Drawing.Rectangle.Inflate(area, Thick, Thick);
        outer.Intersect(screen);

        var hex = Ui.Themes[Settings.Theme].A;
        var name = "SnipFrame" + hex[1..];
        if (Registered.Add(name))
        {
            uint rgb = Convert.ToUInt32(hex[1..], 16);
            var c = new WNDCLASS
            {
                lpfnWndProc = NativeLibrary.GetExport(NativeLibrary.Load("user32.dll"), "DefWindowProcW"),
                hbrBackground = CreateSolidBrush((rgb >> 16) | (rgb & 0xFF00) | ((rgb & 0xFF) << 16)), // 0x00BBGGRR
                lpszClassName = name
            };
            RegisterClassW(ref c);
        }

        // topmost | tool window | layered | click-through | no focus
        _window = CreateWindowExW(0x8 | 0x80 | 0x80000 | 0x20 | 0x08000000, name, null, 0x80000000,
            outer.X, outer.Y, outer.Width, outer.Height, 0, 0, 0, 0);
        if (_window == 0) return;
        SetLayeredWindowAttributes(_window, 0, 255, 2);
        SetWindowDisplayAffinity(_window, 0x11);
        SetWindowRgn(_window, Dashes(outer.Width, outer.Height), true); // Windows owns the region now
        ShowWindow(_window, 8); // show without activating
    }

    static IntPtr Dashes(int w, int h)
    {
        var region = CreateRectRgn(0, 0, 0, 0);
        void Add(int l, int t, int r, int b)
        {
            var part = CreateRectRgn(l, t, r, b);
            CombineRgn(region, region, part, 2); // union
            DeleteObject(part);
        }
        for (int x = 0; x < w; x += Dash + Gap) { Add(x, 0, Math.Min(w, x + Dash), Thick); Add(x, h - Thick, Math.Min(w, x + Dash), h); }
        for (int y = 0; y < h; y += Dash + Gap) { Add(0, y, Thick, Math.Min(h, y + Dash)); Add(w - Thick, y, w, Math.Min(h, y + Dash)); }
        return region;
    }

    public void Hide()
    {
        if (_window != 0) DestroyWindow(_window);
        _window = 0;
    }
}
