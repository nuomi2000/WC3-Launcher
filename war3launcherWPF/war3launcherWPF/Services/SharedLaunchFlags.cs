using war3launcherWPF.Config;
using System.IO;
using System.Text.Json;
using war3launcherWPF.Constants;
namespace war3launcherWPF.Services;
internal static class SharedLaunchFlags
{
    private static readonly AsyncLocal<bool> ExplicitWrite=new();
    internal static async Task WithExplicitConfiguration(Func<Task> write)
    {
        bool previous=ExplicitWrite.Value;ExplicitWrite.Value=true;
        try{await write().ConfigureAwait(false);}finally{ExplicitWrite.Value=previous;}
    }
    internal static void ApplySaved(IniSettingsFile ini,string basePath){if(!ExplicitWrite.Value)Apply(ini,ReadSaved(basePath));}
    internal static void Apply(IniSettingsFile ini,SharedFeatureSettings? shared)
    {
        if(shared==null)return;
        if(shared.MouseLock.HasValue||shared.MigrationVersion>=1)ini.Set("MapTest","LaunchLockingMouse","0");
        if(shared.AutoFullScreen.HasValue){ini.Set("MapTest","LaunchFullWindowed","0");if(shared.AutoFullScreen.Value)ini.Set("MapTest","LaunchWindowed","1");}
        if(shared.StartupWindow is {} layout){ini.Set("MapTest","LaunchFullWindowed","0");ini.Set("MapTest","LaunchFixedRatioWindowed","0");if(layout.Mode!=0)ini.Set("MapTest","LaunchWindowed",layout.Mode==6?"0":"1");}
    }
    internal static SharedFeatureSettings? ReadSaved(string basePath)
    {
        try{
            using var file=new FileStream(Path.Combine(basePath,AppConstants.ConfigFileName),FileMode.Open,FileAccess.Read,FileShare.Read|FileShare.Delete);
            if(file.Length>1024*1024)return null;
            using var document=JsonDocument.Parse(file,new JsonDocumentOptions{MaxDepth=64});
            if(document.RootElement.ValueKind!=JsonValueKind.Object||!document.RootElement.TryGetProperty("SharedFeatures",out var node)||node.ValueKind==JsonValueKind.Null)return null;
            var settings=JsonSerializer.Deserialize<SharedFeatureSettings>(node.GetRawText());return settings?.ValidationError==null?settings:null;
        }catch(Exception error)when(error is IOException or UnauthorizedAccessException or JsonException){return null;}
    }
}
