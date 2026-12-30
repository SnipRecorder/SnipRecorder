using NAudio.Wave;
using Windows.Media.Editing;
using Windows.Media.MediaProperties;
using Windows.Media.Transcoding;
using Windows.Storage;

namespace SnipRecorder;

// Everything the editor changed. Pieces are source seconds; fades are output seconds.
sealed record Edit(List<(double A, double B)> Pieces, double Speed, double FadeIn, double FadeOut, double Volume,
    double MusicVolume, List<Clip> Audio)
{
    public double Length => Pieces.Sum(p => p.B - p.A) / Speed;

    // 0..1 loudness or brightness at time t of a clip that ends at 'end'
    public static double Gain(double t, double fadeIn, double fadeOut, double end) =>
        Math.Clamp(Math.Min(fadeIn > 0 ? t / fadeIn : 1, fadeOut > 0 ? (end - t) / fadeOut : 1), 0, 1);

    public bool Untouched(double duration) =>
        Pieces.Count == 1 && Pieces[0].A < 0.1 && duration - Pieces[0].B < 0.1 &&
        Speed == 1 && FadeIn == 0 && FadeOut == 0 && Volume == 1 && Audio.Count == 0;
}

// Renders an edit with Windows' own media pipeline. The audio is mixed here into one WAV.
static class Exporter
{
    const int Rate = 48000;

    public static async Task RenderAsync(StorageFile source, StorageFile target, Edit edit)
    {
        var temp = new List<string>();
        string Temp(string extension)
        {
            var path = Path.Combine(Path.GetTempPath(), $"snip_export_{Guid.NewGuid():N}{extension}");
            temp.Add(path);
            return path;
        }
        try
        {
            var profile = await MediaEncodingProfile.CreateFromFileAsync(source); // keeps size and 60 fps
            StorageFile? audio = null;
            if (edit.Volume > 0 || edit.Audio.Count > 0)
            {
                var wav = Temp(".wav");
                await Task.Run(() => Mix(source.Path, edit, wav));
                audio = await StorageFile.GetFileFromPathAsync(wav);
            }

            // Cuts and picture fades, still at normal speed
            var video = new MediaComposition();
            var original = await MediaClip.CreateFromFileAsync(source);
            foreach (var (a, b) in edit.Pieces)
            {
                var clip = original.Clone();
                clip.TrimTimeFromStart = TimeSpan.FromSeconds(a);
                var rest = original.OriginalDuration - TimeSpan.FromSeconds(b);
                clip.TrimTimeFromEnd = rest > TimeSpan.Zero ? rest : TimeSpan.Zero;
                clip.Volume = 0; // sound comes from the mixed WAV
                video.Clips.Add(clip);
            }
            AddFades(video, edit, profile.Video.Width, profile.Video.Height);

            if (edit.Speed != 1)
            {
                // Render once, relabel the file's clock to change speed, then render again with the sound
                var first = Temp(".mp4");
                File.Create(first).Dispose();
                var silent = await MediaEncodingProfile.CreateFromFileAsync(source);
                silent.Audio = null;
                silent.Video.Bitrate = silent.Video.Bitrate / 2 * 3; // less loss over two passes
                await Render(video, await StorageFile.GetFileFromPathAsync(first), silent);
                Retime(first, edit.Speed);
                video = new MediaComposition();
                video.Clips.Add(await MediaClip.CreateFromFileAsync(await StorageFile.GetFileFromPathAsync(first)));
            }

            if (audio == null) profile.Audio = null; // no audio track at all
            else
            {
                profile.Audio = AudioEncodingProperties.CreateAac(Rate, 2, 192000);
                video.BackgroundAudioTracks.Add(await BackgroundAudioTrack.CreateFromFileAsync(audio));
            }
            await Render(video, target, profile);
        }
        finally
        {
            foreach (var path in temp)
                try { File.Delete(path); } catch { /* still in use: Windows cleans temp later */ }
        }
    }

