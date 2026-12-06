using System.Globalization;
using System.IO;
using war3launcherWPF.Config;

namespace war3launcherWPF.Services;

internal static class WfeLegacyImport
{
    internal const int MaximumProfileBytes=1024*1024;
    private static readonly Dictionary<string, System.Reflection.PropertyInfo> PropertiesByName =
        typeof(WfeSettings).GetProperties().ToDictionary(p => p.Name, StringComparer.Ordinal);
    public static WfeSettings ApplyEnabledStates(WfeSettings current, WfeSettings previous)
    {
        var result = current.Copy();
        foreach (var property in typeof(WfeSettings).GetProperties().Where(p => p.PropertyType == typeof(bool)))
            property.SetValue(result, property.GetValue(previous));
        if(current.CommandBindings?.Length==42&&previous.CommandBindings?.Length==42)
            for(int i=0;i<42;++i)result.CommandBindings[i].SmartCast=previous.CommandBindings[i].SmartCast;
        if(current.HeroBindings?.Length==7&&previous.HeroBindings?.Length==7)
            for(int i=0;i<7;++i)result.HeroBindings[i].MoveCamera=previous.HeroBindings[i].MoveCamera;
        return result;
    }

    private static readonly (string Property, string Section, string Key, double Minimum, double Maximum)[] Options =
    [
        ("LegacyConfig", "FUNCTIONS", "LEGACYCONFIG", 0, 0),
        ("QuickChat", "QUICKCHAT", "ISENABLED", 0, 0),
        ("RangeAttackKey", "HOTKEYS", "DRAWATTACK", 0, 0),
        ("RangeAttackHoverKey", "HOTKEYS", "DRAWATTACKONHOVER", 0, 0),
        ("RangeSightKey", "HOTKEYS", "DRAWSIGHTRADIUS", 0, 0),
        ("RangeSpellKey", "HOTKEYS", "DRAWSPELLAOE", 0, 0),
        ("RangeSpellHoverKey", "HOTKEYS", "DRAWSPELLAOEONHOVER", 0, 0),
        ("RangeCustomColors", "INDICATORS", "ISCOLOURENABLED", 0, 0),
        ("RangeAttackColor", "INDICATORS", "ATTACKCOLOUR", 0, 0),
        ("RangeSightColor", "INDICATORS", "SIGHTRADIUSCOLOUR", 0, 0),
        ("RangeSpellColor", "INDICATORS", "SPELLAOECOLOUR", 0, 0),
        ("InterfaceHeroOverheadTip", "INTERFACE", "ISHEROOVERHEADTIP", 0, 0),
        ("InterfaceModification", "INTERFACE", "ISCUSTOMUIDRAW", 0, 0),
        ("InterfaceUpgraded", "UPGRADEDUI", "ISENABLED", 0, 0),
        ("InterfaceUpperMenuBar", "INTERFACE", "ISUPPERMENUBAR", 0, 0),
        ("InterfaceResourceBar", "INTERFACE", "ISRESOURCEBAR", 0, 0),
        ("InterfaceMinimap", "INTERFACE", "ISMINIMAP", 0, 0),
        ("InterfacePeonBar", "INTERFACE", "ISPEONBAR", 0, 0),
        ("InterfaceTimeOfDay", "INTERFACE", "ISTIMEOFDAYINDICATOR", 0, 0),
        ("InterfaceHeroBar", "INTERFACE", "ISHEROBAR", 0, 0),
        ("InterfaceMinimapButtons", "INTERFACE", "ISMINIMAPBUTTONS", 0, 0),
        ("InterfacePortrait", "INTERFACE", "ISPORTRAIT", 0, 0),
        ("InterfaceTooltip", "INTERFACE", "ISTOOLTIP", 0, 0),
        ("InterfaceMouseTooltip", "INTERFACE", "ISATTACHTOOLTIP", 0, 0),
        ("InterfaceConsole", "INTERFACE", "ISCONSOLE", 0, 0),
        ("InterfaceInventoryCover", "INTERFACE", "ISINVENTORYCOVER", 0, 0),
        ("InterfaceBlackBars", "INTERFACE", "ISBLACKBARS", 0, 0),
        ("InterfaceInfoBar", "INTERFACE", "ISINFOBAR", 0, 0),
        ("InterfaceAbilityBar", "INTERFACE", "ISABILITYBAR", 0, 0),
        ("InterfaceItemBar", "INTERFACE", "ISITEMBAR", 0, 0),
        ("InterfaceLeaderboard", "INTERFACE", "ISLEADERBOARD", 0, 0),
        ("InterfaceMultiboard", "INTERFACE", "ISMULTIBOARD", 0, 0),
        ("InterfaceAllyAbilityBar", "INTERFACE", "ISALLYABILITYBAR", 0, 0),
        ("InterfaceReplayPanel", "INTERFACE", "ISREPLAYPANEL", 0, 0),
        ("InterfaceSlimCursor", "INTERFACE", "ISSLIMCURSOR", 0, 0),
        ("InterfaceAutoAspectRatio", "UPGRADEDUI", "ISAUTOASPECTRATIO", 0, 0),
        ("InterfaceAspectRatio", "UPGRADEDUI", "ASPECTRATIOID", 0, 4),
        ("CameraModifiable", "CAMERA", "CAMERAMODIFIABLE", 0, 0),
        ("CameraDefaultDistance", "CAMERA", "DISTANCE", -float.MaxValue, float.MaxValue),
        ("CameraDefaultHeight", "CAMERA", "HEIGHT", -float.MaxValue, float.MaxValue),
        ("CameraDefaultIncline", "CAMERA", "PITCH", -float.MaxValue, float.MaxValue),
        ("CameraDefaultRotation", "CAMERA", "YAW", -float.MaxValue, float.MaxValue),
        ("CameraDistanceStep", "CAMERA", "DISTANCESTEP", 0.01, 10000),
        ("CameraHeightStep", "CAMERA", "HEIGHTSTEP", 0.01, 10000),
        ("CameraInclineStep", "CAMERA", "PITCHSTEP", 0.01, 360),
        ("CameraRotationStep", "CAMERA", "YAWSTEP", 0.01, 360),
        ("CameraFarZ", "CAMERA", "FARZ", 100, 1000000),
        ("CameraFogZ", "CAMERA", "FOGZ", 100, 1000000),
        ("CameraDistanceMin", "CAMERA", "DISTANCE_MIN", 1, 100000),
        ("CameraDistanceMax", "CAMERA", "DISTANCE_MAX", 1, 100000),
        ("CameraHeightMin", "CAMERA", "HEIGHT_MIN", -100000, 100000),
        ("CameraHeightMax", "CAMERA", "HEIGHT_MAX", -100000, 100000),
        ("CameraOverrideKey", "HOTKEYS", "CAMERAOVERRRIDE", 0, 0),
        ("CameraRestoreKey", "HOTKEYS", "CAMERARESTORE", 0, 0),
        ("CameraDistanceKey", "HOTKEYS", "CAMERADISTANCE", 0, 0),
        ("CameraHeightKey", "HOTKEYS", "CAMERAHEIGHT", 0, 0),
        ("CameraInclineKey", "HOTKEYS", "CAMERATILT", 0, 0),
        ("CameraRotationKey", "HOTKEYS", "CAMERAROTATION", 0, 0),
        ("UtilityInterfaceKey", "HOTKEYS", "UTILUI", 0, 0),
        ("UtilityWideScreenKey", "HOTKEYS", "UTILWIDESCREEN", 0, 0),
        ("UtilityWindowModeKey", "HOTKEYS", "UTILWINDOWMODE", 0, 0),
        ("UtilityMouseLockKey", "HOTKEYS", "UTILMOUSELOCK", 0, 0),
        ("UtilityPauseKey", "HOTKEYS", "UTILPAUSE", 0, 0),
        ("UtilityClearMessagesKey", "HOTKEYS", "UTILCLEARMESSAGES", 0, 0),
        ("UtilityClearChatKey", "HOTKEYS", "UTILCLEARCHAT", 0, 0),
        ("UtilityToggleMultiboardKey", "HOTKEYS", "UTILTOGGLEMULTIBOARD", 0, 0),
        ("UtilityShowHideMultiboardKey", "HOTKEYS", "UTILSHOWHIDEMULTIBOARD", 0, 0),
        ("UnitSaveKey", "HOTKEYS", "UNITSAVE", 0, 0),
        ("UnitSelectKey", "HOTKEYS", "UNITSELECT", 0, 0),
        ("UnitAutoSelectKey", "HOTKEYS", "UNITAUTOSELECTION", 0, 0),
        ("UnitClearSelectionKey", "HOTKEYS", "UNITCLEARSELECTION", 0, 0),
        ("HeroHotkeys", "HEROBINDS", "ENABLE", 0, 0),
        ("HeroCameraTimeoutMs", "HEROBINDS", "CAMERAMOVETIMEOUT", 0, 60000),
        ("HeroCameraMode", "HEROBINDS", "CAMERAMOVECONTROL", 0, 2),
        ("HotkeysHeroesOnly", "HOTKEYS", "ISHEROONLY", 0, 0),
        ("SelfCastKey", "HOTKEYS", "SELFCAST", 0, 0),
        ("AutocastToggleKey", "HOTKEYS", "AUTOCAST", 0, 0),
        ("PhysicalDamageOffset", "DAMAGEDRAW", "PHYSICALOFFSET", -2000, 2000),
        ("MagicalDamageOffset", "DAMAGEDRAW", "MAGICALOFFSET", -2000, 2000),
        ("DamageHeight", "DAMAGEDRAW", "HEIGHT", -1000, 5000),
        ("DamageAngle", "DAMAGEDRAW", "ANGLE", 0, 360),
        ("DamageSpeed", "DAMAGEDRAW", "SPEED", 0, 2000),
        ("LanDelayMs", "DELAY", "LAN", 0, 1000),
        ("BattleNetDelayMs", "DELAY", "BATTLE.NET", 0, 1000),
        ("GameStartDelaySeconds", "DELAY", "GAMESTART", 0, 300),
        ("CooldownDisplayTime", "COOLDOWNUI", "DISPLAYTIME", 0, 0),
        ("CooldownShadowColor", "COOLDOWNUI", "SHADOWCOLOUR", 0, 0),
        ("TruncateDigits", "CUSTOM_HEALTH_MANA", "ISDIGITTRUNCATE", 0, 0),
        ("HealthTextColor", "CUSTOM_HEALTH", "COLOUR", 0, 0),
        ("ManaTextColor", "CUSTOM_MANA", "COLOUR", 0, 0),
        ("HealthBarHeight", "HEALTHBAR", "HEIGHT", 0.001, 0.05),
        ("ManaBarHeight", "MANABAR", "HEIGHT", 0.001, 0.05),
        ("OwnHealthBarColor", "HEALTHBAR", "YOURCOLOUR", 0, 0),
        ("AllyHealthBarColor", "HEALTHBAR", "ALLYCOLOUR", 0, 0),
        ("EnemyHealthBarColor", "HEALTHBAR", "ENEMYCOLOUR", 0, 0),
        ("AggressiveHealthBarColor", "HEALTHBAR", "NEUTRALAGGRESSIVECOLOUR", 0, 0),
        ("PassiveHealthBarColor", "HEALTHBAR", "NEUTRALPASSIVECOLOUR", 0, 0),
        ("AutoCast", "FUNCTIONS", "AUTOCAST", 0, 0),
        ("AutoCastMouseDelayMs", "FUNCTIONS", "AUTOCASTMOUSEDELAY", 1, 1000),
        ("RemoveMapSizeLimit", "FUNCTIONS", "REMOVEMAPSIZELIMIT", 0, 0),
        ("Graphics", "GRAPHICS", "ISENABLED", 0, 0),
        ("FpsDisplay", "GRAPHICS", "FPSTYPE", 0, 0),
        ("FpsInLobby", "GRAPHICS", "ISFPSACTIVEINLOBBY", 0, 0),
        ("FrameBufferUnlocked", "GRAPHICS", "UNLOCKFRAMEBUFFER", 0, 0),
        ("AdvancedFps", "GRAPHICS", "FPSADVANCEDINFO", 0, 0),
        ("DirectX9", "GRAPHICS", "ISDIRECTX9", 0, 0),
        ("VSync", "GRAPHICS", "ISVSYNC", 0, 0),
        ("GraphicsAutoUpdate", "GRAPHICS", "ISAUTOUPDATE", 0, 0),
        ("GraphicsFpsLimit", "GRAPHICS", "FPSLIMIT", 0, 1000),
        ("GraphicsRefreshRate", "GRAPHICS", "FPSREFRESHRATE", 0, 1000),
        ("CustomBars", "CUSTOMBARS", "ISENABLED", 0, 0),
        ("ExtendedBars", "CUSTOMBARS", "ISEXTENDED", 0, 0),
        ("HealthBar", "HEALTHBAR", "ISENABLED", 0, 0),
        ("HealthBarColors", "HEALTHBAR", "ISCOLOURENABLED", 0, 0),
        ("HealthBarPlayerColors", "HEALTHBAR", "ISPLAYERCOLOUR", 0, 0),
        ("ManaBarColors", "MANABAR", "ISCOLOURENABLED", 0, 0),
        ("Buffs", "BUFFUI", "ISENABLED", 0, 0),
        ("DelayReduction", "DELAY", "ISENABLED", 0, 0),
        ("QuickChatSendToAll", "QUICKCHAT", "SENDTOALL", 0, 0),
        ("QuickChatKey", "QUICKCHAT", "Key0", 0, 0),
        ("QuickChatMessage", "QUICKCHAT", "Msg0", 0, 0),
        ("FastMenu", "FUNCTIONS", "FASTMENU", 0, 0),
        ("EnforceHotkeys", "FUNCTIONS", "ENFORCEHOTKEYS", 0, 0),
        ("MouseLock", "FUNCTIONS", "MOUSELOCK", 0, 0),
        ("DisablePause", "FUNCTIONS", "SINGLEPLAYERPAUSE", 0, 0),
        ("RemoveBlpLimit", "FUNCTIONS", "BLPLIMITREMOVAL", 0, 0),
        ("LoadingNotification", "FUNCTIONS", "LOADINGNOTIFICATION", 0, 0),
        ("RepeatRightClick", "FUNCTIONS", "INSTANTRMC", 0, 0),
        ("RightClickDelayMs", "DELAY", "RMCCLICK", 1, 1000),
        ("DetailedAttack", "FUNCTIONS", "CUSTOMATTACKTIP", 0, 0),
        ("ExtendedAttack", "FUNCTIONS", "EXTENDEDATTACKTIP", 0, 0),
        ("DetailedDefense", "FUNCTIONS", "CUSTOMDEFENSETIP", 0, 0),
        ("ExtendedDefense", "FUNCTIONS", "EXTENDEDDEFENSETIP", 0, 0),
        ("MagicResistance", "FUNCTIONS", "WRITEMAGICRESIST", 0, 0),
        ("HealthManaText", "CUSTOM_HEALTH_MANA", "ISENABLED", 0, 0),
        ("HealthRegen", "CUSTOM_HEALTH", "SHOWREGEN", 0, 0),
        ("ManaRegen", "CUSTOM_MANA", "SHOWREGEN", 0, 0),
        ("CompactNumbers", "CUSTOM_HEALTH_MANA", "ISSHORT", 0, 0),
        ("PercentNumbers", "CUSTOM_HEALTH_MANA", "ISPERCENT", 0, 0),
        ("ManaBar", "MANABAR", "ISENABLED", 0, 0),
        ("ManaHeroesOnly", "MANABAR", "ISHEROONLY", 0, 0),
        ("ManaBarColor", "MANABAR", "COLOUR", 0, 0),
        ("Cooldowns", "COOLDOWNUI", "ISENABLED", 0, 0),
        ("CooldownIndicator", "COOLDOWNUI", "SHOWINDICATOR", 0, 0),
        ("CooldownOverrideIndicator", "COOLDOWNUI", "OVERRIDEINDICATOR", 0, 0),
        ("CooldownMinutes", "COOLDOWNUI", "DISPLAYMINUTES", 0, 0),
        ("CooldownRefreshMs", "COOLDOWNUI", "REFRESHTIME", 50, 1000),
        ("CooldownTextSize", "COOLDOWNUI", "TEXTSIZE", 0.5, 4),
        ("CooldownTextColor", "COOLDOWNUI", "TEXTCOLOUR", 0, 0),
        ("BuffUpgradedBar", "BUFFUI", "ISUPGRADEDBUFFBAR", 0, 0),
        ("BuffIndicator", "BUFFUI", "SHOWINDICATOR", 0, 0),
        ("BuffFade", "BUFFUI", "ENABLEFADE", 0, 0),
        ("BuffTextSize", "BUFFUI", "TEXTSIZE", 0.5, 4),
        ("BuffDuration", "BUFFUI", "ISDRAWBUFFDURATION", 0, 0),
        ("AuraDuration", "BUFFUI", "ISDRAWAURADURATION", 0, 0),
        ("BuffRefreshMs", "BUFFUI", "REFRESHTIME", 5, 1000),
        ("DamageNumbers", "DAMAGEDRAW", "ISENABLED", 0, 0),
        ("DamageHeroesOnly", "DAMAGEDRAW", "ISHEROONLY", 0, 0),
        ("DamageOwn", "DAMAGEDRAW", "ISMY", 0, 0),
        ("DamageAllies", "DAMAGEDRAW", "ISALLY", 0, 0),
        ("DamageEnemies", "DAMAGEDRAW", "ISENEMY", 0, 0),
        ("DamageTextSize", "DAMAGEDRAW", "SIZE", 6, 30),
        ("DamageDurationSeconds", "DAMAGEDRAW", "DURATION", 0.5, 10),
        ("PhysicalDamageColor", "DAMAGEDRAW", "PHYSICALCOLOUR", 0, 0),
        ("MagicalDamageColor", "DAMAGEDRAW", "MAGICALCOLOUR", 0, 0),
    ];
    public static WfeSettings? Read(string gameDirectory)
    {
        string mods = Path.Combine(gameDirectory, "Mods");
        string selector = Path.Combine(mods, "WFESettings.ini");
        if (File.Exists(selector) && new FileInfo(selector).Length > 4096) throw new InvalidDataException("遊戲輔助設定檔索引過大。");
        string profileName = File.Exists(selector) ? IniSettingsFile.Read(selector).Get("SELECTED", "FILE") ?? "WFEConfig.ini" : "WFEConfig.ini";
        if (profileName.IndexOfAny(['/', '\\', ':']) >= 0 || Path.GetFileName(profileName) != profileName ||
            !profileName.EndsWith(".ini", StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("遊戲輔助設定檔名稱無效。");
        string profile = Path.Combine(mods, "Profiles", profileName);
        if (!File.Exists(profile)) return null;
        return ReadProfile(profile);
    }
    internal static WfeSettings ReadProfile(string profile)
    {
        if(!profile.EndsWith(".ini",StringComparison.OrdinalIgnoreCase))throw new InvalidDataException("請選擇 INI 設定檔。");
        // Keep player profiles; read only the bounded options exposed by the launcher.
        using var stream=new FileStream(profile,FileMode.Open,FileAccess.Read,FileShare.Read);
        if(stream.Length>MaximumProfileBytes)throw new InvalidDataException("遊戲輔助設定檔過大。");
        byte[] bytes=new byte[checked((int)stream.Length)];stream.ReadExactly(bytes);
        var ini = IniSettingsFile.FromBytes(bytes);
        var result = new WfeSettings();
        foreach (var (name, section, key, minimum, maximum) in Options)
        {
            if (ini.Get(section, key) is not string text || string.IsNullOrWhiteSpace(text)) continue;
            var property = PropertiesByName[name];
            object value;
            if (property.PropertyType == typeof(bool)) value = text.Trim().ToLowerInvariant() switch {
                "true" or "yes" or "on" or "1" => true,
                "false" or "no" or "off" or "0" => false,
                _ => throw new InvalidDataException("遊戲輔助布林值無效。")
            };
            else if (property.PropertyType == typeof(string)) value = name.EndsWith("Color", StringComparison.Ordinal) && text.StartsWith("0x", StringComparison.OrdinalIgnoreCase) ? text[2..] : text;
            else if (property.PropertyType == typeof(int)) {
                if (!int.TryParse(text, NumberStyles.Integer, CultureInfo.InvariantCulture, out int number)) throw new InvalidDataException("遊戲輔助整數無效。");
                value = (int)Math.Clamp(number, minimum, maximum);
            }
            else {
                if (!double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out double number) || !double.IsFinite(number)) throw new InvalidDataException("遊戲輔助數值無效。");
                if(name.StartsWith("CameraDefault",StringComparison.Ordinal)&&Math.Abs(number)>float.MaxValue)throw new InvalidDataException("鏡頭預設值超出遊戲可用範圍。");
                value = Math.Clamp(number, minimum, maximum);
            }
            property.SetValue(result, value);
        }
        for(int i=0;i<42;++i){
            string name=WfeCommandBinding.Name(i);
            result.CommandBindings[i].Key=ini.Get("KEYBINDS",name)?.Trim()??"";
            if(ini.Get("SMARTCAST",name) is string smart&&!string.IsNullOrWhiteSpace(smart))
                result.CommandBindings[i].SmartCast=smart.Trim().ToLowerInvariant() switch {
                    "true" or "yes" or "on" or "1"=>true,"false" or "no" or "off" or "0"=>false,
                    _=>throw new InvalidDataException("遊戲輔助格位智能施法開關無效。")
                };
        }
        if(ini.Get("HOTKEYS","UNITMOVECAMERA") is string unitCamera&&!string.IsNullOrWhiteSpace(unitCamera))
            result.UnitCameraMode=unitCamera.Trim().ToLowerInvariant() switch {
                "off" or "no" or "false" or "0"=>0,
                "on key" or "on" or "yes" or "true" or "1"=>1,
                "always" or "2"=>2,
                _=>throw new InvalidDataException("遊戲輔助單位鏡頭模式無效。")
            };
        for(int i=0;i<7;++i){
            if(ini.Get("HEROBINDS","KEY_"+(i+1)) is string key)result.HeroBindings[i].Key=key.Trim();
            if(ini.Get("HEROBINDS","MOVECAMERA_"+(i+1)) is string move&&!string.IsNullOrWhiteSpace(move))
                result.HeroBindings[i].MoveCamera=move.Trim().ToLowerInvariant() switch {
                    "true" or "yes" or "on" or "1"=>true,"false" or "no" or "off" or "0"=>false,
                    _=>throw new InvalidDataException("遊戲輔助英雄鏡頭開關無效。")
                };
        }
        int? rowCount=null;
        if(ini.Get("QUICKCHAT","COUNT") is string count){
            if(!int.TryParse(count,NumberStyles.None,CultureInfo.InvariantCulture,out int number)||number<0||number>256)throw new InvalidDataException("遊戲輔助快捷發話組數無效。");
            rowCount=number;
        }
        if(rowCount!=null||ini.Get("QUICKCHAT","Key0")!=null||ini.Get("QUICKCHAT","Msg0")!=null){
            result.QuickChatBindings=[];
            for(int i=0;i<(rowCount??257);++i){
                var key=ini.Get("QUICKCHAT","Key"+i);var message=ini.GetLiteral("QUICKCHAT","Msg"+i);
                if(key==null&&message==null){if(rowCount!=null)throw new InvalidDataException("遊戲輔助快捷發話缺少指定的組數。");break;}
                if(i==256)throw new InvalidDataException("遊戲輔助快捷發話超過 256 組。");
                result.QuickChatBindings.Add(new(){Key=key?.Trim()??"",Message=message??""});
            }
            if(ini.Get("QUICKCHAT","ISENABLED")==null)result.QuickChat=result.QuickChatBindings.Any(row=>row.Key.Length>0&&row.Message.Length>0);
        }
        if (result.ValidationError != null) throw new InvalidDataException(result.ValidationError);
        return result;
    }
    internal static byte[] CreateProfile(WfeSettings settings)
    {
        ArgumentNullException.ThrowIfNull(settings);
        if(settings.ValidationError is string error)throw new InvalidDataException(error);
        var ini=IniSettingsFile.Parse("\r\n");
        foreach(var (name,section,key,_,_) in Options){
            if(name is "QuickChatKey" or "QuickChatMessage")continue;
            object value=PropertiesByName[name].GetValue(settings)!;
            string text=value switch {
                bool flag=>flag?"yes":"no",
                double number=>number.ToString("R",CultureInfo.InvariantCulture),
                int number=>number.ToString(CultureInfo.InvariantCulture),
                string raw=>name.EndsWith("Color",StringComparison.Ordinal)?"0x"+raw:raw,
                _=>throw new InvalidDataException("無法輸出遊戲輔助設定："+name)
            };
            ini.Set(section,key,text);
        }
        foreach(var (section,key,value) in new (string,string,string)[]{
            ("FUNCTIONS","WIDESCREEN","no"),("COOLDOWNUI","ENABLEFADE","no"),
            ("LAUNCHER","BORDERLESS","no"),("LAUNCHER","AUTOINJECTOR","no"),("LAUNCHER","AUTOINJECT_WFE","no"),("LAUNCHER","LOAD_ADD_LIBRARIES","no"),
            ("HOTKEYS","UTILUPDATE","")})ini.Set(section,key,value);
        for(int i=0;i<42;++i){string slot=WfeCommandBinding.Name(i);ini.Set("KEYBINDS",slot,settings.CommandBindings[i].Key);ini.Set("SMARTCAST",slot,settings.CommandBindings[i].SmartCast?"yes":"no");}
        for(int i=0;i<7;++i){ini.Set("HEROBINDS","KEY_"+(i+1),settings.HeroBindings[i].Key);ini.Set("HEROBINDS","MOVECAMERA_"+(i+1),settings.HeroBindings[i].MoveCamera?"yes":"no");}
        ini.Set("HOTKEYS","UNITMOVECAMERA",new[]{"Off","On Key","Always"}[settings.UnitCameraMode]);
        ini.Set("QUICKCHAT","COUNT",settings.QuickChatBindings.Count.ToString(CultureInfo.InvariantCulture));
        for(int i=0;i<settings.QuickChatBindings.Count;++i){ini.Set("QUICKCHAT","Key"+i,settings.QuickChatBindings[i].Key);ini.Set("QUICKCHAT","Msg"+i,settings.QuickChatBindings[i].Message);}
        byte[] result=ini.ToBytes();if(result.Length>MaximumProfileBytes)throw new InvalidDataException("遊戲輔助設定檔過大。");return result;
    }
}
