using System.IO;
using war3launcherWPF.Config;
namespace war3launcherWPF.Services;
internal static class SharedChatMigration
{
    internal static bool Apply(AppConfig config,string basePath,Action<string>? warning=null,bool importLegacy=true,bool requireLegacySource=false)
    {
        if(config.SharedChat!=null)return false;
        ChatState? old=null;
        string? source=importLegacy?new[]{Path.Combine(basePath,ChatSettings.FileName),Path.Combine(basePath,"war3launch",ChatSettings.FileName)}.FirstOrDefault(File.Exists):null;
        if(requireLegacySource&&source==null)return false;
        try{if(source!=null){if(new FileInfo(source).Length>1024*1024)throw new InvalidDataException("聊天設定過大。");old=ChatSettings.Load(source);}}
        catch(Exception error)when(error is IOException or UnauthorizedAccessException or System.Text.Json.JsonException){warning?.Invoke("原聊天設定保留，未自動匯入："+error.Message);return false;}
        var shared=new SharedChatSettings{Config=old?.Config??new(),NativeSendToAll=config.Wfe.QuickChatSendToAll};
        // Page-only defaults stay page-only. Missing legacy chat files must not
        // create new globally active Windows shortcuts.
        foreach(var row in old?.Hotkeys??[])shared.Bindings.Add(new(){Name=row.Name,Key=row.Key,Text=row.Text,Enabled=row.Enabled,Backend=0});
        foreach(var row in config.Wfe.QuickChatBindings??[])if(!string.IsNullOrEmpty(row.Key)&&!string.IsNullOrEmpty(row.Message))shared.Bindings.Add(new(){Name="遊戲內訊息",Key=row.Key,Text=row.Message,Enabled=config.Wfe.QuickChat,Backend=1});
        if(!string.IsNullOrEmpty(config.UnitInfo.ChatText))shared.Bindings.Add(new(){Name="單位資訊",Key="Alt+E",Text=config.UnitInfo.ChatText,Enabled=true,Backend=2});
        // Keep existing messages and enabled states. Move only collisions into
        // unused combinations; retain the old key alongside each migrated row.
        config.SharedChat=shared;var reserved=SharedHotkeyOwnership.NonChat(config).Select(k=>k.Key).ToHashSet();
        foreach(var row in shared.Bindings.OrderByDescending(b=>b.Backend)){
            var key=SharedHotkeyOwnership.Key(row);
            if(!row.Enabled)continue;
            if(reserved.Contains(key)){
                string? replacement=(from modifier in new[]{"Ctrl+Alt+","Ctrl+Shift+","Alt+Shift+","Ctrl+Alt+Shift+"} from code in Enumerable.Range(1,12).Select(i=>"F"+i).Concat(Enumerable.Range('A',26).Select(i=>((char)i).ToString())).Concat(Enumerable.Range(0,10).Select(i=>i.ToString())) select modifier+code).FirstOrDefault(text=>!reserved.Contains(WfeCommandBinding.Parse(text)));
                if(replacement==null)throw new InvalidDataException("沒有可遷移的發話快捷鍵，原設定保留。");
                row.OriginalKey=row.Key;row.Key=replacement;key=SharedHotkeyOwnership.Key(row);warning?.Invoke($"發話「{row.Name}」的 {row.OriginalKey} 與其他操作重複，已移至 {replacement}，原鍵保留在設定中。");
            }
            reserved.Add(key);
        }
        return true;
    }
}
