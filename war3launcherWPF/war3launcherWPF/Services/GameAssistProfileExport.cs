using System.IO;
using war3launcherWPF.Config;

namespace war3launcherWPF.Services;

// Optional extra output, following original FUNCTIONS.LEGACYCONFIG. The active
// JSON and saved profile catalogue remain separate from this INI snapshot.
internal static class WfeProfileExport
{
    internal static Plan? Prepare(string gameDirectory,WfeSettings settings,string? selectedProfileId=null)
    {
        if(!settings.LegacyConfig)return null;
        if(!Path.IsPathFullyQualified(gameDirectory))throw new ArgumentException("遊戲資料夾必須是完整路徑。",nameof(gameDirectory));
        string root=Path.TrimEndingDirectorySeparator(Path.GetFullPath(gameDirectory));
        if(!Directory.Exists(root))throw new DirectoryNotFoundException("遊戲資料夾不存在。");
        var store=new WfeProfileStore(root);string? selected=selectedProfileId??store.SelectedId();
        if(selected=="")selected=null;
        if(selected!=null)store.Load(selected); // Reject a corrupt selected profile rather than choosing another.
        return new Plan(root,selected==null?"WFEConfig.ini":selected+".ini",WfeLegacyImport.CreateProfile(settings));
    }
    internal sealed class Plan
    {
        private readonly string _root,_directory;
        private readonly byte[] _content;
        private readonly byte[]? _original;
        private bool _written,_createdDirectory;
        internal string PathName {get;}
        internal string? BackupPath {get;private set;}
        internal Plan(string root,string filename,byte[] content)
        {
            _root=root;_directory=Path.Combine(root,"Profiles");PathName=Path.Combine(_directory,filename);_content=content;
            if(!string.Equals(Path.GetDirectoryName(PathName),_directory,StringComparison.OrdinalIgnoreCase))throw new InvalidDataException("設定檔路徑無效。");
            CheckPaths();_original=ReadCurrent();
        }
        private void CheckPaths()
        {
            MapArchiveEditor.RejectExportLinks(_directory);
            MapArchiveEditor.RejectExportLinks(PathName);
            if(File.Exists(_directory))throw new IOException("Profiles 資料夾被同名檔案占用。");
            if(Directory.Exists(PathName))throw new IOException("設定檔路徑被同名資料夾占用。");
        }
        private byte[]? ReadCurrent()
        {
            if(!File.Exists(PathName))return null;
            using var stream=new FileStream(PathName,FileMode.Open,FileAccess.Read,FileShare.Read);
            if(stream.Length>WfeLegacyImport.MaximumProfileBytes)throw new IOException("現有遊戲輔助設定檔過大，已保留原檔。");
            byte[] bytes=new byte[checked((int)stream.Length)];stream.ReadExactly(bytes);return bytes;
        }
        private static bool Same(byte[]? left,byte[]? right)=>left==null?right==null:right!=null&&left.SequenceEqual(right);
        internal void Apply()
        {
            if(_written)throw new InvalidOperationException("設定檔已輸出。");
            CheckPaths();if(!Same(ReadCurrent(),_original))throw new IOException("匯出設定檔已由其他操作修改，未覆蓋其內容。");
            if(Same(_original,_content))return;
            if(!Directory.Exists(_directory)){Directory.CreateDirectory(_directory);_createdDirectory=true;}
            CheckPaths();
            if(_original!=null){
                string backupRoot=Path.Combine(_root,"Backups");
                MapArchiveEditor.RejectExportLinks(backupRoot);
                string backup=Path.Combine(backupRoot,"WFEExport-"+Guid.NewGuid().ToString("N"));
                MapArchiveEditor.RejectExportLinks(backup);
                Directory.CreateDirectory(backup);
                BackupPath=Path.Combine(backup,Path.GetFileName(PathName));
                MapArchiveEditor.RejectExportLinks(BackupPath);
                File.WriteAllBytes(BackupPath,_original);
            }
            string temporary=Path.Combine(_directory,"."+Guid.NewGuid().ToString("N")+".tmp");
            MapArchiveEditor.RejectExportLinks(temporary);
            try{
                using(var stream=new FileStream(temporary,FileMode.CreateNew,FileAccess.Write,FileShare.None)){stream.Write(_content);stream.Flush(true);}
                CheckPaths();if(!Same(ReadCurrent(),_original))throw new IOException("匯出設定檔已由其他操作修改，未覆蓋其內容。");
                if(_original==null)File.Move(temporary,PathName);else File.Replace(temporary,PathName,null);
                _written=true;
            }finally{if(File.Exists(temporary))File.Delete(temporary);}
        }
        internal void Rollback()
        {
            if(_written){
                CheckPaths();if(!Same(ReadCurrent(),_content))throw new IOException("匯出設定檔已由其他操作修改，已保留其內容。原檔備份："+(BackupPath??"原本沒有此檔案"));
                if(_original==null)File.Delete(PathName);else IniSettingsFile.Replace(PathName,_original);
                _written=false;
            }
            if(_createdDirectory&&Directory.Exists(_directory)){
                CheckPaths();if(!Directory.EnumerateFileSystemEntries(_directory).Any())Directory.Delete(_directory);
                _createdDirectory=false;
            }
        }
    }
}