    static async Task Render(MediaComposition composition, StorageFile target, MediaEncodingProfile profile)
    {
        var result = await composition.RenderToFileAsync(target, MediaTrimmingPreference.Precise, profile);
        if (result != TranscodeFailureReason.None) throw new Exception(result.ToString());
    }

    // Fade to and from black: a stack of short black overlays with stepped opacity
    static void AddFades(MediaComposition composition, Edit edit, uint width, uint height)
    {
        var layer = new MediaOverlayLayer();
        void Ramp(double from, double length, bool fadeIn)
        {
            if (length <= 0) return;
            int steps = Math.Max(1, (int)Math.Round(length * 30));
            double step = length / steps;
            for (int i = 0; i < steps; i++)
            {
                // Times are output seconds; this composition is still at normal speed
                var black = MediaClip.CreateFromColor(Microsoft.UI.Colors.Black, TimeSpan.FromSeconds(step * edit.Speed));
                var overlay = new MediaOverlay(black, new Windows.Foundation.Rect(0, 0, width, height),
                    fadeIn ? 1 - (double)i / steps : (i + 1.0) / steps)
                {
                    Delay = TimeSpan.FromSeconds((from + i * step) * edit.Speed)
                };
                layer.Overlays.Add(overlay);
            }
        }
        Ramp(0, edit.FadeIn, true);
        Ramp(edit.Length - edit.FadeOut, edit.FadeOut, false);
        if (layer.Overlays.Count > 0) composition.OverlayLayers.Add(layer);
    }

    // Multiplies the MP4 time scales (mvhd and mdhd boxes), which plays the same frames faster or slower
    static void Retime(string path, double speed)
    {
        using var file = File.Open(path, FileMode.Open, FileAccess.ReadWrite);
        using var reader = new BinaryReader(file);
        uint Read() => System.Buffers.Binary.BinaryPrimitives.ReverseEndianness(reader.ReadUInt32());
        void Walk(long at, long end)
        {
            while (at + 8 <= end)
            {
                file.Position = at;
                long size = Read();
                var type = System.Text.Encoding.ASCII.GetString(reader.ReadBytes(4));
                long header = 8;
                if (size == 1) { size = (long)Read() << 32; size |= Read(); header = 16; }
                else if (size == 0) size = end - at;
                if (size < header) return;
                if (type is "moov" or "trak" or "mdia") Walk(at + header, at + size);
                else if (type is "mvhd" or "mdhd")
                {
                    file.Position = at + header;
                    int version = reader.ReadByte();
                    long field = at + header + (version == 1 ? 20 : 12);
                    file.Position = field;
                    uint scale = (uint)Math.Round(Read() * speed);
                    file.Position = field;
                    file.Write(BitConverter.GetBytes(System.Buffers.Binary.BinaryPrimitives.ReverseEndianness(scale)));
                }
                at += size;
            }
        }
        Walk(0, file.Length);
    }

