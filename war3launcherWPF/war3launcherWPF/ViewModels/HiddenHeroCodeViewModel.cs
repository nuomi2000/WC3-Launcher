namespace war3launcherWPF.ViewModels;

public class HiddenHeroCodeViewModel : BaseViewModel
{
    public string TriggerVariable { get; set; } = string.Empty;
    public int PlayerNumber { get; set; }
    public string Password { get; set; } = string.Empty;
    public List<int> PlayerNumbers { get; set; } = new();
    public string PlayerNumbersText => string.Join(", ", PlayerNumbers);
}
