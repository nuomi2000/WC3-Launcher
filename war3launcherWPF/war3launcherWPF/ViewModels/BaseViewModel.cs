using System.ComponentModel;
using System.Runtime.CompilerServices;

namespace war3launcherWPF.ViewModels;

public abstract class BaseViewModel : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;

    protected virtual void OnPropertyChanged([CallerMemberName] string? propertyName = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(propertyName));

    protected bool SetProperty<T>(ref T field, T value, [CallerMemberName] string? propertyName = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value)) return false;
        field = value;
        OnPropertyChanged(propertyName);
        return true;
    }

    protected bool SetValue<T>(T current, T value, Action<T> assign, [CallerMemberName] string? propertyName = null)
    {
        if (EqualityComparer<T>.Default.Equals(current, value)) return false;
        assign(value);
        OnPropertyChanged(propertyName);
        return true;
    }

    protected void SetProperties(Action propertyUpdates)
    {
        var originalHandler = PropertyChanged;
        PropertyChanged = null;
        try { propertyUpdates(); }
        finally { PropertyChanged = originalHandler; OnPropertyChanged(string.Empty); }
    }
}
