namespace war3launcherWPF.Config;

// 0 keeps the original launch mode; 1–4 use the shared window controller.
// 5/6 select the native window/fullscreen launch flags without resizing later.
public sealed class StartupWindowSettings
{
    public int Mode { get; set; }
    public int Width { get; set; } = 1280;
    public int Height { get; set; } = 960;
    public bool CustomPosition { get; set; }
    public int X { get; set; }
    public int Y { get; set; }
    [System.Text.Json.Serialization.JsonIgnore]
    public bool Valid => Mode is >= 0 and <= 6 && Width is >= 320 and <= 16384 &&
        Height is >= 200 and <= 16384 && X is >= -32768 and <= 32767 && Y is >= -32768 and <= 32767;
    public StartupWindowSettings Copy() => (StartupWindowSettings)MemberwiseClone();
}
