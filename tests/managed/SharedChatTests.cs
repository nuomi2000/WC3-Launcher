using System.IO;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
internal static class SharedChatTests
{
    internal static void Run(string fixture,Action<bool,string> check){
        string root=Path.Combine(fixture,"shared-chat");Directory.CreateDirectory(root);
        var old=new ChatState();old.Hotkeys[2].Text="line one\nline two";ChatSettings.Save(Path.Combine(root,ChatSettings.FileName),old);
        var before=File.ReadAllBytes(Path.Combine(root,ChatSettings.FileName));var config=ConfigValidator.GetDefaultConfig();config.ShowUnitInfo=true;
        check(SharedChatMigration.Apply(config,root),"shared chat imports the existing launcher and native lists once");
        var shared=config.SharedChat!;var moved=shared.Bindings.Single(b=>b.Backend==0&&b.Text.Contains('\n'));
        check(moved.Enabled&&moved.OriginalKey=="Alt+E"&&moved.Key!="Alt+E"&&shared.Bindings.Single(b=>b.Backend==2).Key=="Alt+E","Alt E migration retains the enabled multiline action and unit template on separate keys");
        check(before.SequenceEqual(File.ReadAllBytes(Path.Combine(root,ChatSettings.FileName)))&&!config.Cheat,"shared chat retains original file bytes and cannot enable game assistance");
        var native=shared.Bindings.Single(b=>b.Backend==1);native.Key="Ctrl+XButton1";native.Text="中文提醒";shared.NativeSendToAll=false;
        shared.Validate();var projected=shared.ProjectWfe(config.Wfe);
        check(projected.QuickChatBindings.Single().Key=="Ctrl+XButton1"&&!projected.QuickChatSendToAll&&config.Wfe.QuickChatKey=="NumPad6"&&config.Wfe.QuickChatSendToAll,"shared native rows preserve mouse chords and channel while retaining old WFE preferences");
        native.Enabled=false;check(shared.ProjectWfe(config.Wfe).QuickChatBindings.Count==0,"disabling the last native message does not recreate a legacy default");
        native.Enabled=true;var copy=shared.Copy();copy.Bindings[0].Text="changed";
        check(shared.Bindings[0].Text!="changed"&&!SharedChatMigration.Apply(config,root),"shared chat snapshots and subsequent loads preserve authoritative edited rows");
        var windows=shared.Bindings.Single(b=>b.Backend==0&&b.Name=="回城");windows.Key="F11";config.FullScreenSwitcher=true;config.Fullscreen.Shortcut="F11";
        check(SharedHotkeyOwnership.Conflict(config)!=null&&SharedHotkeyOwnership.WindowsConflict(config,shared.Bindings.Where(b=>b.Backend==0))!=null,"Windows and game-native hotkey validation use the same normalized combinations");
        config.FullScreenSwitcher=false;config.Cheat=false;native.Key="F11";
        check(SharedHotkeyOwnership.Conflict(config)==null,"inactive WFE messages cannot reserve another enabled feature's shortcut");
        check(SharedHotkeyOwnership.WindowsConflict(config,[new(){Key="F11",Enabled=true}],true)!=null,"text repair and show-page shortcuts reserve the same active Windows chat combinations");
        var same=new SharedChatSettings{Bindings=[new(){Backend=0,Key="Ctrl+F1",Text="one",Name="same",Enabled=true},new(){Backend=0,Key="Ctrl+F1",Text="two",Name="same",Enabled=true}]};
        var sameConfig=ConfigValidator.GetDefaultConfig();sameConfig.SharedChat=same;
        check(SharedHotkeyOwnership.Conflict(sameConfig)!=null,"identically named chat rows cannot hide a duplicate normalized shortcut");
        var noChat=ConfigValidator.GetDefaultConfig();noChat.Cheat=true;noChat.MapHack=true;noChat.Wfe.HeroHotkeys=true;
        check(!ConfigValidator.ValidateConfig(noChat).IsValid,"cross-module keyboard checks also protect configurations that have never opened the chat page");
        var split=ConfigValidator.GetDefaultConfig();split.Cheat=true;split.MapHack=true;split.Inv=false;split.FullScreenSwitcher=false;
        split.Wfe.UtilityClearMessagesKey="Shift+F5";
        check(ConfigValidator.ValidateConfig(split).IsValid&&SharedHotkeyOwnership.Conflict(split)==null,"plain map F5 and Shift F5 remain distinct valid shortcuts after native modifier matching is corrected");
        split.Wfe.UtilityClearMessagesKey="F5";
        check(!ConfigValidator.ValidateConfig(split).IsValid,"the same unmodified map and assistance key is still rejected without rewriting the user's bindings");
        var reset=ConfigValidator.GetDefaultConfig();SharedChatMigration.Apply(reset,root,null,false);
        check(!reset.SharedChat!.Bindings.Any(b=>b.Backend==0)&&reset.SharedChat.Bindings.Any(b=>b.Backend==2),"explicit reset cannot reimport the retained old Windows chat file");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"shared-chat-config.json"),JsonSerializer.Serialize(config));
        SharedSettingsBoundaryTests.Run(fixture, check);
    }
}
