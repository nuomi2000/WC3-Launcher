using System.IO;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

internal static partial class WfeSettingsTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        RunCameraDefaults(fixture,check);
        var defaults = ConfigValidator.GetDefaultConfig();
        check(!defaults.Wfe.EnforceHotkeys,"original hotkey enforcement remains disabled by default");
        var enforcedKeys=new WfeSettings{EnforceHotkeys=true,AutoCast=false,FastMenu=false,DamageTextSize=15};enforcedKeys.CommandBindings[12].Key="Ctrl+1";
        var enforcedJson=JsonSerializer.Serialize(enforcedKeys);
        check(enforcedKeys.ValidationError==null&&JsonSerializer.Serialize(enforcedKeys.Copy())==enforcedJson&&JsonSerializer.Serialize(JsonSerializer.Deserialize<WfeSettings>(enforcedJson))==enforcedJson,"hotkey enforcement roundtrips independently of repeat settings and other saved values");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-enforce-hotkeys-parity.json"),enforcedJson);
        foreach(string raw in new[]{"null","1","\"yes\"","[]","{}"}){bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\"EnforceHotkeys\":"+raw+"}");}catch(JsonException){rejected=true;}check(rejected,"hotkey enforcement requires an actual JSON boolean");}
        string enforcedRoot=Path.Combine(fixture,"enforced-hotkeys-import"),enforcedProfile=Path.Combine(enforcedRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(enforcedProfile)!);
        const string enforcedIni="[FUNCTIONS]\r\nENFORCEHOTKEYS=yes\r\nAUTOCAST=no\r\nFASTMENU=no\r\n";File.WriteAllText(enforcedProfile,enforcedIni);
        var importedEnforced=WfeLegacyImport.Read(enforcedRoot)!;
        check(importedEnforced.EnforceHotkeys&&!importedEnforced.AutoCast&&!importedEnforced.FastMenu&&File.ReadAllText(enforcedProfile)==enforcedIni,"selected original enforcement and opt-outs import without changing source INI bytes");
        var restoredEnforced=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{EnforceHotkeys=true,DamageTextSize=15},new WfeSettings());
        check(!restoredEnforced.EnforceHotkeys&&restoredEnforced.DamageTextSize==15,"original enablement restore preserves numeric edits and restores the disabled enforcement flag");
        check(!defaults.Wfe.InterfaceUpgraded,"upgraded interface retains an independent disabled default");
        var upgradedInterface=new WfeSettings{InterfaceModification=true,InterfaceUpgraded=true,InterfaceAutoAspectRatio=true,InterfaceAspectRatio=4,InterfaceItemBar=false,DamageTextSize=15};
        var upgradedJson=JsonSerializer.Serialize(upgradedInterface);
        check(upgradedInterface.ValidationError==null&&JsonSerializer.Serialize(upgradedInterface.Copy())==upgradedJson&&JsonSerializer.Serialize(JsonSerializer.Deserialize<WfeSettings>(upgradedJson))==upgradedJson,"upgraded interface and original display settings survive copy and JSON without changing ratio IDs");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-upgraded-interface-parity.json"),upgradedJson);
        foreach(string raw in new[]{"null","1","\"yes\"","[]","{}"}){bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\"InterfaceUpgraded\":"+raw+"}");}catch(JsonException){rejected=true;}check(rejected,"upgraded interface JSON requires an actual boolean");}
        string upgradedRoot=Path.Combine(fixture,"upgraded-interface-import"),upgradedProfile=Path.Combine(upgradedRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(upgradedProfile)!);
        const string upgradedIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\n[UPGRADEDUI]\r\nISENABLED=yes\r\n";File.WriteAllText(upgradedProfile,upgradedIni);
        var importedUpgraded=WfeLegacyImport.Read(upgradedRoot)!;
        check(importedUpgraded.InterfaceModification&&importedUpgraded.InterfaceUpgraded&&File.ReadAllText(upgradedProfile)==upgradedIni,"original upgraded-UI INI imports both switches without rewriting its source");
        var restoredUpgraded=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceUpgraded=true,InterfaceAspectRatio=4,DamageTextSize=15},new WfeSettings());
        check(!restoredUpgraded.InterfaceUpgraded&&!restoredUpgraded.InterfaceModification&&restoredUpgraded.InterfaceAspectRatio==4&&restoredUpgraded.DamageTextSize==15,"restoring original enabled states disables new UI while preserving edited numeric settings");
        string[] rangeKeys=["RangeAttackKey","RangeAttackHoverKey","RangeSightKey","RangeSpellKey","RangeSpellHoverKey"];
        string[] rangeColors=["RangeAttackColor","RangeSightColor","RangeSpellColor"];
        check(rangeKeys.All(n=>(string)typeof(WfeSettings).GetProperty(n)!.GetValue(defaults.Wfe)! =="")&&!defaults.Wfe.RangeCustomColors&&rangeColors.All(n=>(string)typeof(WfeSettings).GetProperty(n)!.GetValue(defaults.Wfe)! =="FF00FFFF"),"range indicators retain empty disabled hold keys and the original cyan colors without enabling new behavior");
        var ranges=new WfeSettings{RangeAttackKey="F8",RangeAttackHoverKey="Shift+F8",RangeSightKey="Alt+F8",RangeSpellKey="Ctrl",RangeSpellHoverKey="Ctrl+F9",RangeCustomColors=true,RangeAttackColor="FF123456",RangeSightColor="AA234567",RangeSpellColor="00345678"};
        string rangeJson=JsonSerializer.Serialize(ranges);
        check(ranges.ValidationError==null&&JsonSerializer.Serialize(JsonSerializer.Deserialize<WfeSettings>(rangeJson))==rangeJson&&JsonSerializer.Serialize(ranges.Copy())==rangeJson,"all five range hold keys three ARGB tints and the independent color switch survive JSON and copy operations");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-range-parity.json"),rangeJson);
        foreach(string name in rangeKeys){
            foreach(string good in new[]{"","F8","Ctrl","Alt","Shift","Ctrl+Alt+Shift+F12","MButton","Shift+XButton1"}){var value=new WfeSettings();typeof(WfeSettings).GetProperty(name)!.SetValue(value,good);check(value.ValidationError==null,"range holds accept supported keyboard mouse and helper keys: "+name);}
            foreach(string? bad in new string?[]{null,"WheelUp","WheelDown","Enter","Ctrl+","Ctrl+Ctrl+F8","Win+F8","bad\ntext",new string('x',41)}){var value=new WfeSettings();typeof(WfeSettings).GetProperty(name)!.SetValue(value,bad);check(value.ValidationError!=null,"range holds reject invalid null wheel and unbounded bindings: "+name);}
            foreach(string raw in new[]{"1","true","[]","{}"}){bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\""+name+"\":"+raw+"}");}catch(JsonException){rejected=true;}check(rejected,"range key JSON types are strict: "+name);}
        }
        foreach(string name in rangeColors)foreach(string? bad in new string?[]{null,"","FFF","FFFFFFFFF","FFGG0000","0xFF00FF"}){var value=new WfeSettings();typeof(WfeSettings).GetProperty(name)!.SetValue(value,bad);check(value.ValidationError!=null,"range colors require exactly eight ARGB hexadecimal digits: "+name);}
        foreach(string raw in new[]{"null","1","\"yes\""}){bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\"RangeCustomColors\":"+raw+"}");}catch(JsonException){rejected=true;}check(rejected,"range custom-color JSON types are strict");}
        var rangeShared=new WfeSettings{RangeAttackKey="F8",RangeSightKey="f8",RangeSpellKey="Ctrl",SelfCastKey="Ctrl"};check(rangeShared.ValidationError==null,"range holds may share each other and pure helper modifiers");
        var rangeConflict=new WfeSettings{RangeAttackKey="Q"};rangeConflict.CommandBindings[0].Key="q";check(rangeConflict.ValidationError!=null,"range holds cannot silently steal an exact command key chord");
        foreach(string name in new[]{"UnitSaveKey","UtilityPauseKey","CameraOverrideKey","SelfCastKey","AutocastToggleKey"}){var value=new WfeSettings{RangeAttackKey="Ctrl+F8"};typeof(WfeSettings).GetProperty(name)!.SetValue(value,"ctrl+f8");check(value.ValidationError!=null,"range holds reject duplicate existing action chords: "+name);}
        check(new WfeSettings{RangeAttackKey="F1",HeroHotkeys=true}.ValidationError!=null&&new WfeSettings{RangeAttackKey="F1",HeroHotkeys=false}.ValidationError==null,"range hero key conflicts follow the existing hero switch instead of enabling it");
        check(new WfeSettings{RangeAttackKey="NumPad6",QuickChat=true}.ValidationError!=null&&new WfeSettings{RangeAttackKey="NumPad6",QuickChat=false}.ValidationError==null,"range quick-chat conflicts follow the existing chat switch");
        string rangeRoot=Path.Combine(fixture,"ranges-import"),rangeProfile=Path.Combine(rangeRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(rangeProfile)!);
        const string rangeIni="[HOTKEYS]\r\nDRAWATTACK=F8\r\nDRAWATTACKONHOVER=Shift+F8\r\nDRAWSIGHTRADIUS=Alt+F8\r\nDRAWSPELLAOE=Ctrl\r\nDRAWSPELLAOEONHOVER=Ctrl+F9\r\n[INDICATORS]\r\nISCOLOURENABLED=yes\r\nATTACKCOLOUR=0xFF123456\r\nSIGHTRADIUSCOLOUR=0xAA234567\r\nSPELLAOECOLOUR=0x00345678\r\n";File.WriteAllText(rangeProfile,rangeIni);
        var importedRanges=WfeLegacyImport.Read(rangeRoot)!;
        check(rangeKeys.Concat(rangeColors).All(n=>Equals(typeof(WfeSettings).GetProperty(n)!.GetValue(importedRanges),typeof(WfeSettings).GetProperty(n)!.GetValue(ranges)))&&importedRanges.RangeCustomColors&&importedRanges.ValidationError==null&&File.ReadAllText(rangeProfile)==rangeIni,"all original indicator INI fields import without changing original bytes or unrelated options");
        var restoredRanges=WfeLegacyImport.ApplyEnabledStates(ranges,new());check(!restoredRanges.RangeCustomColors&&restoredRanges.RangeAttackKey=="F8"&&restoredRanges.RangeAttackColor=="FF123456","restoring original switches retains configured circle hotkeys and colors");
        check(!defaults.Wfe.InterfaceAllyAbilityBar&&!defaults.Wfe.InterfaceModification,"ally ability display retains original disabled default independently of interface master");
        var allyUi=new WfeSettings{InterfaceAllyAbilityBar=true,InterfaceModification=false};
        var allyUiJson=JsonSerializer.Serialize(allyUi);var allyUiRoundtrip=JsonSerializer.Deserialize<WfeSettings>(allyUiJson)!;
        check(allyUiRoundtrip.InterfaceAllyAbilityBar&&!allyUiRoundtrip.InterfaceModification&&allyUiRoundtrip.InterfaceAbilityBar&&allyUiRoundtrip.InterfaceItemBar,"independent ally skill switch roundtrips without enabling interface master or changing command and item visibility");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-ally-ability-parity.json"),allyUiJson);
        foreach(string value in new[]{"null","1","\"yes\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\"InterfaceAllyAbilityBar\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"ally skill display rejects malformed JSON boolean "+value);
        }
        string allyUiRoot=Path.Combine(fixture,"wfe-ally-ability"),allyUiProfile=Path.Combine(allyUiRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(allyUiProfile)!);
        const string allyUiIni="[INTERFACE]\r\nISCUSTOMUIDRAW=no\r\nISALLYABILITYBAR=yes\r\n";File.WriteAllText(allyUiProfile,allyUiIni);
        var importedAllyUi=WfeLegacyImport.Read(allyUiRoot)!;
        check(importedAllyUi.InterfaceAllyAbilityBar&&!importedAllyUi.InterfaceModification&&importedAllyUi.InterfaceAbilityBar&&File.ReadAllText(allyUiProfile)==allyUiIni,"original independent ally skill key imports without rewriting profile or changing interface master");
        var restoredAllyUi=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAllyAbilityBar=true,DamageTextSize=15},new WfeSettings());
        check(!restoredAllyUi.InterfaceAllyAbilityBar&&restoredAllyUi.DamageTextSize==15,"ally enabled-state restore preserves edited numeric settings");
        check(defaults.Wfe.InterfaceReplayPanel&&!defaults.Wfe.InterfaceModification,"replay panel keeps original visible default under disabled interface master");
        var replayUi=new WfeSettings{InterfaceModification=true,InterfaceReplayPanel=false};
        var replayUiJson=JsonSerializer.Serialize(replayUi);var replayUiRoundtrip=JsonSerializer.Deserialize<WfeSettings>(replayUiJson)!;
        check(replayUiRoundtrip.InterfaceModification&&!replayUiRoundtrip.InterfaceReplayPanel&&replayUiRoundtrip.InterfaceLeaderboard&&replayUiRoundtrip.InterfaceMultiboard,"replay display roundtrips independently of board choices");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-replay-ui-parity.json"),replayUiJson);
        foreach(string value in new[]{"null","1","\"no\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\"InterfaceReplayPanel\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"replay display rejects malformed boolean values");
        }
        string replayUiRoot=Path.Combine(fixture,"replay-ui-import"),replayUiProfile=Path.Combine(replayUiRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(replayUiProfile)!);
        const string replayUiIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\nISREPLAYPANEL=no\r\n";File.WriteAllText(replayUiProfile,replayUiIni);
        var importedReplayUi=WfeLegacyImport.Read(replayUiRoot)!;
        check(importedReplayUi.InterfaceModification&&!importedReplayUi.InterfaceReplayPanel&&importedReplayUi.InterfaceLeaderboard&&importedReplayUi.InterfaceMultiboard&&File.ReadAllText(replayUiProfile)==replayUiIni,"original replay key imports without rewriting source bytes or unrelated boards");
        var restoredReplayUi=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{DamageTextSize=15},importedReplayUi);
        check(restoredReplayUi.InterfaceModification&&!restoredReplayUi.InterfaceReplayPanel&&restoredReplayUi.DamageTextSize==15,"replay enabled-state restore retains edited numeric settings");
        check(defaults.Wfe.InterfaceLeaderboard&&defaults.Wfe.InterfaceMultiboard&&!defaults.Wfe.InterfaceModification,"leaderboard and multiboard retain original visible defaults under a disabled interface master");
        var boardUi=new WfeSettings{InterfaceModification=true,InterfaceLeaderboard=false,InterfaceMultiboard=false};
        var boardUiJson=JsonSerializer.Serialize(boardUi);var boardUiRoundtrip=JsonSerializer.Deserialize<WfeSettings>(boardUiJson)!;
        check(boardUiRoundtrip.InterfaceModification&&!boardUiRoundtrip.InterfaceLeaderboard&&!boardUiRoundtrip.InterfaceMultiboard&&boardUiRoundtrip.InterfaceBlackBars&&boardUiRoundtrip.InterfaceAbilityBar&&boardUiRoundtrip.InterfaceItemBar,"board display choices roundtrip independently of black bars command and inventory settings");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-board-ui-parity.json"),boardUiJson);
        foreach(string key in new[]{"InterfaceLeaderboard","InterfaceMultiboard"})foreach(string value in new[]{"null","1","\"no\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\""+key+"\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"board display settings reject malformed boolean values");
        }
        string boardUiRoot=Path.Combine(fixture,"board-ui-import"),boardUiProfile=Path.Combine(boardUiRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(boardUiProfile)!);
        const string boardUiIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\nISLEADERBOARD=no\r\nISMULTIBOARD=no\r\n";File.WriteAllText(boardUiProfile,boardUiIni);
        var importedBoardUi=WfeLegacyImport.Read(boardUiRoot)!;
        check(importedBoardUi.InterfaceModification&&!importedBoardUi.InterfaceLeaderboard&&!importedBoardUi.InterfaceMultiboard&&importedBoardUi.InterfaceBlackBars&&importedBoardUi.InterfaceAbilityBar&&File.ReadAllText(boardUiProfile)==boardUiIni,"original leaderboard and multiboard INI keys import without rewriting profile bytes or unrelated choices");
        var restoredBoardUi=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAspectRatio=4,DamageTextSize=15},importedBoardUi);
        check(restoredBoardUi.InterfaceModification&&!restoredBoardUi.InterfaceLeaderboard&&!restoredBoardUi.InterfaceMultiboard&&restoredBoardUi.InterfaceAspectRatio==4&&restoredBoardUi.DamageTextSize==15,"board enabled-state restore preserves edited numeric settings");
        check(defaults.Wfe.InterfaceAbilityBar&&defaults.Wfe.InterfaceItemBar&&!defaults.Wfe.InterfaceModification,"ability and item bars retain their original visible defaults under a disabled interface master");
        var commandUi=new WfeSettings{InterfaceModification=true,InterfaceAbilityBar=false,InterfaceItemBar=false};
        var commandUiJson=JsonSerializer.Serialize(commandUi);var commandUiRoundtrip=JsonSerializer.Deserialize<WfeSettings>(commandUiJson)!;
        check(commandUiRoundtrip.InterfaceModification&&!commandUiRoundtrip.InterfaceAbilityBar&&!commandUiRoundtrip.InterfaceItemBar&&commandUiRoundtrip.InterfaceInfoBar&&commandUiRoundtrip.InterfaceInventoryCover&&commandUiRoundtrip.InterfaceConsole,"command and inventory display choices roundtrip independently of info bar cover and console");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-command-ui-parity.json"),commandUiJson);
        foreach(string key in new[]{"InterfaceAbilityBar","InterfaceItemBar"})foreach(string value in new[]{"null","1","\"no\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\""+key+"\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"command and inventory display settings reject malformed boolean values");
        }
        string commandUiRoot=Path.Combine(fixture,"command-ui-import"),commandUiProfile=Path.Combine(commandUiRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(commandUiProfile)!);
        const string commandUiIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\nISABILITYBAR=no\r\nISITEMBAR=no\r\n";File.WriteAllText(commandUiProfile,commandUiIni);
        var importedCommandUi=WfeLegacyImport.Read(commandUiRoot)!;
        check(importedCommandUi.InterfaceModification&&!importedCommandUi.InterfaceAbilityBar&&!importedCommandUi.InterfaceItemBar&&importedCommandUi.InterfaceInfoBar&&importedCommandUi.InterfaceInventoryCover&&File.ReadAllText(commandUiProfile)==commandUiIni,"original ability and item INI keys import without rewriting source bytes or other interface choices");
        var restoredCommandUi=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAspectRatio=4,DamageTextSize=15},importedCommandUi);
        check(restoredCommandUi.InterfaceModification&&!restoredCommandUi.InterfaceAbilityBar&&!restoredCommandUi.InterfaceItemBar&&restoredCommandUi.InterfaceAspectRatio==4&&restoredCommandUi.DamageTextSize==15,"command display enabled-state restore preserves edited numeric settings");
        check(defaults.Wfe.InterfaceInfoBar&&!defaults.Wfe.InterfaceModification,"info bar retains its original visible default under a disabled interface master");
        var infoBar=new WfeSettings{InterfaceModification=true,InterfaceInfoBar=false};
        var infoBarJson=JsonSerializer.Serialize(infoBar);var infoBarRoundtrip=JsonSerializer.Deserialize<WfeSettings>(infoBarJson)!;
        check(infoBarRoundtrip.InterfaceModification&&!infoBarRoundtrip.InterfaceInfoBar&&infoBarRoundtrip.InterfaceConsole&&infoBarRoundtrip.InterfaceInventoryCover&&infoBarRoundtrip.InterfaceBlackBars&&infoBarRoundtrip.InterfaceHeroBar,"info-bar JSON choice roundtrips without changing other interface switches");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-info-bar-parity.json"),infoBarJson);
        foreach(string value in new[]{"null","1","\"no\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\"InterfaceInfoBar\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"info-bar settings reject malformed boolean values");
        }
        string infoBarRoot=Path.Combine(fixture,"info-bar-import"),infoBarProfile=Path.Combine(infoBarRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(infoBarProfile)!);
        const string infoBarIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\nISINFOBAR=no\r\n";File.WriteAllText(infoBarProfile,infoBarIni);
        var importedInfoBar=WfeLegacyImport.Read(infoBarRoot)!;
        check(importedInfoBar.InterfaceModification&&!importedInfoBar.InterfaceInfoBar&&importedInfoBar.InterfaceConsole&&importedInfoBar.InterfaceInventoryCover&&File.ReadAllText(infoBarProfile)==infoBarIni,"original info-bar INI imports without rewriting the profile or other switches");
        var restoredInfoBar=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAspectRatio=4,DamageTextSize=15},importedInfoBar);
        check(restoredInfoBar.InterfaceModification&&!restoredInfoBar.InterfaceInfoBar&&restoredInfoBar.InterfaceAspectRatio==4&&restoredInfoBar.DamageTextSize==15,"info-bar enabled-state restore preserves edited aspect and damage size");
        check(defaults.Wfe.InterfaceBlackBars&&!defaults.Wfe.InterfaceModification,"black bars preserve the original visible default under a disabled interface master");
        var blackBars=new WfeSettings{InterfaceModification=true,InterfaceBlackBars=false};
        var blackBarsJson=JsonSerializer.Serialize(blackBars);var blackBarsRoundtrip=JsonSerializer.Deserialize<WfeSettings>(blackBarsJson)!;
        check(blackBarsRoundtrip.InterfaceModification&&!blackBarsRoundtrip.InterfaceBlackBars&&blackBarsRoundtrip.InterfaceConsole&&blackBarsRoundtrip.InterfaceInventoryCover&&blackBarsRoundtrip.InterfaceHeroBar,"black-bar JSON choice roundtrips without changing other interface switches");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-black-bars-parity.json"),blackBarsJson);
        foreach(string value in new[]{"null","1","\"no\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\"InterfaceBlackBars\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"black-bar settings reject malformed boolean values");
        }
        string blackBarsRoot=Path.Combine(fixture,"black-bars-import"),blackBarsProfile=Path.Combine(blackBarsRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(blackBarsProfile)!);
        const string blackBarsIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\nISBLACKBARS=no\r\n";File.WriteAllText(blackBarsProfile,blackBarsIni);
        var importedBlackBars=WfeLegacyImport.Read(blackBarsRoot)!;
        check(importedBlackBars.InterfaceModification&&!importedBlackBars.InterfaceBlackBars&&importedBlackBars.InterfaceConsole&&File.ReadAllText(blackBarsProfile)==blackBarsIni,"original black-bar INI imports without rewriting the profile or other switches");
        var restoredBlackBars=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAspectRatio=4,DamageTextSize=15},importedBlackBars);
        check(restoredBlackBars.InterfaceModification&&!restoredBlackBars.InterfaceBlackBars&&restoredBlackBars.InterfaceAspectRatio==4&&restoredBlackBars.DamageTextSize==15,"black-bar enabled-state restore preserves edited aspect and damage size");
        check(defaults.Wfe.InterfaceConsole&&defaults.Wfe.InterfaceInventoryCover&&!defaults.Wfe.InterfaceModification,"console and inventory cover retain original visible defaults under a disabled master");
        var panels=new WfeSettings{InterfaceModification=true,InterfaceConsole=false,InterfaceInventoryCover=false};
        var panelsJson=JsonSerializer.Serialize(panels);var panelsRoundtrip=JsonSerializer.Deserialize<WfeSettings>(panelsJson)!;
        check(panelsRoundtrip.InterfaceModification&&!panelsRoundtrip.InterfaceConsole&&!panelsRoundtrip.InterfaceInventoryCover&&panelsRoundtrip.InterfaceHeroBar&&panelsRoundtrip.InterfacePortrait&&panelsRoundtrip.InterfaceMinimap&&panelsRoundtrip.InterfaceMouseTooltip,"console and cover roundtrip independently without changing other native interface choices");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-hud-panels-parity.json"),panelsJson);
        foreach(string key in new[]{"InterfaceConsole","InterfaceInventoryCover"})foreach(string value in new[]{"null","1","\"no\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\""+key+"\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"console and cover settings reject malformed boolean values");
        }
        string panelRoot=Path.Combine(fixture,"hud-panels-import"),panelProfile=Path.Combine(panelRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(panelProfile)!);
        const string panelIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\nISCONSOLE=no\r\nISINVENTORYCOVER=no\r\n";File.WriteAllText(panelProfile,panelIni);
        var importedPanel=WfeLegacyImport.Read(panelRoot)!;
        check(importedPanel.InterfaceModification&&!importedPanel.InterfaceConsole&&!importedPanel.InterfaceInventoryCover&&importedPanel.InterfacePortrait&&File.ReadAllText(panelProfile)==panelIni,"original console and cover INI keys import without changing other choices or source bytes");
        var restoredPanel=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAspectRatio=4,DamageTextSize=15},importedPanel);
        check(restoredPanel.InterfaceModification&&!restoredPanel.InterfaceConsole&&!restoredPanel.InterfaceInventoryCover&&restoredPanel.InterfaceAspectRatio==4&&restoredPanel.DamageTextSize==15,"console and cover enabled-state restore preserves edited aspect and damage size");
        check(defaults.Wfe.InterfaceMinimapButtons&&defaults.Wfe.InterfacePortrait&&defaults.Wfe.InterfaceTooltip&&defaults.Wfe.InterfaceMouseTooltip&&!defaults.Wfe.InterfaceModification,
            "native layout controls retain original visible and mouse-attachment defaults under a disabled master");
        var layout=new WfeSettings{InterfaceModification=true,InterfaceMinimapButtons=false,InterfacePortrait=false,InterfaceTooltip=false,InterfaceMouseTooltip=false};
        var layoutJson=JsonSerializer.Serialize(layout);var layoutRoundtrip=JsonSerializer.Deserialize<WfeSettings>(layoutJson)!;
        check(layoutRoundtrip.InterfaceModification&&!layoutRoundtrip.InterfaceMinimapButtons&&!layoutRoundtrip.InterfacePortrait&&!layoutRoundtrip.InterfaceTooltip&&!layoutRoundtrip.InterfaceMouseTooltip&&layoutRoundtrip.InterfaceHeroBar&&layoutRoundtrip.InterfaceMinimap&&layoutRoundtrip.InterfaceHeroOverheadTip&&!layoutRoundtrip.InterfaceSlimCursor,
            "native layout controls roundtrip independently without changing saved hero cursor and minimap choices");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-hud-controls-parity.json"),layoutJson);
        foreach(string key in new[]{"InterfaceMinimapButtons","InterfacePortrait","InterfaceTooltip","InterfaceMouseTooltip"})foreach(string value in new[]{"null","1","\"no\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\""+key+"\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"native layout control settings reject malformed boolean values");
        }
        string layoutRoot=Path.Combine(fixture,"hud-controls-import"),layoutProfile=Path.Combine(layoutRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(layoutProfile)!);
        const string layoutIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\nISMINIMAPBUTTONS=no\r\nISPORTRAIT=no\r\nISTOOLTIP=no\r\nISATTACHTOOLTIP=no\r\n";File.WriteAllText(layoutProfile,layoutIni);
        var importedLayout=WfeLegacyImport.Read(layoutRoot)!;
        check(importedLayout.InterfaceModification&&!importedLayout.InterfaceMinimapButtons&&!importedLayout.InterfacePortrait&&!importedLayout.InterfaceTooltip&&!importedLayout.InterfaceMouseTooltip&&importedLayout.InterfaceHeroBar&&File.ReadAllText(layoutProfile)==layoutIni,
            "original native layout keys import without changing other interface settings or the legacy profile");
        var restoredLayout=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAspectRatio=4,DamageTextSize=15},importedLayout);
        check(restoredLayout.InterfaceModification&&!restoredLayout.InterfaceMinimapButtons&&!restoredLayout.InterfacePortrait&&!restoredLayout.InterfaceTooltip&&!restoredLayout.InterfaceMouseTooltip&&restoredLayout.InterfaceAspectRatio==4&&restoredLayout.DamageTextSize==15,
            "native layout enabled-state restore preserves manual aspect and edited damage size");
        check(defaults.Wfe.InterfaceHeroBar&&!defaults.Wfe.InterfaceModification,
            "hero bar remains visible by default without enabling interface modification");
        var heroBar=new WfeSettings{InterfaceModification=true,InterfaceHeroBar=false};
        var heroBarJson=JsonSerializer.Serialize(heroBar);var heroBarRoundtrip=JsonSerializer.Deserialize<WfeSettings>(heroBarJson)!;
        check(heroBarRoundtrip.InterfaceModification&&!heroBarRoundtrip.InterfaceHeroBar&&heroBarRoundtrip.InterfaceUpperMenuBar&&heroBarRoundtrip.InterfaceResourceBar&&heroBarRoundtrip.InterfaceMinimap&&heroBarRoundtrip.InterfacePeonBar&&heroBarRoundtrip.InterfaceTimeOfDay&&heroBarRoundtrip.InterfaceHeroOverheadTip&&!heroBarRoundtrip.InterfaceSlimCursor,
            "independent hero-bar visibility roundtrips with all unrelated interface choices preserved");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-hero-bar-parity.json"),heroBarJson);
        foreach(string value in new[]{"null","1","\"no\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\"InterfaceHeroBar\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"hero-bar setting rejects malformed boolean values");
        }
        string heroBarRoot=Path.Combine(fixture,"hero-bar-import"),heroBarProfile=Path.Combine(heroBarRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(heroBarProfile)!);
        const string heroBarIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\nISHEROBAR=no\r\n";File.WriteAllText(heroBarProfile,heroBarIni);
        var importedHeroBar=WfeLegacyImport.Read(heroBarRoot)!;
        check(importedHeroBar.InterfaceModification&&!importedHeroBar.InterfaceHeroBar&&importedHeroBar.InterfaceUpperMenuBar&&importedHeroBar.InterfaceResourceBar&&importedHeroBar.InterfaceMinimap&&File.ReadAllText(heroBarProfile)==heroBarIni,
            "original hero-bar INI setting imports independently without changing the source profile");
        var restoredHeroBar=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAspectRatio=4},importedHeroBar);
        check(restoredHeroBar.InterfaceModification&&!restoredHeroBar.InterfaceHeroBar&&restoredHeroBar.InterfaceAspectRatio==4,
            "hero-bar enabled-state restore preserves the edited manual aspect value");
        check(defaults.Wfe.InterfaceMinimap&&defaults.Wfe.InterfacePeonBar&&defaults.Wfe.InterfaceTimeOfDay&&!defaults.Wfe.InterfaceModification,
            "minimap peon and time visibility default to original visible states without enabling the interface master");
        var elements=new WfeSettings{InterfaceModification=true,InterfaceMinimap=false,InterfacePeonBar=false,InterfaceTimeOfDay=false};
        var elementsJson=JsonSerializer.Serialize(elements);var elementsRoundtrip=JsonSerializer.Deserialize<WfeSettings>(elementsJson)!;
        check(!elementsRoundtrip.InterfaceMinimap&&!elementsRoundtrip.InterfacePeonBar&&!elementsRoundtrip.InterfaceTimeOfDay&&elementsRoundtrip.InterfaceUpperMenuBar&&elementsRoundtrip.InterfaceResourceBar&&elementsRoundtrip.InterfaceHeroOverheadTip&&!elementsRoundtrip.InterfaceSlimCursor,
            "new native HUD options roundtrip without changing existing display choices");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-hud-elements-parity.json"),elementsJson);
        foreach(string key in new[]{"InterfaceMinimap","InterfacePeonBar","InterfaceTimeOfDay"})foreach(string value in new[]{"null","1","\"no\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\""+key+"\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"new native HUD settings reject malformed boolean values");
        }
        string elementsRoot=Path.Combine(fixture,"hud-elements-import"),elementsProfile=Path.Combine(elementsRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(elementsProfile)!);
        const string elementsIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\nISMINIMAP=no\r\nISPEONBAR=no\r\nISTIMEOFDAYINDICATOR=no\r\n";File.WriteAllText(elementsProfile,elementsIni);
        var importedElements=WfeLegacyImport.Read(elementsRoot)!;
        check(importedElements.InterfaceModification&&!importedElements.InterfaceMinimap&&!importedElements.InterfacePeonBar&&!importedElements.InterfaceTimeOfDay&&importedElements.InterfaceUpperMenuBar&&importedElements.InterfaceResourceBar&&File.ReadAllText(elementsProfile)==elementsIni,
            "original minimap peon and time keys import independently without modifying the legacy profile");
        var restoredElements=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAspectRatio=4},importedElements);
        check(restoredElements.InterfaceModification&&!restoredElements.InterfaceMinimap&&!restoredElements.InterfacePeonBar&&!restoredElements.InterfaceTimeOfDay&&restoredElements.InterfaceAspectRatio==4,
            "legacy enabled-state restore includes all three new HUD options and retains the manual aspect value");
        check(!defaults.Wfe.InterfaceModification&&defaults.Wfe.InterfaceUpperMenuBar&&defaults.Wfe.InterfaceResourceBar,
            "native HUD visibility retains the original disabled master and visible menu/resource defaults");
        var hud=new WfeSettings{InterfaceModification=true,InterfaceUpperMenuBar=false,InterfaceResourceBar=false};
        var hudJson=JsonSerializer.Serialize(hud);var hudRoundtrip=JsonSerializer.Deserialize<WfeSettings>(hudJson)!;
        check(hudRoundtrip.InterfaceModification&&!hudRoundtrip.InterfaceUpperMenuBar&&!hudRoundtrip.InterfaceResourceBar&&hudRoundtrip.ValidationError==null&&hudRoundtrip.InterfaceHeroOverheadTip&&!hudRoundtrip.InterfaceSlimCursor,
            "independent HUD visibility roundtrips without changing hero tips, cursor or other saved settings");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-hud-parity.json"),hudJson);
        foreach(string key in new[]{"InterfaceModification","InterfaceUpperMenuBar","InterfaceResourceBar"})foreach(string value in new[]{"null","1","\"no\""}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\""+key+"\":"+value+"}");}catch(JsonException){rejected=true;}
            check(rejected,"HUD visibility fields require explicit boolean values");
        }
        string hudRoot=Path.Combine(fixture,"hud-import"),hudProfile=Path.Combine(hudRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(hudProfile)!);
        const string hudIni="[INTERFACE]\r\nISCUSTOMUIDRAW=yes\r\nISUPPERMENUBAR=no\r\nISRESOURCEBAR=no\r\n";File.WriteAllText(hudProfile,hudIni);
        var importedHud=WfeLegacyImport.Read(hudRoot)!;
        check(importedHud.InterfaceModification&&!importedHud.InterfaceUpperMenuBar&&!importedHud.InterfaceResourceBar&&File.ReadAllText(hudProfile)==hudIni,
            "all original HUD visibility INI fields import without changing the selected profile");
        var restoredHud=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAspectRatio=4},importedHud);
        check(restoredHud.InterfaceModification&&!restoredHud.InterfaceUpperMenuBar&&!restoredHud.InterfaceResourceBar&&restoredHud.InterfaceAspectRatio==4,
            "original HUD enabled states restore without resetting the edited manual aspect value");
        check(!defaults.Wfe.InterfaceSlimCursor&&!defaults.Wfe.InterfaceAutoAspectRatio&&defaults.Wfe.InterfaceAspectRatio==0,
            "cursor and aspect controls preserve the original disabled and NONE defaults");
        var cursor=new WfeSettings{InterfaceSlimCursor=true,InterfaceAutoAspectRatio=true,InterfaceAspectRatio=3};
        var cursorJson=JsonSerializer.Serialize(cursor);var cursorRoundtrip=JsonSerializer.Deserialize<WfeSettings>(cursorJson)!;
        check(cursorRoundtrip.InterfaceSlimCursor&&cursorRoundtrip.InterfaceAutoAspectRatio&&cursorRoundtrip.InterfaceAspectRatio==3&&cursorRoundtrip.ValidationError==null,
            "slim cursor and both aspect controls survive managed save and reload without enabling other switches");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-cursor-parity.json"),cursorJson);
        foreach(string invalid in new[]{"{\"InterfaceSlimCursor\":null}","{\"InterfaceSlimCursor\":1}","{\"InterfaceAutoAspectRatio\":\"yes\"}","{\"InterfaceAspectRatio\":null}","{\"InterfaceAspectRatio\":1.5}","{\"InterfaceAspectRatio\":true}","{\"InterfaceAspectRatio\":\"3\"}"}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>(invalid);}catch(JsonException){rejected=true;}check(rejected,"cursor booleans and integer aspect IDs reject malformed JSON types");
        }
        foreach(int badRatio in new[]{-1,5,int.MaxValue})check(new WfeSettings{InterfaceAspectRatio=badRatio}.ValidationError!=null,"unsupported manual aspect IDs cannot be saved");
        check(JsonSerializer.Deserialize<WfeSettings>("{\"InterfaceAspectRatio\":4}")!.ValidationError==null,"the original manual 32:9 option remains selectable and persisted");
        string cursorRoot=Path.Combine(fixture,"cursor-import"),cursorProfile=Path.Combine(cursorRoot,"Mods","Profiles","WFEConfig.ini");Directory.CreateDirectory(Path.GetDirectoryName(cursorProfile)!);
        const string cursorIni="[INTERFACE]\r\nISSLIMCURSOR=yes\r\n[UPGRADEDUI]\r\nISAUTOASPECTRATIO=yes\r\nASPECTRATIOID=3\r\n";File.WriteAllText(cursorProfile,cursorIni);
        var importedCursor=WfeLegacyImport.Read(cursorRoot)!;
        check(importedCursor.InterfaceSlimCursor&&importedCursor.InterfaceAutoAspectRatio&&importedCursor.InterfaceAspectRatio==3&&File.ReadAllText(cursorProfile)==cursorIni,
            "legacy slim cursor and aspect controls import all three original fields without editing the source INI");
        var restoredCursor=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{InterfaceAspectRatio=2},importedCursor);
        check(restoredCursor.InterfaceSlimCursor&&restoredCursor.InterfaceAutoAspectRatio&&restoredCursor.InterfaceAspectRatio==2,
            "restoring original cursor enablement preserves an edited manual aspect ratio");
        check(defaults.Wfe.InterfaceHeroOverheadTip,"hero native overhead tips remain enabled by default to preserve resource display");
        var hiddenHeroTip=new WfeSettings{InterfaceHeroOverheadTip=false};
        var hiddenHeroJson=JsonSerializer.Serialize(hiddenHeroTip);var hiddenHeroRoundtrip=JsonSerializer.Deserialize<WfeSettings>(hiddenHeroJson)!;
        check(!hiddenHeroRoundtrip.InterfaceHeroOverheadTip&&hiddenHeroRoundtrip.ValidationError==null&&hiddenHeroRoundtrip.HealthManaText==defaults.Wfe.HealthManaText,
            "explicit hero-tip opt-out survives JSON without changing other saved assistance switches");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-interface-parity.json"),hiddenHeroJson);
        foreach(string json in new[]{"{\"InterfaceHeroOverheadTip\":null}","{\"InterfaceHeroOverheadTip\":1}","{\"InterfaceHeroOverheadTip\":\"no\"}"}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>(json);}catch(JsonException){rejected=true;}check(rejected,"hero overhead tip requires a boolean setting");
        }
        string heroTipRoot=Path.Combine(fixture,"hero-tip-import"),heroTipProfile=Path.Combine(heroTipRoot,"Mods","Profiles","WFEConfig.ini");
        Directory.CreateDirectory(Path.GetDirectoryName(heroTipProfile)!);string heroTipIni="[INTERFACE]\r\nISHEROOVERHEADTIP = no\r\n";File.WriteAllText(heroTipProfile,heroTipIni);
        var importedHeroTip=WfeLegacyImport.Read(heroTipRoot)!;
        check(!importedHeroTip.InterfaceHeroOverheadTip&&importedHeroTip.ValidationError==null&&File.ReadAllText(heroTipProfile)==heroTipIni,
            "legacy hero overhead tip opt-out imports unchanged without editing the selected original profile");
        var restoredHeroTip=WfeLegacyImport.ApplyEnabledStates(new WfeSettings{DamageTextSize=15},importedHeroTip);
        check(!restoredHeroTip.InterfaceHeroOverheadTip&&restoredHeroTip.DamageTextSize==15,"restoring old hero-tip enablement preserves edited numeric settings");
        check(defaults.Wfe.FastMenu && !defaults.Cheat,
            "menu acceleration recovers the old default without enabling the WFE master switch");
        check(!defaults.Cheat && defaults.Wfe.ValidationError == null && defaults.Wfe.ManaBar && defaults.Wfe.Cooldowns && defaults.Wfe.DamageNumbers,
            "game assistance keeps its master switch off and has a bounded editable default profile");
        var old = JsonSerializer.SerializeToNode(defaults)!.AsObject(); old.Remove("Wfe"); old["Name"] = "原有玩家";
        check(JsonSerializer.Deserialize<AppConfig>(old.ToJsonString())!.Wfe.ValidationError == null,
            "older configs acquire WFE settings without requiring a settings file or enabling the plugin");
        foreach(var json in new[]{"{\"QuickChat\":false,\"QuickChatMessage\":\"\"}","{\"QuickChat\":false,\"QuickChatBindings\":[{\"Key\":\"F10\",\"Message\":\"\"}]}"}){
            var disabledChat=JsonSerializer.Deserialize<WfeSettings>(json)!;
            var savedChat=JsonSerializer.Deserialize<WfeSettings>(JsonSerializer.Serialize(disabledChat))!;
            check(savedChat.ValidationError==null&&!savedChat.QuickChat&&savedChat.QuickChatMessage==""&&savedChat.QuickChatSendToAll,
                "disabled quick chat preserves empty legacy and canonical messages without enabling saved switches");
            savedChat.QuickChat=true;check(savedChat.ValidationError!=null,"enabling an incomplete quick-chat row requires a message");
        }
        check(!new WfeSettings().CameraModifiable&&new WfeSettings().CameraFarZ==5000&&new WfeSettings().CameraFogZ==20000&&new WfeSettings().CameraOverrideKey=="","camera defaults preserve the original disabled switch and independently verified clipping distances");
        var camera=new WfeSettings {CameraModifiable=true,CameraDistanceStep=75,CameraHeightStep=25,CameraInclineStep=5,CameraRotationStep=15,CameraFarZ=12345,CameraFogZ=23456,CameraDistanceMin=300,CameraDistanceMax=9000,CameraHeightMin=-250,CameraHeightMax=2500,CameraOverrideKey="Ctrl+F12",CameraRestoreKey="Alt+F12",CameraDistanceKey="Ctrl",CameraHeightKey="Alt",CameraInclineKey="Shift",CameraRotationKey="Space"};
        var cameraJson=JsonSerializer.Serialize(camera);var cameraCopy=JsonSerializer.Deserialize<WfeSettings>(cameraJson)!;
        check(cameraCopy.ValidationError==null&&JsonSerializer.Serialize(cameraCopy)==cameraJson,"all camera values modifiers and action keys survive JSON round-trip unchanged");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-camera-parity.json"),cameraJson);
        foreach(var name in new[]{"CameraDistanceStep","CameraHeightStep","CameraInclineStep","CameraRotationStep","CameraFarZ","CameraFogZ","CameraDistanceMin","CameraDistanceMax","CameraHeightMin","CameraHeightMax"}){
            foreach(var bad in new[]{double.NaN,double.PositiveInfinity,double.NegativeInfinity,1000001.0}){var value=camera.Copy();typeof(WfeSettings).GetProperty(name)!.SetValue(value,bad);check(value.ValidationError!=null,"camera bounds reject non-finite and out-of-range values: "+name);}
        }
        foreach(var value in new[]{new WfeSettings {CameraDistanceMin=9000},new WfeSettings {CameraHeightMin=3000},new WfeSettings {CameraDistanceStep=0},new WfeSettings {CameraHeightStep=-1},new WfeSettings {CameraOverrideKey="Ctrl"},new WfeSettings {CameraDistanceKey="WheelUp"},new WfeSettings {CameraHeightKey=null!},new WfeSettings {CameraOverrideKey="F8",CameraRestoreKey="f8"},new WfeSettings {CameraOverrideKey="NumPad6"},new WfeSettings {CameraOverrideKey="F1",HeroHotkeys=true},new WfeSettings {CameraOverrideKey="F8",UtilityMouseLockKey="F8"},new WfeSettings {CameraOverrideKey="F8",UnitSaveKey="F8"}})check(value.ValidationError!=null,"camera settings reject inverted ranges malformed keys and competing action ownership");
        string cameraImportRoot=Path.Combine(fixture,"camera-import"),cameraImportDir=Path.Combine(cameraImportRoot,"Mods","Profiles");Directory.CreateDirectory(cameraImportDir);
        string cameraIni="[CAMERA]\nCAMERAMODIFIABLE=yes\nDISTANCESTEP=75\nHEIGHTSTEP=25\nPITCHSTEP=5\nYAWSTEP=15\nFARZ=12345\nFOGZ=23456\nDISTANCE_MIN=300\nDISTANCE_MAX=9000\nHEIGHT_MIN=-250\nHEIGHT_MAX=2500\n[HOTKEYS]\nCAMERAOVERRRIDE=Ctrl+F12\nCAMERARESTORE=Alt+F12\nCAMERADISTANCE=Ctrl\nCAMERAHEIGHT=Alt\nCAMERATILT=Shift\nCAMERAROTATION=Space\n";
        string cameraIniPath=Path.Combine(cameraImportDir,"WFEConfig.ini");File.WriteAllText(cameraIniPath,cameraIni);
        var importedCamera=WfeLegacyImport.Read(cameraImportRoot)!;check(importedCamera.ValidationError==null&&JsonSerializer.Serialize(importedCamera)==cameraJson&&File.ReadAllText(cameraIniPath)==cameraIni,"all camera options and modifiers import from the selected legacy INI without altering the original file");
        var cameraClone=camera.Copy();cameraClone.CameraFarZ=40000;check(camera.CameraFarZ==12345&&cameraClone.CameraModifiable,"camera copies preserve switches and independent edits");
        var cameraRestore=WfeLegacyImport.ApplyEnabledStates(camera,new WfeSettings());check(!cameraRestore.CameraModifiable&&cameraRestore.CameraFarZ==12345&&cameraRestore.CameraDistanceKey=="Ctrl","restoring old enablement changes only the camera switch while retaining edited camera values");
        var multipleChat=new WfeSettings {QuickChatSendToAll=false,QuickChatBindings=[new(){Key="NumPad6",Message="first"},new(){Key="Ctrl+F10",Message="盟友提醒"},new(){Key="XButton2",Message="third"},new(){Key="Alt+WheelUp",Message="fourth"}]};
        var multipleJson=JsonSerializer.Serialize(multipleChat);var multipleRoundtrip=JsonSerializer.Deserialize<WfeSettings>(multipleJson)!;
        check(multipleRoundtrip.ValidationError==null&&!multipleRoundtrip.QuickChatSendToAll&&multipleRoundtrip.QuickChatBindings.Select(r=>r.Key).SequenceEqual(multipleChat.QuickChatBindings.Select(r=>r.Key))&&multipleRoundtrip.QuickChatBindings[1].Message=="盟友提醒","multiple quick-chat rows and ally-only channel survive JSON round-trip");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-quick-chat-parity.json"),multipleJson);
        var clonedChat=multipleChat.Copy();clonedChat.QuickChatBindings[1].Message="changed";clonedChat.QuickChatBindings.RemoveAt(2);
        check(multipleChat.QuickChatBindings.Count==4&&multipleChat.QuickChatBindings[1].Message=="盟友提醒","editable quick-chat copies own independent rows and collection state");
        foreach(string json in new[]{"{\"QuickChatKey\":\"F10\",\"QuickChatMessage\":\"legacy\"}","{\"QuickChatMessage\":\"legacy\",\"QuickChatKey\":\"F10\"}"}){
            var migrated=JsonSerializer.Deserialize<WfeSettings>(json)!;check(migrated.ValidationError==null&&migrated.QuickChatBindings.Count==1&&migrated.QuickChatBindings[0].Key=="F10"&&migrated.QuickChatBindings[0].Message=="legacy"&&migrated.QuickChatSendToAll,"legacy single-message JSON migrates without changing the all-player default");
        }
        foreach(string json in new[]{"{\"QuickChatBindings\":[{\"Key\":\"F11\",\"Message\":\"canonical\"}],\"QuickChatKey\":\"F10\",\"QuickChatMessage\":\"legacy\"}","{\"QuickChatKey\":\"F10\",\"QuickChatMessage\":\"legacy\",\"QuickChatBindings\":[{\"Key\":\"F11\",\"Message\":\"canonical\"}]}"}){
            var migrated=JsonSerializer.Deserialize<WfeSettings>(json)!;check(migrated.QuickChatKey=="F11"&&migrated.QuickChatMessage=="canonical","canonical quick-chat rows take precedence regardless of JSON property order");
        }
        foreach(string json in new[]{"{\"QuickChatBindings\":null}","{\"QuickChatBindings\":[null]}","{\"QuickChatBindings\":[{\"Key\":null,\"Message\":\"bad\"}]}","{\"QuickChatBindings\":[{\"Key\":\"F10\",\"Message\":null}]}"}){
            var rejected=JsonSerializer.Deserialize<WfeSettings>(json)!;check(rejected.ValidationError!=null,"null quick-chat collections rows and fields cannot be saved");
        }
        foreach(var row in new[]{new WfeChatBinding{Key="Enter",Message="bad"},new(){Key="Ctrl+Ctrl+F10",Message="bad"},new(){Key="F10",Message="bad\ntext"},new(){Key="F10",Message=new string('x',121)},new(){Key="F10",Message=""},new(){Key="",Message="incomplete"}}){var rejected=multipleChat.Copy();rejected.QuickChatBindings.Add(row);check(rejected.ValidationError!=null,"incomplete unsafe and oversized quick-chat rows are rejected");}
        var duplicateChat=multipleChat.Copy();duplicateChat.QuickChatBindings.Add(new(){Key="ctrl+f10",Message="duplicate"});check(duplicateChat.ValidationError!=null,"quick-chat duplicate keys are compared after modifier normalization");
        var emptyChat=JsonSerializer.Deserialize<WfeSettings>("{\"QuickChatBindings\":[],\"QuickChat\":true}")!;check(emptyChat.ValidationError==null&&emptyChat.QuickChatBindings.Count==0&&emptyChat.QuickChatKey=="","deleting all quick-chat rows preserves an empty list without recreating the old default");
        var chatConflict=multipleChat.Copy();chatConflict.CommandBindings[0].Key="Ctrl+F10";check(chatConflict.ValidationError!=null,"quick-chat conflicts with command bindings are rejected before saving");chatConflict.QuickChat=false;check(chatConflict.ValidationError==null,"disabled quick-chat rows do not reserve command keys");
        chatConflict=multipleChat.Copy();chatConflict.UtilityMouseLockKey="XButton2";check(chatConflict.ValidationError!=null,"additional quick-chat rows participate in utility-key ownership validation");
        chatConflict=multipleChat.Copy();chatConflict.UnitSaveKey="XButton2";check(chatConflict.ValidationError!=null,"additional quick-chat rows cannot shadow unit-selection keys");
        var excessiveChat=multipleChat.Copy();excessiveChat.QuickChatBindings=new(Enumerable.Range(0,257).Select(_=>new WfeChatBinding()));check(excessiveChat.ValidationError!=null,"quick-chat row allocation is bounded before saving");
        foreach(string json in new[]{"{\"QuickChatKey\":null,\"QuickChatBindings\":[]}","{\"QuickChatMessage\":null,\"QuickChatBindings\":[]}"}){bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>(json);}catch(JsonException){rejected=true;}check(rejected,"null legacy quick-chat aliases are rejected consistently with native parsing");}
        check(JsonSerializer.Deserialize<WfeSettings>("{\"QuickChatBindings\":[{}]}")!.ValidationError==null,"an empty quick-chat row remains a disabled editable row");
        var fullChat=new WfeSettings {QuickChatBindings=[]};
        for(int mask=0;mask<8;++mask)for(int index=0;index<32;++index){string key=(mask%2!=0?"Ctrl+":"")+((mask&2)!=0?"Alt+":"")+((mask&4)!=0?"Shift+":"")+(index<26?((char)('A'+index)).ToString():(index-26).ToString());fullChat.QuickChatBindings.Add(new(){Key=key,Message="row"+fullChat.QuickChatBindings.Count});}
        check(fullChat.ValidationError==null&&fullChat.QuickChatBindings.Count==256,"all 256 unique quick-chat rows validate at the supported boundary");File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-quick-chat-boundary.json"),JsonSerializer.Serialize(fullChat));
        var utilityNames=new[] {"UtilityMouseLockKey","UtilityPauseKey","UtilityClearMessagesKey","UtilityClearChatKey","UtilityToggleMultiboardKey","UtilityShowHideMultiboardKey","UtilityWindowModeKey","UtilityWideScreenKey","UtilityInterfaceKey"};
        var utilityKeys=new[] {"Ctrl+F8","Alt+F9","Shift+F10","XButton1","Ctrl+MButton","Shift+WheelUp","Alt+F12","Ctrl+Alt+F12","Shift+F12"};
        var utilityIniNames=new[] {"UTILMOUSELOCK","UTILPAUSE","UTILCLEARMESSAGES","UTILCLEARCHAT","UTILTOGGLEMULTIBOARD","UTILSHOWHIDEMULTIBOARD","UTILWINDOWMODE","UTILWIDESCREEN","UTILUI"};
        check(utilityNames.All(name=>(string)typeof(WfeSettings).GetProperty(name)!.GetValue(defaults.Wfe)! == ""),"nine utility keys default to blank without changing existing feature switches");
        var utility=new WfeSettings();
        foreach(var invalid in new[] {
            new WfeSettings{UtilityInterfaceKey="F8",CameraOverrideKey="F8"},
            new WfeSettings{UtilityInterfaceKey="F8",UnitSaveKey="F8"},
            new WfeSettings{UtilityInterfaceKey="F8",UtilityWindowModeKey="F8"},
            new WfeSettings{UtilityInterfaceKey="F8",UtilityWideScreenKey="F8"},
            new WfeSettings{UtilityInterfaceKey="F1",HeroHotkeys=true},
            new WfeSettings{UtilityInterfaceKey="NumPad6"},
            new WfeSettings{UtilityInterfaceKey="F8",SelfCastKey="F8"},
            new WfeSettings{UtilityInterfaceKey="Ctrl+Ctrl+F8"},
            new WfeSettings{UtilityInterfaceKey=null!}
        })check(invalid.ValidationError!=null,"interface utility cannot shadow another enabled operation or accept malformed keys");
        var interfaceCommandConflict=new WfeSettings{UtilityInterfaceKey="F8"};interfaceCommandConflict.CommandBindings[0].Key="F8";
        check(interfaceCommandConflict.ValidationError!=null,"interface utility cannot shadow a configured command binding");
        check(new WfeSettings{UtilityInterfaceKey="NumPad6",QuickChat=false}.ValidationError==null,
            "disabled quick chat leaves an interface utility shortcut available");
        foreach(var invalid in new[] {
            new WfeSettings{UtilityWideScreenKey="F8",CameraOverrideKey="F8"},
            new WfeSettings{UtilityWideScreenKey="F8",UnitSaveKey="F8"},
            new WfeSettings{UtilityWideScreenKey="F8",UtilityWindowModeKey="F8"},
            new WfeSettings{UtilityWideScreenKey="F1",HeroHotkeys=true},
            new WfeSettings{UtilityWideScreenKey="NumPad6"},
            new WfeSettings{UtilityWideScreenKey="F8",SelfCastKey="F8"}
        })check(invalid.ValidationError!=null,"widescreen utility cannot shadow another enabled operation");
        check(new WfeSettings{UtilityWideScreenKey="NumPad6",QuickChat=false}.ValidationError==null,
            "disabled quick chat leaves a widescreen utility shortcut available");
        foreach(var invalid in new[]{
            new WfeSettings{UtilityWindowModeKey="F8",CameraOverrideKey="F8"},
            new WfeSettings{UtilityWindowModeKey="F8",UnitSaveKey="F8"},
            new WfeSettings{UtilityWindowModeKey="F8",UtilityMouseLockKey="F8"},
            new WfeSettings{UtilityWindowModeKey="F1",HeroHotkeys=true},
            new WfeSettings{UtilityWindowModeKey="NumPad6"},
            new WfeSettings{UtilityWindowModeKey="F8",SelfCastKey="F8"}
        })check(invalid.ValidationError!=null,"window utility cannot shadow another enabled operation");
        check(new WfeSettings{UtilityWindowModeKey="NumPad6",QuickChat=false}.ValidationError==null,
            "disabled quick chat releases its key for window mode switching without enabling any feature");
        for(int i=0;i<utilityNames.Length;++i)typeof(WfeSettings).GetProperty(utilityNames[i])!.SetValue(utility,utilityKeys[i]);
        var utilityJson=JsonSerializer.Serialize(utility);var utilityRoundtrip=JsonSerializer.Deserialize<WfeSettings>(utilityJson)!;
        check(utility.ValidationError==null&&utilityRoundtrip.ValidationError==null&&utilityNames.All(name=>Equals(typeof(WfeSettings).GetProperty(name)!.GetValue(utility),typeof(WfeSettings).GetProperty(name)!.GetValue(utilityRoundtrip))),"nine utility bindings preserve keyboard mouse wheel and modifiers through JSON");
        check(JsonSerializer.Serialize(utility.Copy())==utilityJson,"utility bindings survive the editable settings copy");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-utility-parity.json"),utilityJson);
        foreach(var name in utilityNames){foreach(string? bad in new string?[]{null,"Q\n[HOTKEYS]","Enter","Ctrl+Ctrl+Q",new string('Q',41)}){
            var value=utility.Copy();typeof(WfeSettings).GetProperty(name)!.SetValue(value,bad);check(value.ValidationError!=null,"utility fields reject null invalid names and profile injection: "+name);
        }}
        var utilityDuplicate=utility.Copy();utilityDuplicate.UtilityPauseKey="ctrl+f8";check(utilityDuplicate.ValidationError!=null,"utility duplicate detection is case insensitive");
        var utilityCollision=utility.Copy();utilityCollision.CommandBindings[0].Key="Ctrl+F8";check(utilityCollision.ValidationError!=null,"utility keys cannot silently shadow command bindings");
        utilityCollision=utility.Copy();utilityCollision.UnitSaveKey="Ctrl+F8";check(utilityCollision.ValidationError!=null,"utility keys cannot silently shadow unit bindings");
        utilityCollision=utility.Copy();utilityCollision.HeroHotkeys=true;utilityCollision.HeroBindings[0].Key="Ctrl+F8";check(utilityCollision.ValidationError!=null,"enabled hero keys cannot conflict with utility bindings");
        utilityCollision=utility.Copy();utilityCollision.HeroBindings[0].Key="Ctrl+F8";check(utilityCollision.ValidationError==null,"disabled hero bindings do not unnecessarily reserve utility keys");
        utilityCollision=utility.Copy();utilityCollision.UtilityMouseLockKey="NumPad6";utilityCollision.QuickChat=true;check(utilityCollision.ValidationError!=null,"enabled quick chat cannot conflict with utility bindings");
        utilityCollision.QuickChat=false;check(utilityCollision.ValidationError==null,"disabled quick chat does not reserve a utility key");
        var refresh = new WfeSettings { GraphicsRefreshRate=144,GraphicsFpsLimit=0,VSync=false,FrameBufferUnlocked=false,FpsDisplay=false,FpsInLobby=false,AdvancedFps=false,GraphicsAutoUpdate=false };
        check(JsonSerializer.Deserialize<WfeSettings>(JsonSerializer.Serialize(refresh))!.GraphicsRefreshRate==144,"manual graphics refresh rate survives JSON round-trip");
        check(new WfeSettings { GraphicsRefreshRate=-1 }.ValidationError!=null&&new WfeSettings { GraphicsRefreshRate=1001 }.ValidationError!=null,"manual graphics refresh rejects out-of-range values before saving");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-graphics-parity.json"),JsonSerializer.Serialize(refresh));
        File.WriteAllBytes(Path.Combine(AppContext.BaseDirectory,"wfe-graphics-request.bin"),WfeGraphicsRefresh.Encode(refresh));
        var buffOptions=new WfeSettings { BuffIndicator=false,BuffFade=false,BuffUpgradedBar=true,BuffTextSize=2.5,BuffRefreshMs=5,BuffDuration=false,AuraDuration=true,CooldownOverrideIndicator=true };
        var buffRoundtrip=JsonSerializer.Deserialize<WfeSettings>(JsonSerializer.Serialize(buffOptions))!;
        check(buffRoundtrip.ValidationError==null&&!buffRoundtrip.BuffIndicator&&!buffRoundtrip.BuffFade&&buffRoundtrip.BuffUpgradedBar&&buffRoundtrip.BuffTextSize==2.5&&buffRoundtrip.BuffRefreshMs==5,
            "all original buff display controls persist with independent switches and the 5ms minimum");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-buff-parity.json"),JsonSerializer.Serialize(buffOptions));
        check(buffRoundtrip.CooldownOverrideIndicator&&!new WfeSettings().CooldownOverrideIndicator,
            "cooldown art override persists independently and stays off in existing profiles");
        foreach(var invalid in new[] { new WfeSettings { BuffTextSize=.49 },new WfeSettings { BuffTextSize=4.01 },
            new WfeSettings { BuffTextSize=double.NaN },new WfeSettings { BuffTextSize=double.PositiveInfinity },new WfeSettings { BuffRefreshMs=4 } })
            check(invalid.ValidationError!=null,"buff display settings reject invalid size and intervals before saving");
        check(new WfeSettings().BuffIndicator&&new WfeSettings().BuffFade&&!new WfeSettings().BuffUpgradedBar&&new WfeSettings().BuffTextSize==1.3,
            "new buff controls preserve the selected original profile's on and off states");
        var edited = new WfeSettings { MouseLock = true, CooldownMinutes = true, CooldownRefreshMs = 250, ManaBarColor = "FF55AAFF",
            DamageDurationSeconds = 3.5, DamageNumbers = true, AuraDuration = true, FastMenu = false };
        var missingMenu = JsonSerializer.SerializeToNode(defaults)!.AsObject();
        missingMenu["Wfe"]!.AsObject().Remove("FastMenu");
        check(JsonSerializer.Deserialize<AppConfig>(missingMenu.ToJsonString())!.Wfe.FastMenu,
            "existing stored WFE objects without FastMenu recover menu acceleration");
        var copy = edited.Copy(); copy.ManaBarColor = "FFFFFFFF"; copy.CooldownRefreshMs = 500;
        check(edited.ManaBarColor == "FF55AAFF" && edited.CooldownRefreshMs == 250, "WFE settings snapshots do not share editable state");
        foreach (var settings in new[] {
            new WfeSettings { CooldownRefreshMs = 0 }, new WfeSettings { BuffRefreshMs = 1001 },
            new WfeSettings { RightClickDelayMs = 0 }, new WfeSettings { CooldownTextSize = double.NaN },
            new WfeSettings { DamageTextSize = 31 }, new WfeSettings { DamageDurationSeconds = double.PositiveInfinity },
            new WfeSettings { PhysicalDamageColor = "FFFFFFFF\n[LAUNCHER]" }, new WfeSettings { ManaBarColor = null! }
        }) check(settings.ValidationError != null, "invalid WFE numbers and injected colors are rejected before save");
        RunAdvancedAndLegacy(fixture, check, defaults, edited, buffOptions, multipleChat, utilityIniNames, utilityNames, utilityKeys, utility, refresh, old);
    }
}
