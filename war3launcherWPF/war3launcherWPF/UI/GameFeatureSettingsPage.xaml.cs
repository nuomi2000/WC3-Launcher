using System.Windows;
using System.Windows.Controls;
using war3launcherWPF.Config;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public enum GameFeature { Platform, Trade, Fullscreen, MapReveal }

public partial class GameFeatureSettingsPage : UserControl
{
    public event Action? BackRequested;
    public event Action? CameraRequested;
    public event Action? OpenRpgSavesRequested;
    public GameFeature Feature { get; }

    public GameFeatureSettingsPage(GameFeature feature)
    {
        InitializeComponent();
        Feature = feature;
        heading.Text = feature switch
        {
            GameFeature.Platform => "平台參數模擬",
            GameFeature.Trade => "交易顯示",
            GameFeature.MapReveal => "開圖功能",
            _ => "全螢幕切換"
        };
        (feature switch
        {
            GameFeature.Platform => platformSection,
            GameFeature.Trade => tradeSection,
            GameFeature.MapReveal => mapRevealSection,
            _ => fullscreenSection
        }).Visibility = Visibility.Visible;
        if (feature == GameFeature.MapReveal)
        {
            mapToggleKeyBox.ItemsSource = CatalogUiHelpers.FunctionAndZoomKeyChoices;
            mapFogKeyBox.ItemsSource = CatalogUiHelpers.FunctionAndZoomKeyChoices;
        }
    }

    public bool HasInvalidInput => NumericInputs.Any(Validation.GetHasError);

    private TextBox[] NumericInputs => Feature switch
    {
        GameFeature.Platform => [levelBox, rankMinimumBox, rankMaximumBox, fixedRankBox, legacyItemCountBox],
        GameFeature.Trade => [tradeDurationBox],
        GameFeature.MapReveal => [],
        _ => [fullscreenPercentBox]
    };

    private void OpenRpgSaves_Click(object sender, RoutedEventArgs e) => OpenRpgSavesRequested?.Invoke();
    private void Camera_Click(object sender, RoutedEventArgs e) => CameraRequested?.Invoke();
    private void Back_Click(object sender, RoutedEventArgs e) => BackRequested?.Invoke();

    private void Defaults_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model) return;
        switch (Feature)
        {
            case GameFeature.Platform: model.PlatformSimulation = new PlatformSimulationSettings(); break;
            case GameFeature.Trade: model.TradeDisplay = new TradeDisplaySettings(); break;
            case GameFeature.Fullscreen:
                model.Fullscreen = new FullScreenSettings();
                model.Wfe.UtilityWindowModeKey = new WfeSettings().UtilityWindowModeKey;
                model.Wfe = model.Wfe.Copy();
                break;
            case GameFeature.MapReveal: model.MapReveal = new MapRevealSettings(); break;
        }
    }
}
