using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using war3launcherWPF.Config;

namespace war3launcherWPF.Services;

// Each game's profiles are independent. Remembering a selected profile never
// changes config.json or automatically replaces the user's current settings.
internal sealed class WfeProfileStore
{
    internal sealed record Entry(string Id,string Name,string Revision,WfeSettings Settings);
    internal sealed record Catalogue(IReadOnlyList<Entry> Entries,IReadOnlyList<string> Warnings);
    private sealed class Document
    {
        [JsonRequired] public int Format { get; set; }
        [JsonRequired] public string Name { get; set; } = "";
        [JsonRequired] public WfeSettings Settings { get; set; } = null!;
    }
    private const int MaximumBytes=1024*1024;
    private static readonly JsonSerializerOptions Json=new(){WriteIndented=true};
    internal string DirectoryPath { get; }
    internal WfeProfileStore(string gameDirectory)
    {
        if(!Path.IsPathFullyQualified(gameDirectory))throw new ArgumentException("遊戲資料夾必須是完整路徑。",nameof(gameDirectory));
        var root=Path.TrimEndingDirectorySeparator(Path.GetFullPath(gameDirectory));
        DirectoryPath=Path.GetFullPath(Path.Combine(root,"WFEProfiles"));
        if(!string.Equals(Path.GetDirectoryName(DirectoryPath),root,StringComparison.OrdinalIgnoreCase))throw new ArgumentException("設定檔資料夾超出遊戲目錄。");
    }
    internal Catalogue Scan()
    {
        var entries=new List<Entry>();var warnings=new List<string>();
        if(!CheckDirectory(false))return new(entries,warnings);
        foreach(var file in Directory.EnumerateFiles(DirectoryPath,"*.json",SearchOption.TopDirectoryOnly)){
            var id=Path.GetFileNameWithoutExtension(file);
            if(!Guid.TryParseExact(id,"N",out _))continue;
            try{entries.Add(Load(id));}
            catch(Exception ex) when(ex is IOException or InvalidDataException or UnauthorizedAccessException or JsonException or ArgumentException){warnings.Add($"{Path.GetFileName(file)}：{ex.Message}");}
        }
        return new(entries.OrderBy(e=>e.Name,StringComparer.CurrentCultureIgnoreCase).ThenBy(e=>e.Id,StringComparer.Ordinal).ToArray(),warnings);
    }
    internal Entry Load(string id)
    {
        CheckDirectory(false);var bytes=Read(FilePath(id));
        Document value;
        try{value=JsonSerializer.Deserialize<Document>(bytes.AsSpan(bytes.AsSpan().StartsWith(new byte[]{0xEF,0xBB,0xBF})?3:0),Json)??throw new InvalidDataException("設定檔內容為空。");}
        catch(JsonException ex){throw new InvalidDataException("設定檔 JSON 格式無效。",ex);}
        if(value.Format!=1)throw new InvalidDataException("不支援的設定檔版本。");
        ValidateName(value.Name);ValidateSettings(value.Settings);
        return new(Id(id),value.Name,Convert.ToHexString(SHA256.HashData(bytes)),value.Settings.Copy());
    }
    internal Entry Add(string name,WfeSettings settings)
    {
        name=name?.Trim()??"";ValidateName(name);ValidateSettings(settings);
        using var gate=Lock();
        var catalogue=Scan();
        if(catalogue.Entries.Any(e=>string.Equals(e.Name,name,StringComparison.OrdinalIgnoreCase)))throw new InvalidDataException("已有同名設定檔，請使用其他名稱。");
        var id=Guid.NewGuid().ToString("N");Write(FilePath(id),Serialize(name,settings),false);return Load(id);
    }
    internal Entry Save(Entry expected,WfeSettings settings)
    {
        ArgumentNullException.ThrowIfNull(expected);ValidateSettings(settings);
        using var gate=Lock();var current=Current(expected);
        Write(FilePath(current.Id),Serialize(current.Name,settings),true);return Load(current.Id);
    }
    internal void Delete(Entry expected)
    {
        ArgumentNullException.ThrowIfNull(expected);using var gate=Lock();var current=Current(expected);
        // Selection is UI metadata. Clear it first; failure leaves the profile
        // intact, and deleting a profile never changes the active Wfe object.
        if(SelectedId()==current.Id)Write(MetadataPath("selection.json"),Encoding.UTF8.GetBytes(""),File.Exists(MetadataPath("selection.json")));
        File.Delete(FilePath(current.Id));
    }
    internal Entry Select(Entry expected)
    {
        ArgumentNullException.ThrowIfNull(expected);using var gate=Lock();var current=Current(expected);
        Write(MetadataPath("selection.json"),Encoding.UTF8.GetBytes(current.Id),File.Exists(MetadataPath("selection.json")));
        return current;
    }
    internal string? SelectedId()
    {
        if(!CheckDirectory(false))return null;var path=MetadataPath("selection.json");if(!File.Exists(path))return null;
        var value=Encoding.UTF8.GetString(Read(path)).Trim();
        if(value.Length==0)return null;
        var id=Id(value);return File.Exists(FilePath(id))?id:null;
    }
    private Entry Current(Entry expected)
    {
        var current=Load(expected.Id);
        if(!string.Equals(current.Revision,expected.Revision,StringComparison.Ordinal))throw new IOException("設定檔已由其他視窗或程式變更，請重新整理後再操作。");
        return current;
    }
    private bool CheckDirectory(bool create)
    {
        MapArchiveEditor.RejectExportLinks(DirectoryPath);
        if(!Directory.Exists(DirectoryPath)){
            if(File.Exists(DirectoryPath))throw new IOException("設定檔資料夾被同名檔案占用。");
            if(!create)return false;Directory.CreateDirectory(DirectoryPath);
        }
        MapArchiveEditor.RejectExportLinks(DirectoryPath);
        return true;
    }
    private FileStream Lock()
    {
        CheckDirectory(true);var path=MetadataPath(".write.lock");
        return new FileStream(path,FileMode.OpenOrCreate,FileAccess.ReadWrite,FileShare.None);
    }
    private string FilePath(string id)=>MetadataPath(Id(id)+".json");
    private string MetadataPath(string name)
    {
        var path=Path.Combine(DirectoryPath,name);
        MapArchiveEditor.RejectExportLinks(path);
        return path;
    }
    private static string Id(string id)
    {
        if(!Guid.TryParseExact(id,"N",out var value))throw new InvalidDataException("設定檔識別碼無效。");
        return value.ToString("N");
    }
    private static void ValidateName(string? name)
    {
        if(string.IsNullOrWhiteSpace(name)||name.Length>80||name.Any(char.IsControl))throw new InvalidDataException("設定檔名稱需為 1–80 個字，不能包含控制字元。");
    }
    private static void ValidateSettings(WfeSettings? settings)
    {
        if(settings==null)throw new InvalidDataException("缺少遊戲輔助設定。");
        if(settings.ValidationError is string error)throw new InvalidDataException(error);
    }
    private static byte[] Read(string path)
    {
        using var stream=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read|FileShare.Delete);
        if(stream.Length>MaximumBytes)throw new InvalidDataException("設定檔超過 1 MiB 上限。");
        var data=new byte[checked((int)stream.Length)];stream.ReadExactly(data);return data;
    }
    private static byte[] Serialize(string name,WfeSettings settings)
    {
        var bytes=JsonSerializer.SerializeToUtf8Bytes(new Document{Format=1,Name=name,Settings=settings.Copy()},Json);
        if(bytes.Length>MaximumBytes)throw new InvalidDataException("設定檔超過 1 MiB 上限。");return bytes;
    }
    private void Write(string target,byte[] bytes,bool replace)
    {
        var temporary=Path.Combine(DirectoryPath,"."+Guid.NewGuid().ToString("N")+".tmp");
        try{
            using(var stream=new FileStream(temporary,FileMode.CreateNew,FileAccess.Write,FileShare.None)){stream.Write(bytes);stream.Flush(true);}
            if(replace)File.Replace(temporary,target,null);else File.Move(temporary,target);
        }
        finally{if(File.Exists(temporary))File.Delete(temporary);}
    }
}
