using war3launcherWPF.Constants;

namespace war3launcherWPF.Services;

public static class RendererModes
{
    public static int FromEngine(string? engine) => engine switch { "Direct3D 9" => 1, "Direct3D 8" => 2, _ => 0 };
    public static string Engine(int index) => index switch { 1 => "Direct3D 9", 2 => "Direct3D 8", _ => "OpenGL" };
    public static int FromMode(string? mode) => mode switch { AppConstants.PerformanceMode => 1, AppConstants.CompatibilityMode => 2, _ => 0 };
    public static string Mode(int index) => index switch { 1 => AppConstants.PerformanceMode, 2 => AppConstants.CompatibilityMode, _ => AppConstants.StableMode };
}