    // Recording (cut, stretched without changing pitch, faded) plus the imported audio
    static void Mix(string recording, Edit edit, string wav)
    {
        using var voice = edit.Volume > 0 ? Pcm.Open(recording) : null;
        // One reader per clip, because readers only move forward
        var music = edit.Audio.Select(c => (Clip: c, Pcm: Pcm.Open(c.Path) ?? throw new Exception("Could not read " + Path.GetFileName(c.Path)))).ToList();
        using var writer = new WaveFileWriter(wav, new WaveFormat(Rate, 16, 2));

        // Frame i of the recording after cuts, before the speed change
        (float L, float R) Cut(long i)
        {
            if (voice == null || i < 0) return default;
            double t = (double)i / Rate;
            foreach (var (a, b) in edit.Pieces)
            {
                if (t < b - a) return voice.At(a + t);
                t -= b - a;
            }
            return default;
        }

        // Overlap-add of 40 ms grains. When the speed changes, each grain is nudged to line up with the last one.
        const int Grain = 1920, Hop = Grain / 2, Search = 480;
        long total = (long)(edit.Length * Rate), previous = 0;
        var tail = new (float L, float R)[Hop];
        var output = new float[Hop * 2];
        for (long done = 0, k = 0; done < total; done += Hop, k++)
        {
            long ideal = (long)(done * edit.Speed), at = ideal;
            if (voice != null && edit.Speed != 1 && k > 0)
            {
                double best = double.MinValue;
                for (int d = -Search; d <= Search; d += 8)
                {
                    double score = 0;
                    for (int n = 0; n < Hop; n += 8) score += Cut(ideal + d + n).L * Cut(previous + Hop + n).L;
                    if (score > best) { best = score; at = ideal + d; }
                }
            }
            previous = at;
            for (int n = 0; n < Grain; n++)
            {
                var x = Cut(at + n);
                float w = (float)(0.5 - 0.5 * Math.Cos(2 * Math.PI * n / Grain));
                if (n >= Hop) { tail[n - Hop] = (x.L * w, x.R * w); continue; }
                if (k == 0) w = 1;
                double t = (double)(done + n) / Rate;
                double gain = edit.Volume * Edit.Gain(t, edit.FadeIn, edit.FadeOut, edit.Length);
                double l = (tail[n].L + x.L * w) * gain, r = (tail[n].R + x.R * w) * gain;
                foreach (var (c, pcm) in music)
                {
                    if (t < c.At || t >= c.End) continue;
                    double into = t - c.At;
                    var m = pcm.At(c.From + into);
                    double level = edit.MusicVolume * Edit.Gain(into, c.FadeIn, c.FadeOut, c.Length);
                    l += m.L * level;
                    r += m.R * level;
                }
                output[n * 2] = (float)Math.Clamp(l, -1, 1);
                output[n * 2 + 1] = (float)Math.Clamp(r, -1, 1);
            }
            writer.WriteSamples(output, 0, (int)Math.Min(Hop, total - done) * 2);
        }
        foreach (var (_, pcm) in music) pcm.Dispose();
    }

    // Streams an audio track and reads it at any recent or later time, resampling as it goes
    sealed class Pcm : IDisposable
    {
        readonly MediaFoundationReader _reader;
        readonly ISampleProvider _samples;
        readonly int _channels, _rate;
        readonly (float L, float R)[] _ring;
        readonly float[] _block;
        long _count;
        bool _ended;

        Pcm(string path)
        {
            _reader = new MediaFoundationReader(path);
            _samples = _reader.ToSampleProvider();
            _channels = _samples.WaveFormat.Channels;
            _rate = _samples.WaveFormat.SampleRate;
            _ring = new (float, float)[_rate * 4];
            _block = new float[4096 * _channels];
        }

        public static Pcm? Open(string path)
        {
            try { return new Pcm(path); }
            catch { return null; } // no audio track
        }

        public (float L, float R) At(double seconds)
        {
            double position = seconds * _rate;
            long i = (long)position;
            while (!_ended && _count <= i + 1) Fill();
            float f = (float)(position - i);
            var a = Frame(i);
            var b = Frame(i + 1);
            return (a.L + (b.L - a.L) * f, a.R + (b.R - a.R) * f);
        }

        (float L, float R) Frame(long i) => i >= 0 && i < _count && i >= _count - _ring.Length ? _ring[i % _ring.Length] : default;

        void Fill()
        {
            int read = _samples.Read(_block, 0, _block.Length);
            if (read == 0) { _ended = true; return; }
            for (int n = 0; n + _channels <= read; n += _channels)
                _ring[_count++ % _ring.Length] = (_block[n], _block[n + (_channels > 1 ? 1 : 0)]);
        }

        public void Dispose() => _reader.Dispose();
    }
}
