using System.Runtime.InteropServices;
using Bounds = System.Drawing.Rectangle;

namespace SnipRecorder;

public record Monitor(string Device, Bounds Bounds);

// All connected screens, in physical pixels on the Windows desktop.
static class Monitors
{
    [StructLayout(LayoutKind.Sequential)] struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct MONITORINFOEX
    {
        public int cbSize;
        public RECT rcMonitor, rcWork;
        public uint dwFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string szDevice;
    }
    delegate bool Proc(IntPtr monitor, IntPtr dc, IntPtr rect, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumDisplayMonitors(IntPtr dc, IntPtr clip, Proc proc, IntPtr data);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool GetMonitorInfoW(IntPtr monitor, ref MONITORINFOEX info);

    public static List<Monitor> All()
    {
        var list = new List<Monitor>();
        EnumDisplayMonitors(0, 0, (h, _, _, _) =>
        {
            var i = new MONITORINFOEX { cbSize = Marshal.SizeOf<MONITORINFOEX>() };
            if (GetMonitorInfoW(h, ref i))
            {
                var r = i.rcMonitor;
                list.Add(new(i.szDevice, Bounds.FromLTRB(r.Left, r.Top, r.Right, r.Bottom)));
            }
            return true;
        }, 0);
        return list.OrderBy(m => m.Bounds.X).ThenBy(m => m.Bounds.Y).ToList();
    }

    // The rectangle that holds every screen
    public static Bounds Desktop => All().Select(m => m.Bounds).Aggregate(Bounds.Union);
}
