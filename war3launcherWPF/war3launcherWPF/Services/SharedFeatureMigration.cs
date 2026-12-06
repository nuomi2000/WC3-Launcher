using war3launcherWPF.Config;
using System.IO;
namespace war3launcherWPF.Services;
internal static class SharedFeatureMigration
{
    internal static bool Apply(AppConfig config,string basePath,Action<string>? warning=null)
    {
        if(config.SharedFeatures?.MigrationVersion>=2)return false;
        bool found=false,mouse=false,fullscreen=false;
        StartupWindowSettings? layout=null;
        string? launch=new[]{Path.Combine(basePath,"war3launch","bin","EverConfig.cfg"),Path.Combine(SodaFatRuntime.GetRuntimeDirectory(basePath),"bin","EverConfig.cfg")}.FirstOrDefault(File.Exists);
        if(launch!=null)try{
            if(new FileInfo(launch).Length>1024*1024)throw new InvalidDataException("舊啟動設定超過讀取範圍。");
            var ini=IniSettingsFile.Read(launch);
            if(Flag(ini.Get("MapTest","LaunchWindowed"),out bool windowed)){
                if(Flag(ini.Get("MapTest","LaunchLockingMouse"),out bool locked)){mouse=windowed&&locked;found|=mouse;}
                if(Flag(ini.Get("MapTest","LaunchFullWindowed"),out bool full)){fullscreen=windowed&&full;found|=fullscreen;}
                if(windowed&&Flag(ini.Get("MapTest","LaunchFixedRatioWindowed"),out bool ratio)&&ratio){layout=new(){Mode=3};found=true;}
            }
        }catch(Exception error)when(error is IOException or UnauthorizedAccessException or ArgumentException){warning?.Invoke("未匯入舊視窗設定，原檔保留："+error.Message);}
        string? font=new[]{Path.Combine(basePath,"War3FixFont.json"),Path.Combine(basePath,"war3launch","War3FixFont","War3FixFont.json"),Path.Combine(basePath,"war3launch","War3FixFont.json")}.FirstOrDefault(File.Exists);
        if(font!=null)try{
            if(new FileInfo(font).Length>1024*1024)throw new InvalidDataException("舊疊字修復設定超過讀取範圍。");
            var settings=FontFixSettings.Load(font);found|=settings.LockCursor||settings.AutoApplyWindow;mouse|=settings.LockCursor;
            fullscreen|=settings.AutoApplyWindow&&settings.WindowMode==FontWindowMode.FullScreen;
            if(settings.AutoApplyWindow)layout=new(){Mode=(int)settings.WindowMode+1,Width=settings.Width,Height=settings.Height,CustomPosition=settings.UseCustomPosition,X=settings.X,Y=settings.Y};
        }catch(Exception error)when(error is IOException or UnauthorizedAccessException or ArgumentException or System.Text.Json.JsonException){warning?.Invoke("未匯入舊疊字修復偏好，原檔保留："+error.Message);}
        if(!found&&config.SharedFeatures?.MigrationVersion!=1)return false;
        var shared=config.SharedFeatures?.Copy()??new();var current=shared.Resolve(config);
        // A disabled master must not freeze its saved WFE mouse preference into
        // an authoritative false value. Only independent active sources need
        // a new override; otherwise keep the legacy gated preference nullable.
        if(mouse)shared.MouseLock??=true;
        if(fullscreen)shared.AutoFullScreen??=true;
        if(shared.StartupWindow==null){
            // A saved borderless opt-out remains authoritative. Other old font
            // modes are independent and replace the competing startup action.
            layout??=new(){Mode=shared.AutoFullScreen??current.AutoFullScreen?1:0};
            if(layout.Mode==1&&shared.AutoFullScreen==false)layout.Mode=0;
            shared.StartupWindow=layout;
        }
        shared.MigrationVersion=2;config.SharedFeatures=shared;return true;
    }
    private static bool Flag(string? text,out bool value){value=text=="1";return text is "0" or "1";}
}
