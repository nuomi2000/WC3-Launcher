# WC3-Launcher

## 建置環境需求

- Windows 10 / 11
- .NET 8 SDK
- Visual Studio 2022（使用 C++ 的桌面開發工作負載與 Windows SDK）
- CMake（供 `MapArchiveNative` 建置）
- Python 3.10+（供形式化不變量驗證）

## 建置與驗證方法

在專案根目錄開啟 PowerShell：

```powershell
# 1. 若環境未安裝 .NET 8 SDK，可安裝至專案 .tools/（不影響系統全域設定）
.\scripts\Install-DotNet.ps1

# 2. 編譯原生模組、OpenDzAPI、Win32 載入器（SodaFat.mix）與 WPF 啟動器／安裝器
.\build.ps1 -Configuration Release -Publish

# 3. 驗證形式化不變量（無外部 Python 相依）
python .\tests\formal\verify_invariants.py --mode post-fix --strict-source

# 4. 執行回歸測試（無本地 plugin/Game.dll 時自動跳過 1.27a 二進位特徵檢查並執行其餘全部原生與託管測試）
.\test.ps1

# 5. 執行 ASan + /EHa 原生強化測試
.\scripts\Test-ASan.ps1
```

## 建置輸出位置

- 啟動器：`artifacts/publish/war3launcherWPF/war3launcherWPF.exe`（可更名為 `魔獸啟動器.exe`）
- 安裝器：`artifacts/publish/war3apienvWPF/war3apienvWPF.exe`（可更名為 `API環境安裝.exe`）
- 原生載入器：`artifacts/native/Release/dllloader.dll`（更名為 `SodaFat.mix`）
