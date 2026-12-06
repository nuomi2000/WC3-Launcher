namespace war3launcherWPF.ViewModels;

public class MapInfoViewModel : BaseViewModel
{
    private bool _isFavorite;
    private string _launchPresetLabel = "沿用全域設定";

    public string FileName { get; set; } = string.Empty;
    public string MapName { get; set; } = string.Empty;
    public string Author { get; set; } = string.Empty;
    public string Description { get; set; } = string.Empty;
    public string MapType { get; set; } = string.Empty;
    public string PlayerCount { get; set; } = string.Empty;
    public string FilePath { get; set; } = string.Empty;
    public string FileSize { get; set; } = string.Empty;
    public string ModifiedDate { get; set; } = string.Empty;
    public long FileSizeBytes { get; set; }
    public DateTime LastModified { get; set; }
    public bool HasDzApi { get; set; }
    public bool HasYdweJapi { get; set; }
    public bool HasLua { get; set; }
    public bool HasCloudScript { get; set; }
    public bool IsProtected { get; set; }
    public bool IsFavorite { get => _isFavorite; set => SetProperty(ref _isFavorite, value); }
    public string LaunchPresetLabel { get => _launchPresetLabel; set => SetProperty(ref _launchPresetLabel, value); }
}
