using Microsoft.Win32;
using war3launcherWPF.Services;

internal static class War3OptionsTests
{
    public static void Run(Action<bool, string> check)
    {
        string root = @"Software\WC3-RegressionTests\War3Options-" + Guid.NewGuid().ToString("N");
        try
        {
            var options = War3GameOptions.Create();
            check(War3GameOptions.Categories.All(c => options.Any(o => o.Category == c)) &&
                options.Select(o => o.SubKey + "\\" + o.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count() == options.Count,
                "game options cover gameplay, video and sound without duplicate registry values");

            War3GameOptions.Load(options, root);
            check(options.All(o => o.Value == o.Default && !o.Changed), "missing registry values load game defaults");

            using (var video = Registry.CurrentUser.CreateSubKey(root + @"\Video"))
            {
                video.SetValue("texquality", 1, RegistryValueKind.DWord);
                video.SetValue("colordepth", 24, RegistryValueKind.DWord);      // not a valid choice
                video.SetValue("reswidth", "1920", RegistryValueKind.String);   // wrong type
            }
            using (var sound = Registry.CurrentUser.CreateSubKey(root + @"\Sound"))
                sound.SetValue("musicvolume", 500, RegistryValueKind.DWord);    // out of range
            War3GameOptions.Load(options, root);
            War3GameOption Get(string name) => options.Single(o => o.Name == name);
            check(Get("texquality").Value == 1, "stored DWORD values load");
            check(Get("colordepth").Value == 32 && Get("reswidth").Value == 1024 && Get("musicvolume").Value == 100,
                "invalid choices and wrong types fall back to defaults; out-of-range values are clamped");

            Get("healthbars").IsOn = true;
            Get("sfxvolume").Value = 40;
            check(options.Count(o => o.Changed) == 2, "only edited options are marked changed");
            int written = War3GameOptions.Save(options, root, checkGameRunning: false);
            using (var gameplay = Registry.CurrentUser.OpenSubKey(root + @"\Gameplay"))
            using (var sound = Registry.CurrentUser.OpenSubKey(root + @"\Sound"))
                check(written == 2 && (int)gameplay!.GetValue("healthbars")! == 1 && (int)sound!.GetValue("sfxvolume")! == 40 &&
                    gameplay.GetValueKind("healthbars") == RegistryValueKind.DWord && gameplay.GetValue("tooltips") == null,
                    "save writes changed options as DWORD and leaves untouched values absent");
            check(options.All(o => !o.Changed), "saved options are no longer marked changed");

            Get("reswidth").Text = "abc";
            check(Get("reswidth").HasError && Get("reswidth").Value == 1024, "invalid number input keeps the last valid value");
            bool rejected = false;
            try { War3GameOptions.Save(options, root, checkGameRunning: false); } catch (InvalidOperationException) { rejected = true; }
            check(rejected, "invalid number input blocks saving");
            Get("reswidth").Text = "1920";
            check(!Get("reswidth").HasError && Get("reswidth").Value == 1920, "valid number input updates the value");

            // Resetting to the same value after invalid input must clear the error and notify HasError/Changed.
            var width = Get("reswidth");
            War3GameOptions.Save(options, root, checkGameRunning: false);
            width.Text = "abc";
            var notified = new HashSet<string>();
            width.PropertyChanged += (_, e) => notified.Add(e.PropertyName!);
            width.Value = 1920;
            check(!width.HasError && !width.Changed && notified.Contains(nameof(War3GameOption.HasError)) && notified.Contains(nameof(War3GameOption.Changed)),
                "setting the current value after invalid input clears the error and notifies HasError and Changed");

            // Saving is blocked while the game runs, and nothing is written.
            var detector = War3GameOptions.RunningGameDetector;
            try
            {
                War3GameOptions.RunningGameDetector = () => "War3";
                Get("tooltips").IsOn = false;
                string? message = null;
                try { War3GameOptions.Save(options, root); } catch (InvalidOperationException ex) { message = ex.Message; }
                using var gameplay = Registry.CurrentUser.OpenSubKey(root + @"\Gameplay");
                check(message != null && message.Contains("War3") && message.Contains("關閉遊戲") && gameplay!.GetValue("tooltips") == null && Get("tooltips").Changed,
                    "save is refused while the game is running and keeps edits pending");
                War3GameOptions.RunningGameDetector = () => null;
                check(War3GameOptions.Save(options, root) == 1, "save proceeds once the game has closed");
            }
            finally { War3GameOptions.RunningGameDetector = detector; }

            Get("refreshrate").Text = "x";
            string? invalidMessage = null;
            try { War3GameOptions.Save(options, root, checkGameRunning: false); } catch (InvalidOperationException ex) { invalidMessage = ex.Message; }
            check(invalidMessage != null && invalidMessage.StartsWith("影像「更新頻率"), "validation errors name the category and option");
        }
        finally { Registry.CurrentUser.DeleteSubKeyTree(root, throwOnMissingSubKey: false); }
    }
}

