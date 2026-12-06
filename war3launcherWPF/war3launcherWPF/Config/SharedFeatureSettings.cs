using System.Text.Json.Serialization;
namespace war3launcherWPF.Config;

// Null retains the existing preference and backend precedence. Only explicit
// edits create an authoritative shared value; old opt-outs remain recoverable.
public sealed class SharedFeatureSettings
{
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)] public int MigrationVersion {get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)] public bool? UnlockFPS {get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)] public bool? ShowFPS {get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)] public int? FpsLimit {get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)] public int? RefreshRate {get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)] public bool? UnlockMapSize {get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)] public bool? MouseLock {get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)] public bool? DisablePause {get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)] public bool? AutoFullScreen {get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)] public StartupWindowSettings? StartupWindow {get;set;}
    [JsonIgnore] public bool IsEmpty=>MigrationVersion==0&&UnlockFPS==null&&ShowFPS==null&&FpsLimit==null&&RefreshRate==null&&UnlockMapSize==null&&MouseLock==null&&DisablePause==null&&AutoFullScreen==null&&StartupWindow==null;
    [JsonIgnore] public string? ValidationError=>MigrationVersion<0?"共用設定版本無效。":FpsLimit is int fps&&fps!=0&&(fps<20||fps>1000)?"FPS 上限請設為 0（不限）或 20–1000。":RefreshRate is <0 or >1000?"更新頻率請設為 0（自動）或 1–1000。":StartupWindow is {Valid:false}?"請檢查啟動視窗的大小與座標。":null;
    public static SharedFeatureSettings Defaults()=>new(){MigrationVersion=2,UnlockFPS=true,ShowFPS=true,FpsLimit=300,RefreshRate=0,UnlockMapSize=true,MouseLock=false,DisablePause=false,AutoFullScreen=false,StartupWindow=new()};
    public SharedFeatureSettings Copy(){var copy=(SharedFeatureSettings)MemberwiseClone();copy.StartupWindow=StartupWindow?.Copy();return copy;}
    public readonly record struct Values(bool UnlockFPS,bool ShowFPS,int FpsLimit,int RefreshRate,bool UnlockMapSize,bool MouseLock,bool DisablePause,bool AutoFullScreen);
    public Values Resolve(AppConfig config)
    {
        var wfe=config.Wfe;var helper=config.WarcraftHelper;
        bool graphics=config.Cheat&&wfe.Graphics;
        return new(UnlockFPS??(graphics||helper.UnlockFPS),ShowFPS??(graphics?wfe.FpsDisplay:helper.ShowFPS),
            FpsLimit??(graphics?wfe.GraphicsFpsLimit:helper.FpsLimit?helper.TargetFps:0),RefreshRate??(graphics?wfe.GraphicsRefreshRate:0),
            UnlockMapSize??(helper.UnlockMapSize||config.Cheat&&wfe.RemoveMapSizeLimit),
            MouseLock??(config.Cheat&&wfe.MouseLock),DisablePause??(config.Cheat&&wfe.DisablePause||config.ShowUnitInfo&&config.UnitInfo.DisableSinglePlayerPause),
            StartupWindow is {} startup?startup.Mode==1:AutoFullScreen??helper.AutoFullScreen);
    }
    public WfeSettings ProjectWfe(WfeSettings original)
    {
        var result=original.Copy();
        if(ShowFPS is bool show)result.FpsDisplay=show;
        if(FpsLimit is int limit)result.GraphicsFpsLimit=limit;
        if(RefreshRate is int rate)result.GraphicsRefreshRate=rate;
        if(UnlockMapSize is bool map)result.RemoveMapSizeLimit=map;
        if(MouseLock is bool mouse)result.MouseLock=mouse;
        if(DisablePause is bool pause)result.DisablePause=pause;
        return result;
    }
}
