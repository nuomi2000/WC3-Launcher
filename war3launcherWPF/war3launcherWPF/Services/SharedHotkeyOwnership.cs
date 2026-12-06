using war3launcherWPF.Config;
using System.IO;
namespace war3launcherWPF.Services;
internal static class SharedHotkeyOwnership
{
    internal readonly record struct Entry((int Code,int Modifiers) Key,string Owner);
    internal static (int Code,int Modifiers) Key(SharedChatBinding row)=>row.Backend==0?WindowsKey(row.Key):WfeCommandBinding.Parse(row.Key);
    private static (int Code,int Modifiers) WindowsKey(string text){var key=ChatKey.Parse(text);return((int)key.VirtualKey,((key.Modifiers&2)!=0?1:0)|((key.Modifiers&1)!=0?2:0)|((key.Modifiers&4)!=0?4:0)|((key.Modifiers&8)!=0?8:0));}
    internal static IEnumerable<Entry> NonChat(AppConfig config)
    {
        var list=new List<Entry>();
        void Add(string? key,string owner){var chord=WfeCommandBinding.Parse(key);if(chord.Code!=0&&chord.Code is not (0x10 or 0x11 or 0x12))list.Add(new(chord,owner));}
        if(config.Cheat){var w=config.Wfe;
            foreach(var key in w.CommandBindings??[])Add(key?.Key,"逐格改鍵");
            if(w.HeroHotkeys){for(int i=1;i<=7;i++)Add("F"+i,"英雄快捷鍵");foreach(var key in w.HeroBindings??[])Add(key?.Key,"英雄快捷鍵");}
            foreach(var key in new[]{w.UnitSaveKey,w.UnitSelectKey,w.UnitAutoSelectKey,w.UnitClearSelectionKey,w.UtilityMouseLockKey,w.UtilityPauseKey,w.UtilityClearMessagesKey,w.UtilityClearChatKey,w.UtilityToggleMultiboardKey,w.UtilityShowHideMultiboardKey,w.UtilityInterfaceKey})Add(key,"遊戲輔助操作");
            Add(w.UtilityWindowModeKey,"全螢幕切換");Add(w.UtilityWideScreenKey,"寬螢幕切換");
            Add(w.CameraOverrideKey,"鏡頭控制");Add(w.CameraRestoreKey,"鏡頭控制");
            if(w.CameraModifiable)foreach(var key in new[]{w.CameraDistanceKey,w.CameraHeightKey,w.CameraInclineKey,w.CameraRotationKey})Add(key,"鏡頭調整");
            foreach(var key in new[]{w.RangeAttackKey,w.RangeAttackHoverKey,w.RangeSightKey,w.RangeSpellKey,w.RangeSpellHoverKey})Add(key,"範圍顯示");
            Add(w.SelfCastKey,"自身施法輔助鍵");
            Add(w.AutocastToggleKey,"自動施法切換輔助鍵");
        }
        if(config.Inv)foreach(var key in config.Hotkeys.Slots)Add(key,"簡易物品欄");
        if(config.SmartCastProbe)list.Add(new((0x78,1),"智慧施法探測"));
        if(config.FullScreenSwitcher)list.Add(new((config.Fullscreen.Shortcut switch{"F11"=>0x7A,"F12"=>0x7B,_=>0x0D},config.Fullscreen.Shortcut=="AltEnter"?2:0),"全螢幕切換"));
        void MapKey(string key,string owner){int code=MapRevealSettings.ToVirtualKey(key);list.Add(new((code,0),owner));if(code==0xBB)list.Add(new((code,4),owner));}
        if(config.MapHack){MapKey(config.MapReveal.ToggleKey,"開圖切換");MapKey(config.MapReveal.FogKey,"迷霧切換");if(config.MapReveal.CameraEnabled){MapKey(config.MapReveal.IncreaseKey,"鏡頭距離");MapKey(config.MapReveal.DecreaseKey,"鏡頭距離");}}
        if(!string.IsNullOrEmpty(config.ReloadSettingsKey))Add(config.ReloadSettingsKey,"重載設定");
        return list;
    }
    internal static string? Conflict(AppConfig config)
    {
        var keys=NonChat(config).ToList();
        if(config.SharedChat!=null)keys.AddRange(config.SharedChat.Active(config).Select((row,index)=>new Entry(row.Backend==0?WindowsKey(row.Key):WfeCommandBinding.Parse(row.Key),$"發話 {index+1}：{row.Name}")));
        else{
            if(config.Cheat&&config.Wfe.QuickChat)keys.AddRange(config.Wfe.QuickChatBindings.Select((row,index)=>new Entry(WfeCommandBinding.Parse(row.Key),$"遊戲內發話 {index+1}")));
            if(config.ShowUnitInfo&&!string.IsNullOrEmpty(config.UnitInfo.ChatText))keys.Add(new(('E',2),"單位資訊發話"));
        }
        // Command pages intentionally reuse keys; simple inventory deliberately
        // yields to WFE slots, and fullscreen aliases invoke the same action.
        foreach(var group in keys.GroupBy(e=>e.Key)){
            var owners=group.Select(e=>e.Owner).Distinct().ToArray();
            if(owners.Length<=1||owners.Length==2&&owners.Contains("逐格改鍵")&&owners.Contains("簡易物品欄"))continue;
            return $"快捷鍵 {Describe(group.Key)} 重複：{string.Join("／",owners)}。請到對應設定頁更換按鍵；原設定未修改。";
        }
        return null;
    }
    private static string Describe((int Code,int Modifiers) key){
        string code=key.Code switch{>=0x70 and <=0x7B=>"F"+(key.Code-0x6F),>=0x60 and <=0x69=>"NumPad"+(key.Code-0x60),>=0x30 and <=0x5A=>((char)key.Code).ToString(),0xBB=>"Plus",0xBD=>"Minus",0x6B=>"NumPlus",0x6D=>"NumMinus",0x0D=>"Enter",0x20=>"Space",1=>"LButton",2=>"RButton",4=>"MButton",5=>"XButton1",6=>"XButton2",0x60000=>"WheelUp",0x70000=>"WheelDown",_=>key.Code.ToString()};
        return string.Concat((key.Modifiers&1)!=0?"Ctrl+":"",(key.Modifiers&2)!=0?"Alt+":"",(key.Modifiers&4)!=0?"Shift+":"",(key.Modifiers&8)!=0?"Win+":"",code);
    }
    internal static HashSet<(int Code,int Modifiers)> UsedWindowsKeys(AppConfig config,bool includeSharedWindows=false){
        var used=NonChat(config).Select(e=>e.Key).ToHashSet();
        if(config.SharedChat!=null)used.UnionWith(config.SharedChat.Active(config).Where(b=>includeSharedWindows||b.Backend!=0).Select(Key));
        else{
            if(config.Cheat&&config.Wfe.QuickChat)used.UnionWith(config.Wfe.QuickChatBindings.Select(b=>WfeCommandBinding.Parse(b.Key)));
            if(config.ShowUnitInfo&&!string.IsNullOrEmpty(config.UnitInfo.ChatText))used.Add(('E',2));
        }
        return used;
    }
    internal static string? WindowsConflict(HashSet<(int Code,int Modifiers)> used,ChatBinding row)=>
        row.Enabled&&used.Contains(WindowsKey(row.Key))?"快捷鍵與其他已啟用的操作重複，請更換組合鍵。":null;
    internal static string? WindowsConflict(AppConfig config,IEnumerable<ChatBinding> rows,bool includeSharedWindows=false){
        var used=UsedWindowsKeys(config,includeSharedWindows);
        return rows.Where(r=>r.Enabled).Any(r=>used.Contains(WindowsKey(r.Key)))?"快捷鍵與其他已啟用的操作重複，請更換組合鍵。":null;
    }

