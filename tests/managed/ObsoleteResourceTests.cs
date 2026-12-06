using System.IO;
using war3apienvWPF;

internal static class ObsoleteResourceTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string[] retired = ["API設定.exe", "appsettings.json", "FontOptimization.dll", "Mods/FontOptimization.dll",
            "Extensions/FontOptimization.dll", "Fonts/zhcn/source.ttf", "version.dll", "dz_w3_plugin.dll",
            "kar.mix", "loadingscreenbl.blp", "loadingscreenbr.blp", "loadingscreentl.blp", "loadingscreentr.blp",
            "UI/Cursor/NightElfCursor.blp", "UI/Cursor/OrcCursor.blp", "UI/Cursor/UndeadCursor.blp",
            "UI/Glues/MainMenu/WarCraftIIILogo_exp/War3xLogo.blp",
            "UI/console/Human/HumanUITile-InventoryCover.tga", "UI/console/Human/HumanUITile-TimeIndicatorFrame.tga",
            "UI/console/Human/HumanUITile01.tga", "UI/console/Human/HumanUITile02.tga",
            "UI/console/Human/HumanUITile03.tga", "UI/console/Human/HumanUITile04.tga",
            "UI/Glues/Loading/Load-Generic/Generic-Loading-BotLeft.blp", "UI/Glues/Loading/Load-Generic/Generic-Loading-BotRight.blp",
            "UI/Glues/Loading/Load-Generic/Generic-Loading-TopLeft.blp", "UI/Glues/Loading/Load-Generic/Generic-Loading-TopRight.blp",
            "UI/Glues/Loading/Multiplayer/Loading-NightElf-TopRight.blp", "UI/Glues/Loading/Multiplayer/Loading-NightElf-BotRight.blp",
            "UI/Glues/Loading/Multiplayer/Loading-Orc-TopRight.blp", "UI/Glues/Loading/Multiplayer/Loading-Orc-BotRight.blp",
            "UI/Glues/Loading/Multiplayer/Loading-Random-TopRight.blp", "UI/Glues/Loading/Multiplayer/Loading-Random-BotRight.blp",
            "UI/Glues/Loading/Multiplayer/Loading-Undead-TopRight.blp", "UI/Glues/Loading/Multiplayer/Loading-Undead-BotRight.blp",
            "UI/Glues/ScoreScreen/ScoreScreen-NightElfVictoryExpansion/scorescreen-nightelfvictoryexpansion.blp",
            "UI/Glues/ScoreScreen/ScoreScreen-OrcVictoryExpansion/scorescreen-orcvictoryexpansion.blp",
            "UI/Glues/ScoreScreen/ScoreScreen-UndeadVictoryExpansion/scorescreen-undeadvictoryexpansion.blp",
            "UI/Glues/BattleNet/battlenetchatglue/expansion/CenterPanel-Expansion.mdx",
            "UI/Glues/BattleNet/BattlenetLoginGlue/BattlenetLoginGlue.mdx"];
        check(ObsoleteResourceMigration.Entries.SequenceEqual(retired), "installer embeds the complete shared retired resource list");
        foreach (bool userFontData in new[] { false, true })
        {
            string game = Path.Combine(fixture, "retired-upgrade-" + userFontData);
            Write(game, "War3.exe", "game");
            foreach (string entry in retired) Write(game, entry, "old " + entry);
            Write(game, "Fonts/Unicode/source.ttf", "unicode");
            Write(game, "Fonts/zhtw/source.ttf", "wenquanyi");
            Write(game, "Fonts/Custom/玩家.otf", "custom");
            Write(game, "config.json", "player settings");
            Write(game, "Extensions/other.dll", "plugin");
            if (userFontData) Write(game, "Fonts/zhcn/extra.txt", "user file");
            string backup = ObsoleteResourceMigration.Backup(game)!;
            check(retired.All(entry => !File.Exists(Path.Combine(game, entry)) &&
                File.ReadAllText(Path.Combine(backup, entry)) == "old " + entry),
                "upgrade clears retired executable, unused JSON, obsolete DLLs, old DzAPI proxy and removed font with recoverable contents");
            check(File.ReadAllText(Path.Combine(game, "Fonts/Unicode/source.ttf")) == "unicode" &&
                File.ReadAllText(Path.Combine(game, "Fonts/zhtw/source.ttf")) == "wenquanyi" &&
                File.ReadAllText(Path.Combine(game, "Fonts/Custom/玩家.otf")) == "custom" &&
                File.ReadAllText(Path.Combine(game, "config.json")) == "player settings" &&
                File.ReadAllText(Path.Combine(game, "Extensions/other.dll")) == "plugin",
                "upgrade preserves both active fonts, custom fonts, real player settings and unrelated plugins");
            check(Directory.Exists(Path.Combine(game, "Fonts/zhcn")) == userFontData &&
                (!userFontData || File.ReadAllText(Path.Combine(game, "Fonts/zhcn/extra.txt")) == "user file"),
                "retired font directory is removed only when empty and retains extra user files");
            check(!Directory.Exists(Path.Combine(game, "UI")),
                "retired UI resources also prune emptied parent directories up to game root");
            check(ObsoleteResourceMigration.Backup(game) == null,
                "retired resource migration is repeatable without extra backups");
        }

        foreach (bool keepExtensions in new[] { false, true })
        {
            string game = Path.Combine(fixture, "retired-removal-" + keepExtensions);
            Write(game, "War3.exe", "game");
            foreach (string entry in retired) Write(game, entry, "retired");
            Write(game, "Fonts/user/map.w3x", "map"); // Keeps Fonts; known old font must still move out.
            Write(game, "Fonts/Custom/玩家.otf", "custom");
            Write(game, "Extensions/other.dll", "plugin");
            string backup = RestorationService.Restore(game, keepExtensions);
            check(retired.All(entry => !File.Exists(Path.Combine(game, entry)) && File.Exists(Path.Combine(backup, entry))),
                "old-version removal clears all retired files even when Fonts or Extensions must be preserved");
            check(File.ReadAllText(Path.Combine(game, "Fonts/user/map.w3x")) == "map" &&
                File.ReadAllText(Path.Combine(game, "Fonts/Custom/玩家.otf")) == "custom" &&
                File.Exists(Path.Combine(game, "Extensions/other.dll")) == keepExtensions,
                "old-version removal keeps font-folder maps, custom fonts and the requested extension policy");
            check(!Directory.Exists(Path.Combine(game, "Fonts/zhcn")), "old-version removal leaves no empty retired font directory");
        }
        // Also cover ordinary Fonts/Mods directories moved as a whole (no backup path collisions).
        string ordinary = Path.Combine(fixture, "retired-normal-removal");
        Write(ordinary, "War3.exe", "game");
        foreach (string entry in retired) Write(ordinary, entry, "old");
        string normalBackup = RestorationService.Restore(ordinary, false);
        check(retired.All(entry => File.Exists(Path.Combine(normalBackup, entry))) && !Directory.Exists(Path.Combine(ordinary, "Fonts")),
            "ordinary restoration moves entire add-on folders without colliding with retired-resource backups");

        string guarded = Path.Combine(fixture, "retired-guarded");
        Write(guarded, "War3.exe", "game"); Write(guarded, "API設定.exe", "old");
        bool escaped = false;
        try { ObsoleteResourceMigration.MoveToBackup(guarded, Path.Combine(fixture, "outside-backup")); }
        catch (IOException) { escaped = true; }
        check(escaped && File.ReadAllText(Path.Combine(guarded, "API設定.exe")) == "old",
            "retired resource cleanup rejects backups outside the game before moving files");
        bool locked = false;
        using (new FileStream(Path.Combine(guarded, "API設定.exe"), FileMode.Open, FileAccess.Read, FileShare.None))
            try { ObsoleteResourceMigration.Backup(guarded); } catch (IOException) { locked = true; }
        check(locked && File.ReadAllText(Path.Combine(guarded, "API設定.exe")) == "old",
            "locked retired files report an error and remain intact for a later retry");
        check(ObsoleteResourceMigration.Backup(guarded) is string retried && File.Exists(Path.Combine(retried, "API設定.exe")),
            "retired resource cleanup succeeds after the locked file is released");
    }

    private static void Write(string game, string relative, string content)
    {
        string file = Path.Combine(game, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllText(file, content);
    }
}
