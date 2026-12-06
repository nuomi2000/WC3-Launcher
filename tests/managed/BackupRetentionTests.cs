using System.IO;
using war3launcherWPF.Utils;
internal static class BackupRetentionTests
{
    public static void Run(string fixture,Action<bool,string> check)
    {
        string dir=Path.Combine(fixture,"mixed-backups");Directory.CreateDirectory(dir);
        for(int i=1;i<=12;i++)
        {
            File.WriteAllText(Path.Combine(dir,$"config.backup.202610{i:00}_120000_0000000.test.json"),"{}");
            File.WriteAllText(Path.Combine(dir,$"config.json.backup.202010{i:00}_120000"),"{}");
        }
        File.WriteAllText(Path.Combine(dir,"config.corrupt.keep.json"),"keep");
        File.WriteAllText(Path.Combine(dir,"config.json.backup.unknown"),"keep");
        BackupManager.CleanupOldBackups(dir);
        check(Directory.GetFiles(dir,"config.backup.*.json").Length==10&&Directory.GetFiles(dir,"config.json.backup.2020*").Length==0,
            "new and legacy backups share one retention limit of ten");
        check(File.Exists(Path.Combine(dir,"config.corrupt.keep.json"))&&File.Exists(Path.Combine(dir,"config.json.backup.unknown")),
            "retention preserves corrupt copies and unparseable backup names");
        string legacy=Path.Combine(fixture,"legacy-backups");Directory.CreateDirectory(legacy);
        string old=Path.Combine(legacy,"config.json.backup.20200101_000000"),recent=Path.Combine(legacy,"config.json.backup.20260101_000000");
        File.WriteAllText(old,"{}");File.WriteAllText(recent,"{}");
        File.SetLastWriteTimeUtc(old,DateTime.UtcNow);File.SetLastWriteTimeUtc(recent,new DateTime(2000,1,1));
        BackupManager.CleanupOldBackups(legacy,1);
        check(File.Exists(recent)&&!File.Exists(old),"legacy retention orders by filename dates despite reversed filesystem times");
    }
}
