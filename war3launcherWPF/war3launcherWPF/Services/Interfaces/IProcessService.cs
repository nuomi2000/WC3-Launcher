namespace war3launcherWPF.Services.Interfaces;

public interface IProcessService
{
    void StartProcessAsUser(string applicationPath, string arguments, Action? prepare = null) =>
        StartProcessAsUser(applicationPath, arguments, prepare, null);

    void StartProcessAsUser(string applicationPath, string arguments, Action? prepare, string? workingDirectory) =>
        StartProcessAsUser(applicationPath, arguments, prepare);
}
