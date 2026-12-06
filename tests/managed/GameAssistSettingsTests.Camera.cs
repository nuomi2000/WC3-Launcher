using System.IO;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

internal static partial class WfeSettingsTests
{
    private static void RunAdvancedAndLegacy(string fixture, Action<bool, string> check, AppConfig defaults, WfeSettings edited, WfeSettings buffOptions, WfeSettings multipleChat, string[] utilityIniNames, string[] utilityNames, string[] utilityKeys, WfeSettings utility, WfeSettings refresh, System.Text.Json.Nodes.JsonObject old)
    {
        var advanced = new WfeSettings { PhysicalDamageOffset=-250.5, MagicalDamageOffset=125.5, DamageHeight=80,
            DamageAngle=270, DamageSpeed=200, LanDelayMs=321, BattleNetDelayMs=432, GameStartDelaySeconds=12,
            CooldownDisplayTime=false, CooldownShadowColor="FF123456", TruncateDigits=true, HealthTextColor="FF112233", ManaTextColor="FFABCDEF" };
        var roundtrip=JsonSerializer.Deserialize<WfeSettings>(JsonSerializer.Serialize(advanced))!;
        foreach(var name in new[] { "PhysicalDamageOffset", "MagicalDamageOffset", "DamageHeight", "DamageAngle", "DamageSpeed", "LanDelayMs", "BattleNetDelayMs", "GameStartDelaySeconds", "CooldownDisplayTime", "CooldownShadowColor", "TruncateDigits", "HealthTextColor", "ManaTextColor" }) {
            var property=typeof(WfeSettings).GetProperty(name)!;
            check(Equals(property.GetValue(roundtrip),property.GetValue(advanced)),"advanced WFE option persists unchanged: "+name);
        }
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-parity.json"),JsonSerializer.Serialize(advanced));
        foreach(var invalid in new[] {
            new WfeSettings { PhysicalDamageOffset=-2001 }, new WfeSettings { MagicalDamageOffset=double.NaN },
            new WfeSettings { DamageHeight=5001 }, new WfeSettings { DamageAngle=361 }, new WfeSettings { DamageSpeed=-1 },
            new WfeSettings { LanDelayMs=1001 }, new WfeSettings { BattleNetDelayMs=-1 }, new WfeSettings { GameStartDelaySeconds=301 },
            new WfeSettings { CooldownShadowColor="FFFFFFFF\n[DELAY]" }, new WfeSettings { HealthTextColor=null! }, new WfeSettings { ManaTextColor="blue" }
        }) check(invalid.ValidationError!=null,"advanced WFE inputs reject non-finite/out-of-range numbers and invalid colors");
        var bars=new WfeSettings { HealthBarHeight=.012, ManaBarHeight=.006, OwnHealthBarColor="FF112233", AllyHealthBarColor="FF223344",
            EnemyHealthBarColor="FF334455", AggressiveHealthBarColor="FF445566", PassiveHealthBarColor="FF556677" };
        var savedBars=JsonSerializer.Deserialize<WfeSettings>(JsonSerializer.Serialize(bars))!;
        foreach(var name in new[] { "HealthBarHeight", "ManaBarHeight", "OwnHealthBarColor", "AllyHealthBarColor", "EnemyHealthBarColor", "AggressiveHealthBarColor", "PassiveHealthBarColor" }) {
            var property=typeof(WfeSettings).GetProperty(name)!;
            check(Equals(property.GetValue(bars),property.GetValue(savedBars)),"bar height and faction color persist without resetting other settings: "+name);
        }
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-bars-parity.json"),JsonSerializer.Serialize(bars));
        foreach(var invalid in new[] {
            new WfeSettings { HealthBarHeight=0 },new WfeSettings { ManaBarHeight=.051 },new WfeSettings { HealthBarHeight=double.NaN },
            new WfeSettings { OwnHealthBarColor=null! },new WfeSettings { AllyHealthBarColor="green" },new WfeSettings { EnemyHealthBarColor="FF112233\n[DELAY]" },
            new WfeSettings { AggressiveHealthBarColor="" },new WfeSettings { PassiveHealthBarColor="not-hex!" }
        }) check(invalid.ValidationError!=null,"bar inputs reject invalid heights, non-finite values and invalid colors");
        var commands=new WfeSettings { SelfCastKey="Ctrl",AutocastToggleKey="Alt",HotkeysHeroesOnly=true };
        for(int i=0;i<42;++i){commands.CommandBindings[i].Key=i is >=12 and <18?"NumPad"+(i-12):"F"+(i<12?i+1:i<30?i-17:i-29);commands.CommandBindings[i].SmartCast=(i%2)==0;}
        check(commands.ValidationError==null,"all 42 native command cells accept separate panel keys and smart-cast values");
        string commandJson=JsonSerializer.Serialize(commands);var commandCopy=JsonSerializer.Deserialize<WfeSettings>(commandJson)!;
        check(JsonSerializer.Serialize(commandCopy)==commandJson&&commandCopy.CommandBindings[41].Slot=="第 3 列 · 第 4 格","complete command settings survive JSON serialization with restored cell labels");
        var isolated=commands.Copy();isolated.CommandBindings[0].Key="Z";isolated.CommandBindings[0].SmartCast=false;
        check(commands.CommandBindings[0].Key=="F1"&&commands.CommandBindings[0].SmartCast,"command snapshots deep-copy cell keys and enablement");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-command-parity.json"),commandJson);
        foreach(var key in new[] { "Q\n[LAUNCHER]","Ctrl+Ctrl+Q","Enter","Escape","Win+Q","F13","Ｑ" }) {
            var invalid=commands.Copy();invalid.CommandBindings[0].Key=key;check(invalid.ValidationError!=null,"command keys reject invalid names and profile injection: "+key);
        }
        var duplicate=commands.Copy();duplicate.CommandBindings[12].Key="F1";check(duplicate.ValidationError!=null,"inventory keys cannot shadow a key on any command panel");
        var shortCommands=commands.Copy();shortCommands.CommandBindings=[];check(shortCommands.ValidationError!=null,"incomplete command tables are rejected");
        string[] mouseKeys=["LButton","RButton","MButton","XButton1","XButton2","WheelUp","WheelDown",
            "Ctrl+WheelUp","Alt+WheelDown","Shift+XButton1","Ctrl+Alt+XButton2","Ctrl+Shift+MButton"];
        var mouseSettings=new WfeSettings { SelfCastKey="MButton",AutocastToggleKey="XButton2" };
        for(int i=0;i<42;++i){
            mouseSettings.CommandBindings[i].Key=i is >=12 and <18?"F"+(i-11):mouseKeys[i<12?i:i<30?i-18:i-30];
            mouseSettings.CommandBindings[i].SmartCast=(i%2)==0;
        }
        check(mouseSettings.ValidationError==null,"all original mouse and wheel names and modifier chords validate across the four command panels");
        for(int i=0;i<7;++i){
            int expected=i<2?i+1:i<5?i+2:i==5?0x60000:0x70000;
            check(WfeCommandBinding.Parse(mouseKeys[i])==(expected,0),"mouse/wheel parser preserves original WFE key values: "+mouseKeys[i]);
        }
        string mouseJson=JsonSerializer.Serialize(mouseSettings);
        check(JsonSerializer.Serialize(JsonSerializer.Deserialize<WfeSettings>(mouseJson))==mouseJson,"mouse/wheel and helper bindings survive JSON round-trip unchanged");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-mouse-parity.json"),mouseJson);
        foreach(string helper in new[]{"WheelUp","WheelDown","Ctrl+MButton"})
            check(new WfeSettings { SelfCastKey=helper }.ValidationError!=null&&new WfeSettings { AutocastToggleKey=helper }.ValidationError!=null,
                "non-holdable wheel and chord helpers are rejected: "+helper);
        var mouseDuplicate=new WfeSettings();mouseDuplicate.CommandBindings[0].Key="XButton1";mouseDuplicate.CommandBindings[12].Key="xbutton1";
        check(mouseDuplicate.ValidationError!=null,"case-insensitive mouse duplicates cannot shadow the inventory");
        var units=new WfeSettings { UnitSaveKey="Ctrl+F8",UnitSelectKey="Alt+MButton",UnitAutoSelectKey="XButton2",UnitClearSelectionKey="Shift+WheelDown",UnitCameraMode=2 };
        var unitSaved=JsonSerializer.Deserialize<WfeSettings>(JsonSerializer.Serialize(units))!;
        check(unitSaved.ValidationError==null&&JsonSerializer.Serialize(unitSaved)==JsonSerializer.Serialize(units),"unit keys and three-state camera setting survive JSON serialization");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-unit-parity.json"),JsonSerializer.Serialize(units));
        foreach(var bad in new[] {new WfeSettings {UnitSaveKey=null!},new WfeSettings {UnitSelectKey="Enter"},new WfeSettings {UnitAutoSelectKey="Q\n[HOTKEYS]"},new WfeSettings {UnitSaveKey="q",UnitClearSelectionKey="Q"},new WfeSettings {UnitCameraMode=-1},new WfeSettings {UnitCameraMode=3}})
            check(bad.ValidationError!=null,"unit settings reject malformed keys, duplicates and unsupported camera modes");
        var heroes=new WfeSettings { HeroHotkeys=true, HeroCameraTimeoutMs=4321, HeroCameraMode=2 };
        string[] heroKeys=["Q","Ctrl+W","Alt+E","Shift+R","MButton","XButton2","WheelUp"];
        for(int i=0;i<7;++i){heroes.HeroBindings[i].Key=heroKeys[i];heroes.HeroBindings[i].MoveCamera=i%2==0;}
        var heroSaved=JsonSerializer.Deserialize<WfeSettings>(JsonSerializer.Serialize(heroes))!;
        check(heroSaved.ValidationError==null&&JsonSerializer.Serialize(heroSaved)==JsonSerializer.Serialize(heroes)&&heroSaved.HeroBindings[6].Slot=="英雄 7","seven hero keys, camera switches, timeout and mode survive JSON serialization");
        var heroCopy=heroes.Copy();heroCopy.HeroBindings[0].Key="Z";heroCopy.HeroBindings[0].MoveCamera=false;
        check(heroes.HeroBindings[0].Key=="Q"&&heroes.HeroBindings[0].MoveCamera,"hero settings snapshots deep-copy each key and camera switch");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-hero-parity.json"),JsonSerializer.Serialize(heroes));
        foreach(var invalid in new[] { new WfeSettings { HeroCameraTimeoutMs=-1 },new WfeSettings { HeroCameraTimeoutMs=60001 },new WfeSettings { HeroCameraMode=3 },new WfeSettings { HeroBindings=null! },new WfeSettings { HeroBindings=[] } })
            check(invalid.ValidationError!=null,"invalid hero timeouts, modes and incomplete arrays cannot be saved");
        foreach(string key in new[] { "Q\n[LAUNCHER]","Enter","Ctrl+Ctrl+Q","Ｑ" }){var bad=heroes.Copy();bad.HeroBindings[0].Key=key;check(bad.ValidationError!=null,"hero keys reject invalid names and profile injection");}
        var duplicateHero=heroes.Copy();duplicateHero.HeroBindings[1].Key="q";check(duplicateHero.ValidationError!=null,"hero duplicates are rejected case-insensitively");
        var emptyHero=heroes.Copy();emptyHero.HeroBindings[0].Key="";check(emptyHero.ValidationError==null,"a hero slot can explicitly be disabled with an empty key");
        string root = Path.Combine(fixture, "wfe"); Directory.CreateDirectory(Path.Combine(root, "Mods", "Profiles"));
        string configPath = Path.Combine(root, "config.json");
        string profile = Path.Combine(root, "Mods", "Profiles", "custom.ini");
        var baseline = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "fixtures", "previous-WFEConfig.ini"));
        File.WriteAllText(profile, baseline);
        File.WriteAllText(Path.Combine(root, "Mods", "WFESettings.ini"), "[SELECTED]\nFILE=custom.ini\n");
        var original = WfeLegacyImport.Read(root)!;
        foreach (var property in typeof(WfeSettings).GetProperties().Where(p => p.CanWrite)) {
            // The selected INI deliberately overrides the binary's FarZ/FogZ defaults.
            object? expected = property.Name is "CameraFarZ" or "CameraFogZ" ? 30000d : property.GetValue(defaults.Wfe);
            check(JsonSerializer.Serialize(property.GetValue(original)) == JsonSerializer.Serialize(expected),
                "selected original profile preserves expected WFE option: " + property.Name);
        }
        check(!original.CameraModifiable && original.CameraFarZ==30000 && original.CameraFogZ==30000,
            "selected original camera profile retains disabled adjustment and its custom clipping distances");
        string multipleChatProfile=System.Text.RegularExpressions.Regex.Replace(baseline,@"(?ms)^\[QUICKCHAT\]\r?\n.*?(?=^\[|\z)","")+"\n[QUICKCHAT]\nSENDTOALL=no\nKey0=NumPad6\nMsg0=first\nKey1=Ctrl+F10\nMsg1=盟友提醒\nKey2=XButton2\nMsg2=third\nKey3=Alt+WheelUp\nMsg3=fourth\n";
        File.WriteAllText(profile,multipleChatProfile);var importedChat=WfeLegacyImport.Read(root)!;
        check(importedChat.ValidationError==null&&importedChat.QuickChatBindings.Count==4&&!importedChat.QuickChatSendToAll&&importedChat.QuickChatBindings[1].Message=="盟友提醒"&&File.ReadAllText(profile)==multipleChatProfile,"all selected legacy quick-chat pairs and SENDTOALL import without editing the INI");
        var restoredChat=WfeLegacyImport.ApplyEnabledStates(multipleChat,new WfeSettings());check(restoredChat.QuickChatSendToAll&&restoredChat.QuickChatBindings.Count==4&&restoredChat.QuickChatBindings[1].Message=="盟友提醒","legacy enablement restoration restores the send-to-all switch while retaining edited message rows");
        string utilityProfile=System.Text.RegularExpressions.Regex.Replace(baseline,@"(?ms)^\[HOTKEYS\]\r?\n.*?(?=^\[|\z)","")+"\n[HOTKEYS]\n"+string.Join("\n",utilityIniNames.Select((name,i)=>name+"="+utilityKeys[i]))+"\n";
        File.WriteAllText(profile,utilityProfile);var importedUtility=WfeLegacyImport.Read(root)!;
        check(utilityNames.Select(name=>(string)typeof(WfeSettings).GetProperty(name)!.GetValue(importedUtility)!).SequenceEqual(utilityKeys)&&File.ReadAllText(profile)==utilityProfile,"selected legacy utility keys import read only with original names and modifiers");
        var restoredUtility=WfeLegacyImport.ApplyEnabledStates(utility,new WfeSettings());
        check(utilityNames.Select(name=>(string)typeof(WfeSettings).GetProperty(name)!.GetValue(restoredUtility)!).SequenceEqual(utilityKeys),"enablement restoration preserves edited utility key bindings");
        string heroProfile=System.Text.RegularExpressions.Regex.Replace(baseline,@"(?ms)^\[HEROBINDS\]\r?\n.*?(?=^\[|\z)","")+"\n[HEROBINDS]\nENABLE=yes\nCAMERAMOVETIMEOUT=4321\nCAMERAMOVECONTROL=2\n"+
            string.Join("\n",Enumerable.Range(0,7).Select(i=>"KEY_"+(i+1)+"="+heroKeys[i]+"\nMOVECAMERA_"+(i+1)+"="+(i%2==0?"yes":"no")));
        File.WriteAllText(profile,heroProfile);var importedHeroes=WfeLegacyImport.Read(root)!;
        check(importedHeroes.HeroHotkeys&&importedHeroes.HeroCameraTimeoutMs==4321&&importedHeroes.HeroCameraMode==2&&JsonSerializer.Serialize(importedHeroes.HeroBindings)==JsonSerializer.Serialize(heroes.HeroBindings),"selected legacy profile imports all seven hero keys and camera options");
        var restoredHeroes=WfeLegacyImport.ApplyEnabledStates(heroes,new WfeSettings());
        check(!restoredHeroes.HeroHotkeys&&restoredHeroes.HeroBindings.All(h=>h.MoveCamera)&&restoredHeroes.HeroBindings.Select(h=>h.Key).SequenceEqual(heroKeys)&&restoredHeroes.HeroCameraTimeoutMs==4321&&restoredHeroes.HeroCameraMode==2,"legacy enablement restoration restores hero switches while retaining custom keys and camera values");
        string unitProfile=System.Text.RegularExpressions.Regex.Replace(baseline,@"(?ms)^\[HOTKEYS\]\r?\n.*?(?=^\[|\z)","")+"\n[HOTKEYS]\nUNITSAVE=Ctrl+F8\nUNITSELECT=Alt+MButton\nUNITAUTOSELECTION=XButton2\nUNITCLEARSELECTION=Shift+WheelDown\nUNITMOVECAMERA=Always\n";
        File.WriteAllText(profile,unitProfile);var importedUnits=WfeLegacyImport.Read(root)!;
        check(importedUnits.UnitSaveKey==units.UnitSaveKey&&importedUnits.UnitSelectKey==units.UnitSelectKey&&importedUnits.UnitAutoSelectKey==units.UnitAutoSelectKey&&importedUnits.UnitClearSelectionKey==units.UnitClearSelectionKey&&importedUnits.UnitCameraMode==2,"selected legacy INI imports every unit action and the Always camera mode");
        foreach(var (text,mode) in new[] {("Off",0),("no",0),("On Key",1),("Always",2)}){
            File.WriteAllText(profile,unitProfile.Replace("UNITMOVECAMERA=Always","UNITMOVECAMERA="+text));check(WfeLegacyImport.Read(root)!.UnitCameraMode==mode,"unit camera migration preserves the original three modes: "+text);
        }
        var restoredUnits=WfeLegacyImport.ApplyEnabledStates(units,new WfeSettings());
        check(restoredUnits.UnitSaveKey==units.UnitSaveKey&&restoredUnits.UnitSelectKey==units.UnitSelectKey&&restoredUnits.UnitAutoSelectKey==units.UnitAutoSelectKey&&restoredUnits.UnitClearSelectionKey==units.UnitClearSelectionKey&&restoredUnits.UnitCameraMode==2,"enablement restoration preserves custom unit keys and camera mode");
        string advancedProfile=baseline.Replace("PHYSICALOFFSET = -100","PHYSICALOFFSET = -250.5")
            .Replace("MAGICALOFFSET = 50","MAGICALOFFSET = 125.5").Replace("HEIGHT = 25","HEIGHT = 80")
            .Replace("ANGLE = 90","ANGLE = 270").Replace("SPEED = 100","SPEED = 200")
            .Replace("LAN = 30","LAN = 321").Replace("BATTLE.NET = 30","BATTLE.NET = 432").Replace("GAMESTART = 6","GAMESTART = 12")
            .Replace("COLOUR = 0x00000000","COLOUR = 0xFF112233").Replace("COLOUR = 0xFF0000FF","COLOUR = 0xFFABCDEF")
            .Replace("ISDIGITTRUNCATE = no","ISDIGITTRUNCATE = yes").Replace("SHADOWCOLOUR = 0xFF000000","SHADOWCOLOUR = 0xFF123456");
        // DISPLAYTIME is absent in the supplied profile; its original default is yes.
        advancedProfile=advancedProfile.Replace("[COOLDOWNUI]","[COOLDOWNUI]\nDISPLAYTIME = no");
        File.WriteAllText(profile,advancedProfile);var importedAdvanced=WfeLegacyImport.Read(root)!;
        foreach(var name in new[] { "PhysicalDamageOffset", "MagicalDamageOffset", "DamageHeight", "DamageAngle", "DamageSpeed", "LanDelayMs", "BattleNetDelayMs", "GameStartDelaySeconds", "CooldownDisplayTime", "CooldownShadowColor", "TruncateDigits", "HealthTextColor", "ManaTextColor" }) {
            var property=typeof(WfeSettings).GetProperty(name)!;
            check(Equals(property.GetValue(importedAdvanced),property.GetValue(advanced)),"selected original WFE profile imports advanced option: "+name);
        }
        File.WriteAllText(profile,baseline);
        File.WriteAllText(profile,"[HEALTHBAR]\nHEIGHT=.012\nYOURCOLOUR=0xFF112233\nALLYCOLOUR=0xFF223344\nENEMYCOLOUR=0xFF334455\nNEUTRALAGGRESSIVECOLOUR=0xFF445566\nNEUTRALPASSIVECOLOUR=0xFF556677\n[MANABAR]\nHEIGHT=.006\n");
        var importedBars=WfeLegacyImport.Read(root)!;
        foreach(var name in new[] { "HealthBarHeight", "ManaBarHeight", "OwnHealthBarColor", "AllyHealthBarColor", "EnemyHealthBarColor", "AggressiveHealthBarColor", "PassiveHealthBarColor" }) {
            var property=typeof(WfeSettings).GetProperty(name)!;
            check(Equals(property.GetValue(bars),property.GetValue(importedBars)),"selected original INI imports bar size and faction color: "+name);
        }
        File.WriteAllText(profile,baseline.Replace("FPSREFRESHRATE = 0","FPSREFRESHRATE = 144"));
        check(WfeLegacyImport.Read(root)!.GraphicsRefreshRate==144,"selected legacy INI imports the manual graphics refresh rate");
        var restoredRefresh=WfeLegacyImport.ApplyEnabledStates(refresh,new WfeSettings());
        check(restoredRefresh.GraphicsRefreshRate==144,"restoring old on/off states preserves the edited refresh rate");
        File.WriteAllText(profile,baseline);
        string mouseIni="[HOTKEYS]\nSELFCAST=MButton\nAUTOCAST=XButton2\n[KEYBINDS]\n"+
            string.Join("\n",Enumerable.Range(0,42).Select(i=>WfeCommandBinding.Name(i)+"="+mouseSettings.CommandBindings[i].Key))+
            "\n[SMARTCAST]\n"+string.Join("\n",Enumerable.Range(0,42).Select(i=>WfeCommandBinding.Name(i)+"="+(mouseSettings.CommandBindings[i].SmartCast?"yes":"no")));
        File.WriteAllText(profile,mouseIni);var importedMouse=WfeLegacyImport.Read(root)!;
        check(JsonSerializer.Serialize(importedMouse.CommandBindings)==JsonSerializer.Serialize(mouseSettings.CommandBindings)&&
            importedMouse.SelfCastKey=="MButton"&&importedMouse.AutocastToggleKey=="XButton2",
            "selected legacy INI imports mouse/wheel names, directions, chords and physical helpers unchanged");
        var commandIni="[HOTKEYS]\nSELFCAST=Ctrl\nAUTOCAST=Alt\nISHEROONLY=yes\n[KEYBINDS]\n"+string.Join("\n",Enumerable.Range(0,42).Select(i=>WfeCommandBinding.Name(i)+"="+commands.CommandBindings[i].Key))+"\n[SMARTCAST]\n"+string.Join("\n",Enumerable.Range(0,42).Select(i=>WfeCommandBinding.Name(i)+"="+(commands.CommandBindings[i].SmartCast?"yes":"no")));
        File.WriteAllText(profile,commandIni);var importedCommands=WfeLegacyImport.Read(root)!;
        check(JsonSerializer.Serialize(importedCommands.CommandBindings)==JsonSerializer.Serialize(commands.CommandBindings)&&importedCommands.HotkeysHeroesOnly&&importedCommands.SelfCastKey=="Ctrl"&&importedCommands.AutocastToggleKey=="Alt","selected legacy INI imports every cell and helper key");
        var restoredCommands=WfeLegacyImport.ApplyEnabledStates(commands,new WfeSettings());
        check(restoredCommands.CommandBindings.All(b=>!b.SmartCast)&&restoredCommands.CommandBindings.Select(b=>b.Key).SequenceEqual(commands.CommandBindings.Select(b=>b.Key)),"legacy enablement restoration preserves keys while restoring all per-cell switches");
        File.WriteAllText(profile,baseline);
        var priorOff = original.Copy();
        foreach (var property in typeof(WfeSettings).GetProperties().Where(p => p.PropertyType == typeof(bool))) property.SetValue(priorOff, false);
        priorOff.CooldownRefreshMs = 333; priorOff.ManaBarColor = "FF335577"; priorOff.GraphicsFpsLimit = 144;
        var restored = WfeLegacyImport.ApplyEnabledStates(priorOff, original);
        foreach (var property in typeof(WfeSettings).GetProperties().Where(p => p.PropertyType == typeof(bool)))
            check(Equals(property.GetValue(restored), property.GetValue(original)), "restoring old enablement preserves original on/off: " + property.Name);
        check(restored.CooldownRefreshMs == 333 && restored.ManaBarColor == "FF335577" && restored.GraphicsFpsLimit == 144 &&
            !priorOff.Graphics && !priorOff.DamageNumbers, "old enablement recovery preserves numeric/color values and uses an independent settings copy");
        var explicitOff = JsonSerializer.SerializeToNode(defaults)!.AsObject();
        explicitOff["Wfe"] = JsonSerializer.SerializeToNode(priorOff);
        File.WriteAllText(configPath, explicitOff.ToJsonString());
        var preserved = new ConfigService(new Logger(), configPath).LoadConfigAsync().GetAwaiter().GetResult();
        check(!preserved.Wfe.LoadingNotification && !preserved.Wfe.DamageNumbers && !preserved.Wfe.Graphics && !preserved.Wfe.Buffs &&
            !preserved.Cheat && preserved.Wfe.GraphicsFpsLimit == 144, "saved opt-outs take precedence over restored defaults and retained old profiles");
        var missing = explicitOff["Wfe"]!.AsObject();
        foreach (var name in new[] { "Graphics", "HealthBar", "ExtendedBars", "Buffs", "ManaBarColors", "VSync" }) missing.Remove(name);
        File.WriteAllText(configPath, explicitOff.ToJsonString());
        var updated = new ConfigService(new Logger(), configPath).LoadConfigAsync().GetAwaiter().GetResult();
        check(updated.Wfe.Graphics && updated.Wfe.HealthBar && updated.Wfe.ExtendedBars && updated.Wfe.Buffs &&
            !updated.Wfe.ManaBarColors && !updated.Wfe.VSync && !updated.Wfe.DamageNumbers && !updated.Cheat,
            "previous integrated configs recover newly exposed options while retaining explicit values and the master switch");
        string buffIni="[BUFFUI]\nISENABLED=no\nISUPGRADEDBUFFBAR=yes\nISDRAWBUFFDURATION=no\nISDRAWAURADURATION=yes\nSHOWINDICATOR=no\nENABLEFADE=no\nREFRESHTIME=5\nTEXTSIZE=2.5\n";
        File.WriteAllText(profile,buffIni);
        var importedBuff=WfeLegacyImport.Read(root)!;
        check(!importedBuff.Buffs&&importedBuff.BuffUpgradedBar&&!importedBuff.BuffDuration&&importedBuff.AuraDuration&&!importedBuff.BuffIndicator&&!importedBuff.BuffFade&&importedBuff.BuffRefreshMs==5&&importedBuff.BuffTextSize==2.5,
            "selected old buff profile imports every original display option without enabling its master");
        check(File.ReadAllText(profile)==buffIni,"buff profile import remains read-only");
        string cooldownIni="[COOLDOWNUI]\nISENABLED=no\nSHOWINDICATOR=no\nDISPLAYTIME=no\nOVERRIDEINDICATOR=yes\n";
        File.WriteAllText(profile,cooldownIni);var importedCooldown=WfeLegacyImport.Read(root)!;
        check(importedCooldown.CooldownOverrideIndicator&&!importedCooldown.Cooldowns&&!importedCooldown.CooldownIndicator&&!importedCooldown.CooldownDisplayTime&&File.ReadAllText(profile)==cooldownIni,
            "legacy cooldown artwork imports without enabling its master, indicator or text switches");
        check(!WfeLegacyImport.ApplyEnabledStates(importedCooldown,new WfeSettings()).CooldownOverrideIndicator,
            "restoring original switch states also restores the disabled cooldown artwork override");
        var restoredBuff=WfeLegacyImport.ApplyEnabledStates(buffOptions,new WfeSettings());
        check(restoredBuff.BuffIndicator&&restoredBuff.BuffFade&&!restoredBuff.BuffUpgradedBar&&restoredBuff.BuffTextSize==2.5&&restoredBuff.BuffRefreshMs==5,
            "restoring old buff switches preserves custom text size and refresh interval");
        File.WriteAllText(profile, baseline.Replace("ISENABLED = yes", "ISENABLED = no").Replace("ISDRAWBUFFDURATION = yes", "ISDRAWBUFFDURATION = no"));
        var disabledMasters = WfeLegacyImport.Read(root)!;
        check(!disabledMasters.Graphics && !disabledMasters.CustomBars && !disabledMasters.Buffs && !disabledMasters.BuffDuration &&
            disabledMasters.AuraDuration && !disabledMasters.DamageNumbers, "legacy master switches stay off even when subordinate duration flags are on");
        foreach (var invalid in new[] {
            new WfeSettings { GraphicsFpsLimit = -1 }, new WfeSettings { AutoCastMouseDelayMs = 0 },
            new WfeSettings { QuickChatKey = "NumPad6\n[LAUNCHER]" }, new WfeSettings { QuickChatMessage = "bad\ntext" },
            new WfeSettings { QuickChatMessage = new string('x', 121) }
        }) check(invalid.ValidationError != null, "new controls reject invalid limits, hotkeys and multiline messages");
        string profileText = "[COOLDOWNUI]\nISENABLED=yes\nREFRESHTIME=250\nTEXTSIZE=2.5\n[MANABAR]\nCOLOUR=0xFF55AAFF\n[FUNCTIONS]\nMOUSELOCK=yes\nWIDESCREEN=yes\nFASTMENU=no\n[DELAY]\nRMCCLICK=5\n[GRAPHICS]\nISDIRECTX9=yes\n";
        File.WriteAllText(profile, profileText);
        File.WriteAllText(Path.Combine(root, "Mods", "WFESettings.ini"), "[SELECTED]\nFILE=custom.ini\n");
        File.WriteAllText(configPath, old.ToJsonString());
        var service = new ConfigService(new Logger(), configPath);
        var imported = service.LoadConfigAsync().GetAwaiter().GetResult();
        check(imported.Wfe.CooldownRefreshMs == 250 && imported.Wfe.CooldownTextSize == 2.5 && imported.Wfe.MouseLock &&
            imported.Wfe.ManaBarColor == "FF55AAFF" && imported.Wfe.RightClickDelayMs == 5 && !imported.Cheat,
            "selected legacy profile imports supported WFE options with safe interval bounds and unchanged master switch");
        check(File.ReadAllText(profile) == profileText && imported.WarcraftHelper.WideScreen && imported.Hotkeys.ValidationError == null,
            "legacy profile remains untouched and renderer and key settings keep their original owners");
        check(!imported.Wfe.FastMenu, "legacy explicit menu-acceleration opt-out is imported");
        File.WriteAllText(profile, "[COOLDOWNUI]\nREFRESHTIME=600\n[FUNCTIONS]\nFASTMENU=yes\n");
        var reloaded = new ConfigService(new Logger(), configPath).LoadConfigAsync().GetAwaiter().GetResult();
        check(reloaded.Wfe.CooldownRefreshMs == 250 && !reloaded.Wfe.FastMenu, "persisted WFE options take precedence over the old profile after first migration");
        reloaded.Cheat = true; reloaded.Wfe = edited;
        service.SaveConfigAsync(reloaded).GetAwaiter().GetResult();
        var saved = new ConfigService(new Logger(), configPath).LoadConfigAsync().GetAwaiter().GetResult();
        check(!saved.Wfe.FastMenu, "menu acceleration remains disabled through config save and reload");
        saved.Wfe.FastMenu = true;
        service.SaveConfigAsync(saved).GetAwaiter().GetResult();
        check(new ConfigService(new Logger(), configPath).LoadConfigAsync().GetAwaiter().GetResult().Wfe.FastMenu,
            "re-enabling menu acceleration reaches the next-launch settings");
        check(saved.Cheat && saved.Wfe.AuraDuration && saved.Wfe.DamageNumbers && saved.Wfe.CooldownMinutes && saved.Wfe.DamageDurationSeconds == 3.5,
            "WFE master switch and optional settings survive config.json round trips");
        // Only the replaced binaries move; user profiles and unrelated plugins remain available.
        File.WriteAllText(Path.Combine(root, "Mods", "WFEDll.dll"), "old plugin");
        File.WriteAllText(Path.Combine(root, "Mods", "other.dll"), "keep");
        string? backup = war3apienvWPF.LegacyMemoryOptimizationMigration.BackupWfe(root);
        check(backup != null && File.Exists(Path.Combine(backup, "Mods", "WFEDll.dll")) &&
            !File.Exists(Path.Combine(root, "Mods", "WFEDll.dll")) && File.Exists(profile) &&
            File.Exists(Path.Combine(root, "Mods", "other.dll")), "WFE upgrade backs up old DLLs and preserves profiles and other plugins");
        File.WriteAllText(configPath, old.ToJsonString());
        File.WriteAllText(Path.Combine(root, "Mods", "WFESettings.ini"), "[SELECTED]\nFILE=../../outside.ini\n");
        var guarded = new ConfigService(new Logger(), configPath).LoadConfigAsync().GetAwaiter().GetResult();
        check(guarded.Wfe.CooldownRefreshMs == 100 && !guarded.Cheat && File.Exists(profile) && guarded.Name == "原有玩家",
            "legacy profile paths cannot escape Mods/Profiles and invalid migrations preserve defaults and source files");
    }
    public static void RunCameraDefaults(string fixture, Action<bool,string> check)
    {
        string directory=Path.Combine(fixture,"camera-defaults");Directory.CreateDirectory(directory);
        string path=Path.Combine(directory,"custom.ini");
        const string ini="[CAMERA]\r\nCAMERAMODIFIABLE=no\r\nDISTANCE=2200.5\r\nHEIGHT=123.25\r\nYAW=135.5\r\nPITCH=315.75\r\n";
        File.WriteAllText(path,ini);
        var imported=WfeLegacyImport.ReadProfile(path)!;
        using var document=JsonDocument.Parse(JsonSerializer.Serialize(imported));
        foreach(var pair in new[]{("CameraDefaultDistance",2200.5),("CameraDefaultHeight",123.25),("CameraDefaultIncline",315.75),("CameraDefaultRotation",135.5)})
            check(document.RootElement.TryGetProperty(pair.Item1,out var value)&&value.GetDouble()==pair.Item2,"legacy custom initial camera value survives import: "+pair.Item1);
        check(!imported.CameraModifiable&&File.ReadAllText(path)==ini,"camera default import preserves opt-out and source bytes");
        File.WriteAllBytes(Path.Combine(directory,"export.ini"),WfeLegacyImport.CreateProfile(imported));
        string exported=File.ReadAllText(Path.Combine(directory,"export.ini"));
        check(exported.Contains("DISTANCE = 2200.5")&&exported.Contains("HEIGHT = 123.25")&&exported.Contains("YAW = 135.5")&&exported.Contains("PITCH = 315.75"),"legacy export retains four custom camera defaults without fixed-value replacement");
        var defaults=JsonSerializer.Deserialize<WfeSettings>("{}")!;
        check(!defaults.CameraModifiable&&defaults.CameraDefaultDistance==1650&&defaults.CameraDefaultHeight==0&&defaults.CameraDefaultIncline==304&&defaults.CameraDefaultRotation==90&&defaults.CameraOverrideKey==""&&defaults.CameraRestoreKey==""&&defaults.CameraDistanceKey==""&&defaults.CameraHeightKey==""&&defaults.CameraInclineKey==""&&defaults.CameraRotationKey=="","old JSON retains the original camera defaults without enabling controls or shortcuts");
        var edited=imported.Copy();edited.CameraDefaultDistance=20000.123456789;edited.CameraDefaultHeight=-1000.123456789;edited.CameraDefaultIncline=-56.123456789;edited.CameraDefaultRotation=720.123456789;
        string json=JsonSerializer.Serialize(edited);check(edited.ValidationError==null&&JsonSerializer.Serialize(edited.Copy())==json&&JsonSerializer.Serialize(JsonSerializer.Deserialize<WfeSettings>(json))==json,"precise signed and multi-turn camera defaults copy and JSON roundtrip without clamping saved values");
        string precisePath=Path.Combine(directory,"precise.ini");File.WriteAllBytes(precisePath,WfeLegacyImport.CreateProfile(edited));
        check(JsonSerializer.Serialize(WfeLegacyImport.ReadProfile(precisePath))==json,"INI export and import preserve exact camera decimals and values outside adjustment bounds");
        var enabledOnly=WfeLegacyImport.ApplyEnabledStates(edited,new WfeSettings{CameraModifiable=true});
        check(enabledOnly.CameraModifiable&&enabledOnly.CameraDefaultDistance==edited.CameraDefaultDistance&&enabledOnly.CameraDefaultHeight==edited.CameraDefaultHeight&&enabledOnly.CameraDefaultIncline==edited.CameraDefaultIncline&&enabledOnly.CameraDefaultRotation==edited.CameraDefaultRotation,"restoring enablement preserves all four edited camera defaults");
        var app=ConfigValidator.GetDefaultConfig();app.Wfe=edited.Copy();string configPath=Path.Combine(directory,"settings.json");var service=new ConfigService(new Logger(),configPath);
        service.SaveConfigAsync(app).GetAwaiter().GetResult();
        check(JsonSerializer.Serialize(service.LoadConfigAsync().GetAwaiter().GetResult().Wfe)==json,"formal configuration save and reload retain custom camera defaults and disabled switch");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-camera-defaults-parity.json"),json);
        foreach(var name in new[]{"CameraDefaultDistance","CameraDefaultHeight","CameraDefaultIncline","CameraDefaultRotation"}){
            foreach(double endpoint in new[]{-(double)float.MaxValue,(double)float.MaxValue}){
                var value=edited.Copy();typeof(WfeSettings).GetProperty(name)!.SetValue(value,endpoint);File.WriteAllBytes(precisePath,WfeLegacyImport.CreateProfile(value));
                check(value.ValidationError==null&&JsonSerializer.Serialize(WfeLegacyImport.ReadProfile(precisePath))==JsonSerializer.Serialize(value),"each finite float endpoint survives INI without rounding outside the game range: "+name);
            }
            foreach(double invalid in new[]{double.NaN,double.PositiveInfinity,double.NegativeInfinity,1e300,-1e300,Math.BitIncrement((double)float.MaxValue),-Math.BitIncrement((double)float.MaxValue)}){
                var value=edited.Copy();typeof(WfeSettings).GetProperty(name)!.SetValue(value,invalid);check(value.ValidationError!=null,"non-finite or unrepresentable camera defaults cannot be saved: "+name);
            }
            foreach(string invalid in new[]{"null","true","\"2200\"","[]","{}"}){
                bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\""+name+"\":"+invalid+"}");}catch(JsonException){rejected=true;}
                check(rejected,"camera default JSON rejects incorrect numeric types: "+name);
            }
        }
        foreach(string key in new[]{"DISTANCE","HEIGHT","PITCH","YAW"})foreach(string invalid in new[]{"NaN","Infinity","-Infinity","1e300","-1e300","text"}){
            File.WriteAllText(path,"[CAMERA]\n"+key+"="+invalid+"\n");bool rejected=false;try{WfeLegacyImport.ReadProfile(path);}catch(InvalidDataException){rejected=true;}
            check(rejected,"INI camera default rejects non-finite malformed and unrepresentable values: "+key);
        }
    }
    public static void CheckNativeCameraDefaults(Action<bool,string> check)
    {
        string jsonPath=Path.Combine(AppContext.BaseDirectory,"wfe-camera-defaults-parity.json");
        var expected=JsonSerializer.Deserialize<WfeSettings>(File.ReadAllText(jsonPath))!;
        var actual=WfeLegacyImport.ReadProfile(jsonPath+".native.ini");
        check(actual.CameraDefaultDistance==expected.CameraDefaultDistance&&actual.CameraDefaultHeight==expected.CameraDefaultHeight&&actual.CameraDefaultIncline==expected.CameraDefaultIncline&&actual.CameraDefaultRotation==expected.CameraDefaultRotation,"actual native INI output reads back all four exact camera values through the formal launcher importer");
        check(!actual.CameraModifiable&&actual.CameraOverrideKey==""&&actual.CameraRestoreKey=="","native INI roundtrip preserves camera opt-out and empty action keys");
    }
    private sealed class Logger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
}
