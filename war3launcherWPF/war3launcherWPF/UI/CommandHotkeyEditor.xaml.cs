using System.Windows;
using System.Windows.Controls;
using war3launcherWPF.Config;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class CommandHotkeyEditor : UserControl
{
    private static readonly (int Index, string Key)[] QwerSlots =
    {
        (4, "D"), (5, "F"), (8, "Q"), (9, "W"), (10, "E"), (11, "R")
    };

    public CommandHotkeyEditor() => InitializeComponent();

    private WfeSettings? GetWfe() =>
        DataContext is MainViewModel vm ? vm.Wfe : CatalogUiHelpers.GetBoundProperty<WfeSettings>(DataContext, "Wfe");

    private void CommitWfe(WfeSettings wfe)
    {
        if (DataContext is MainViewModel model)
            model.Wfe = wfe.Copy();
    }

    public bool ApplyAbilityQwerPreset()
    {
        var wfe = GetWfe();
        if (wfe?.CommandBindings is not { Length: >= 12 }) return false;
        int limit = Math.Min(wfe.CommandBindings.Length, 18);
        for (int i = 0; i < limit; i++)
        {
            if (i is 4 or 5 or 8 or 9 or 10 or 11) continue;
            var k = WfeCommandBinding.Parse(wfe.CommandBindings[i].Key);
            if (k.Modifiers == 0 && k.Code is 'Q' or 'W' or 'E' or 'R' or 'D' or 'F')
                wfe.CommandBindings[i].Key = "";
        }
        foreach (var (index, key) in QwerSlots)
            wfe.CommandBindings[index].Key = key;
        CommitWfe(wfe);
        return true;
    }

    private bool SetSmartCastRange(int start, int end, bool enabled)
    {
        var wfe = GetWfe();
        if (wfe?.CommandBindings is not { } bindings || bindings.Length < end) return false;
        for (int i = start; i < end; i++)
            bindings[i].SmartCast = enabled;
        CommitWfe(wfe);
        return true;
    }

    public bool SetAbilitySmartCastAll(bool enabled) => SetSmartCastRange(0, 12, enabled);
    public bool SetItemSmartCastAll(bool enabled) => SetSmartCastRange(12, 18, enabled);

    private void AbilityPresetQwer_Click(object sender, RoutedEventArgs e) => ApplyAbilityQwerPreset();
    private void AbilitySmartCastAllOn_Click(object sender, RoutedEventArgs e) => SetAbilitySmartCastAll(true);
    private void AbilitySmartCastAllOff_Click(object sender, RoutedEventArgs e) => SetAbilitySmartCastAll(false);
    private void ItemSmartCastAllOn_Click(object sender, RoutedEventArgs e) => SetItemSmartCastAll(true);
    private void ItemSmartCastAllOff_Click(object sender, RoutedEventArgs e) => SetItemSmartCastAll(false);

    private void Defaults_Click(object sender, RoutedEventArgs e)
    {
        var wfe = GetWfe();
        if (wfe == null) return;
        wfe.HotkeysHeroesOnly = false;
        wfe.EnforceHotkeys = false;
        wfe.SelfCastKey = "";
        wfe.AutocastToggleKey = "";
        foreach (var binding in wfe.CommandBindings) { binding.Key = ""; binding.SmartCast = false; }
        CommitWfe(wfe);
    }
}
