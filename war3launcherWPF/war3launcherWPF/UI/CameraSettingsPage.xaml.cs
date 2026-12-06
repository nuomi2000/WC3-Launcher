using System;
using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using war3launcherWPF.Config;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class CameraSettingsPage : UserControl
{
    public event Action? BackRequested;
    public bool HasInvalidInput => CatalogUiHelpers.HasValidationError(this);

    public CameraSettingsPage()
    {
        InitializeComponent();
        mapIncreaseKeyBox.ItemsSource = CatalogUiHelpers.FunctionAndZoomKeyChoices;
        mapDecreaseKeyBox.ItemsSource = CatalogUiHelpers.FunctionAndZoomKeyChoices;
    }

    private WfeSettings? ResolveWfe() =>
        DataContext is MainViewModel vm ? vm.Wfe : CatalogUiHelpers.GetBoundProperty<WfeSettings>(DataContext, "Wfe");

    public void ResetDefaults()
    {
        if (DataContext == null) return;
        var mapReveal = DataContext is MainViewModel vm
            ? vm.MapReveal
            : CatalogUiHelpers.GetBoundProperty<MapRevealSettings>(DataContext, "MapReveal");
        if (mapReveal != null)
        {
            var d = new MapRevealSettings();
            mapReveal.CameraEnabled = d.CameraEnabled;
            mapReveal.IncreaseKey = d.IncreaseKey;
            mapReveal.DecreaseKey = d.DecreaseKey;
            mapReveal.CameraStep = d.CameraStep;
        }
        var wfe = ResolveWfe();
        if (wfe != null)
        {
            var d = new WfeSettings();
            wfe.CameraModifiable = d.CameraModifiable;
            wfe.CameraDefaultDistance = d.CameraDefaultDistance;
            wfe.CameraDefaultHeight = d.CameraDefaultHeight;
            wfe.CameraDefaultIncline = d.CameraDefaultIncline;
            wfe.CameraDefaultRotation = d.CameraDefaultRotation;
            wfe.CameraOverrideKey = d.CameraOverrideKey;
            wfe.CameraRestoreKey = d.CameraRestoreKey;
            wfe.CameraDistanceKey = d.CameraDistanceKey;
            wfe.CameraHeightKey = d.CameraHeightKey;
            wfe.CameraInclineKey = d.CameraInclineKey;
            wfe.CameraRotationKey = d.CameraRotationKey;
            wfe.CameraDistanceStep = d.CameraDistanceStep;
            wfe.CameraHeightStep = d.CameraHeightStep;
            wfe.CameraInclineStep = d.CameraInclineStep;
            wfe.CameraRotationStep = d.CameraRotationStep;
            wfe.CameraFarZ = d.CameraFarZ;
            wfe.CameraFogZ = d.CameraFogZ;
            wfe.CameraDistanceMin = d.CameraDistanceMin;
            wfe.CameraDistanceMax = d.CameraDistanceMax;
            wfe.CameraHeightMin = d.CameraHeightMin;
            wfe.CameraHeightMax = d.CameraHeightMax;
            if (DataContext is MainViewModel model)
            {
                if (mapReveal != null) model.MapReveal = mapReveal.Copy();
                model.Wfe = wfe.Copy();
            }
        }
    }

    private void Back_Click(object sender, RoutedEventArgs e) => BackRequested?.Invoke();
    private void Defaults_Click(object sender, RoutedEventArgs e) => ResetDefaults();

    private void DistancePreset_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string raw } &&
            double.TryParse(raw, NumberStyles.Float, CultureInfo.InvariantCulture, out double d))
            ApplyDistancePreset(d);
    }

    public bool ApplyDistancePreset(double distance)
    {
        if (DataContext == null || distance is < 100 or > 100000) return false;
        var wfe = ResolveWfe();
        if (wfe == null) return false;
        wfe.CameraModifiable = true;
        wfe.CameraDefaultDistance = distance;
        if (wfe.CameraDistanceMin > distance) wfe.CameraDistanceMin = Math.Min(250, distance);
        if (wfe.CameraDistanceMax < distance) wfe.CameraDistanceMax = Math.Max(10000, distance);
        wfe.CameraFarZ = Math.Max(wfe.CameraFarZ, Math.Max(5000, distance * 3.0));
        if (DataContext is MainViewModel model) model.Wfe = wfe.Copy();
        CameraModifiableBox.IsChecked = true;
        CameraDefaultDistanceBox.Text = distance.ToString(CultureInfo.InvariantCulture);
        CameraFarZBox.Text = wfe.CameraFarZ.ToString(CultureInfo.InvariantCulture);
        CameraDistanceMinBox.Text = wfe.CameraDistanceMin.ToString(CultureInfo.InvariantCulture);
        CameraDistanceMaxBox.Text = wfe.CameraDistanceMax.ToString(CultureInfo.InvariantCulture);
        return true;
    }
}
