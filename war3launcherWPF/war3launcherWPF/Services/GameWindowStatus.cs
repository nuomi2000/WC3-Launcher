using System.IO;
namespace war3launcherWPF.Services;
internal static class GameWindowStatus
{
    internal const uint Signature=0x53430000;
    internal readonly record struct Snapshot(bool MouseLock,bool DisablePause,bool WfeActive,bool InMap,bool HudHidden);
    internal static Snapshot? Decode(uint? value){if(value is not uint bits||(bits&0xFFFF0000)!=Signature||(bits&0xFFE0)!=0||(bits&8)!=0&&(bits&4)==0||(bits&16)!=0&&(bits&8)==0)return null;return new((bits&1)!=0,(bits&2)!=0,(bits&4)!=0,(bits&8)!=0,(bits&16)!=0);}
    internal static string Describe(Snapshot value)=>$"本場：遊戲輔助{(value.WfeActive?"已啟動":"未啟動")}；"+(value.WfeActive?(value.InMap?$"HUD {(value.HudHidden?"暫時隱藏":"未被快捷鍵隱藏")}" :"尚未進入地圖"):"HUD 狀態不由遊戲輔助控制")+$"。滑鼠鎖定開關：{(value.MouseLock?"開":"關")}；單人背景運行開關：{(value.DisablePause?"開":"關")}。";
    internal static string Read(string basePath,Func<IEnumerable<WfeGraphicsRefresh.Target>>? enumerate=null,Func<WfeGraphicsRefresh.Target,uint?>? query=null)
    {
        string folder=Path.TrimEndingDirectorySeparator(Path.GetFullPath(basePath));var seen=new HashSet<uint>();var results=new List<string>();bool found=false;
        foreach(var target in (enumerate??WfeGraphicsRefresh.Enumerate)()){
            if(target.Window==0||target.ProcessId==0||target.ClassName!="Warcraft III"||string.IsNullOrEmpty(target.ImagePath))continue;
            string image;try{image=Path.GetFullPath(target.ImagePath);}catch(Exception error)when(error is ArgumentException or NotSupportedException or PathTooLongException){continue;}
            string executable=Path.GetFileName(image);
            if(!(executable.Equals("war3.exe",StringComparison.OrdinalIgnoreCase)||executable.Equals("Warcraft III.exe",StringComparison.OrdinalIgnoreCase))||!string.Equals(folder,Path.GetDirectoryName(image),StringComparison.OrdinalIgnoreCase)||!seen.Add(target.ProcessId))continue;
            if(seen.Count>16)break;
            found=true;var status=Decode((query??Query)(target));results.Add(status is Snapshot value?Describe(value):"遊戲未回應本場狀態查詢；不能據此判定功能已關閉。");
        }
        return found?string.Join(Environment.NewLine,results):"找不到此遊戲資料夾中正在執行的遊戲。保存的選項沒有變更。";
    }
    private static uint? Query(WfeGraphicsRefresh.Target target)=>WfeGraphicsRefresh.IsCurrent(target)?NativeGameWindowControls.ReadStatus(target.Window):null;
}