    // Repair settings are stored independently of AppConfig. Check them in
    // the reverse direction when saving AppConfig, without adding the repair
    // owner to WindowsConflict (which validates the repair page itself).
    internal static void RequireFontRepairOwnership(AppConfig config, string basePath)
    {
        if (FontRepairConflict(config, basePath, requireReadable: true) is string error)
            throw new InvalidDataException(error);
    }

    internal static string? FontRepairConflict(AppConfig config, string basePath, Action<string>? warning = null, bool requireReadable = false)
    {
        try
        {
            string? source = null;
            foreach (string path in new[] {
                Path.Combine(basePath, "War3FixFont.json"),
                Path.Combine(basePath, "war3launch", "War3FixFont", "War3FixFont.json"),
                Path.Combine(basePath, "war3launch", "War3FixFont.json")
            }) {
                // File.Exists also returns false for access failures. Only a
                // confirmed missing path can yield to another source/default.
                try {
                    if ((File.GetAttributes(path) & FileAttributes.Directory) == 0) { source = path; break; }
                }
                catch (FileNotFoundException) { }
                catch (DirectoryNotFoundException) { }
            }
            // Use the same loader as activation. The native AppConfig budget
            // does not apply to this independently stored repair document.
            var repair = source == null ? new FontFixSettings() : FontFixSettings.Load(source);
            var bindings = new List<ChatBinding>();
            if (repair.UseHotKey) bindings.Add(new() { Key = repair.FixKeyText, Name = "疊字修復", Enabled = true });
            if (!string.IsNullOrWhiteSpace(repair.ShowKeyText)) bindings.Add(new() { Key = repair.ShowKeyText, Name = "顯示疊字修復頁面", Enabled = true });
            var used = bindings.Count > 0 ? UsedWindowsKeys(config, true) : null;
            foreach (var binding in bindings)
                if (WindowsConflict(used!, binding) != null)
                    return $"快捷鍵 {binding.Key} 與「{binding.Name}」重複。請更換組合鍵；原設定及疊字快捷鍵未修改。";
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            warning?.Invoke("無法檢查舊疊字快捷鍵，原檔保留：" + error.Message);
            if (requireReadable)
                return "無法讀取疊字修復設定，尚未能確認快捷鍵是否重複。請解除檔案鎖定或修正讀取權限後重試；原設定及完整編輯內容保留，尚未寫入任何設定。\n" + error.Message;
        }
        catch (Exception error) when (error is InvalidDataException or ArgumentException or System.Text.Json.JsonException)
        {
            // A document the actual loader rejects has no activatable saved
            // owner. Preserve the existing warning-only invalid-file policy.
            warning?.Invoke("無法檢查舊疊字快捷鍵，原檔保留：" + error.Message);
        }
        return null;
    }
}
