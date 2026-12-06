// Included inside dllmain.cpp.
// Extracted to keep dllmain.cpp focused on loader lifecycle, module orchestration, and DllMain entry.
bool DllLoader::IsDllReady(HMODULE hModule, const std::string& description) {
    if (!hModule) return false;

    // Optional readiness probe. Initialize is called exactly once by SafeLoadLibrary.
    FARPROC readyFunc = GetProcAddress(hModule, "IsReady");
    if (!readyFunc) return true;
    bool isReady = false;
    if (!GuardedCallBool(readyFunc, &isReady)) {
        WriteLog(LoaderLogLevel::ERROR_LEVEL, "Structured exception in IsReady for " + description, "LOADER");
        return false;
    }
    WriteLog(LoaderLogLevel::DEBUG_LEVEL, description + " IsReady: " + (isReady ? "true" : "false"), "LOADER");
    return isReady;
}

bool DllLoader::CheckDependencies(const std::string& modulePath) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(Widen(modulePath).c_str(), GetFileExInfoStandard, &data) ||
        (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        WriteLog(LoaderLogLevel::ERROR_LEVEL, "Module file not found: " + modulePath, "DEPENDENCY");
        return false;
    }
    const unsigned long long size = (static_cast<unsigned long long>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    // A 32-bit module cannot map more than 2 GB of address space.
    constexpr unsigned long long maxSize = 1ULL << 31;
    if (size == 0 || size > maxSize) {
        WriteLog(LoaderLogLevel::WARNING_LEVEL, "Module file size rejected (" + std::to_string(size) + " bytes): " + modulePath, "DEPENDENCY");
        return false;
    }
    return IsFileSignatureValid(modulePath);
}

bool DllLoader::SafeLoadLibrary(const std::string& path, const std::string& description) {
    WriteLog(LoaderLogLevel::INFO_LEVEL, "Attempting to load: " + path + " (" + description + ")", "LOADER");

    if (!IsPathSafe(path)) return false;
    const std::wstring widePath = Widen(path);
    const auto resource = ResourceArchive::Inspect(widePath);
    if (resource.kind != ResourceArchive::Kind::Plugin) {
        wchar_t absolute[MAX_PATH]{};
        const DWORD length = GetFullPathNameW(widePath.c_str(), MAX_PATH, absolute, nullptr);
        if (!length || length >= MAX_PATH) return false;
        for (const auto& mounted : m_resourceArchives)
            if (CompareStringOrdinal(mounted.first.c_str(), -1, absolute, -1, TRUE) == CSTR_EQUAL) return true;
        HANDLE archive = nullptr;
        if (resource.kind == ResourceArchive::Kind::InvalidArchive ||
            !ResourceArchive::Mount(absolute, resource, &archive)) {
            const DWORD error = resource.kind == ResourceArchive::Kind::InvalidArchive ? ERROR_INVALID_DATA : GetLastError();
            WriteLog(LoaderLogLevel::ERROR_LEVEL, "Resource archive rejected or mount failed: " + path +
                ", error: " + std::to_string(error) + "; unsafe DLL fallback suppressed", "RESOURCE_ARCHIVE");
            return false;
        }
        m_resourceArchives.emplace_back(absolute, archive);
        WriteLog(LoaderLogLevel::INFO_LEVEL, "Mounted resource archive without DLL callbacks: " + path +
            ", priority: " + std::to_string(resource.priority) + ", MPQ offset: " + std::to_string(resource.offset), "RESOURCE_ARCHIVE");
        return true;
    }

    if (!CheckDependencies(path)) {
        WriteLog(LoaderLogLevel::ERROR_LEVEL, "Dependency check failed for: " + path, "LOADER");
        return false;
    }

    HMODULE hMod = nullptr;
    if (!GuardedLoadLibrary(widePath.c_str(), &hMod)) {
        WriteLog(LoaderLogLevel::ERROR_LEVEL, "Structured exception while loading: " + path, "LOADER");
        return false;
    }
    if (!hMod) {
        WriteLog(LoaderLogLevel::ERROR_LEVEL, "Failed to load: " + path + ", error: " + std::to_string(GetLastError()), "LOADER");
        return false;
    }
    m_loadedModules.push_back(hMod);
    WriteLog(LoaderLogLevel::INFO_LEVEL, "Successfully loaded: " + path, "LOADER");

    if (FARPROC initFunc = GetProcAddress(hMod, "Initialize")) {
        if (!GuardedCallVoid(initFunc)) {
            WriteLog(LoaderLogLevel::ERROR_LEVEL, "Structured exception in Initialize for " + description, "LOADER");
            return false;
        }
        WriteLog(LoaderLogLevel::INFO_LEVEL, "Initialize called for " + description, "LOADER");
    }

    // Under the loader lock (DllMain) only probe once: sleeping/waiting there can deadlock.
    const int attempts = m_underLoaderLock ? 1 : m_config.maxRetries;
    for (int attempt = 1; attempt <= attempts; ++attempt) {
        if (IsDllReady(hMod, description)) {
            WriteLog(LoaderLogLevel::INFO_LEVEL, description + " is ready after " + std::to_string(attempt) + " attempt(s)", "LOADER");
            return true;
        }
        if (attempt < attempts) Sleep(m_config.retryDelayMs);
    }
    WriteLog(LoaderLogLevel::WARNING_LEVEL, description + " did not report ready after " + std::to_string(attempts) + " attempt(s)", "LOADER");
    return true; // The module is loaded even if its readiness probe is still false.
}

void DllLoader::UnloadAllModules() {
    // Modules are intentionally never freed: FreeLibrary during DLL_PROCESS_DETACH can deadlock,
    // and the game process owns them until it exits.
    WriteLog(LoaderLogLevel::INFO_LEVEL, "Releasing " + std::to_string(m_loadedModules.size()) + " module handle(s) to the process", "LOADER");
    m_loadedModules.clear();
    // Do not call Storm from process detach/loader lock. No close callbacks are
    // registered, so archives remain readable across every worker thread exit.
    m_resourceArchives.clear();
}

bool DllLoader::IsPathSafe(const std::string& path) {
    // 檢查路徑是否包含危險字符
    // Trust model: every module inside Extensions/Mods runs with game privileges. This check only
    // rejects traversal and wildcard characters; protecting the folders' write access is the real boundary.
    const std::vector<std::string> dangerousPatterns = {
        "..", "|", "<", ">", "\"", "*", "?"
    };

    for (const auto& pattern : dangerousPatterns) {
        if (path.find(pattern) != std::string::npos) {
            WriteLog(LoaderLogLevel::WARNING_LEVEL, "Unsafe path detected: " + path, "SECURITY");
            return false;
        }
    }

    // 檢查路徑長度。War3 1.27 是未宣告 longPathAware 的 32 位元行程，Win32 API 本身開不了
    // 超過 MAX_PATH 的路徑，因此這裡的上限與 "?"（\\?\ 前綴）的拒絕都是刻意的設計。
    const int characters = path.size() < static_cast<size_t>(MAX_PATH) * 4 && path.find('\0') == std::string::npos
        ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), static_cast<int>(path.size()), nullptr, 0) : 0;
    if (characters <= 0 || characters >= MAX_PATH) {
        WriteLog(LoaderLogLevel::WARNING_LEVEL, "Invalid UTF-8 or path too long: " + path, "SECURITY");
        return false;
    }

    return true;
}

bool DllLoader::IsFileSignatureValid(const std::string& filePath) {
    HANDLE hFile = CreateFileW(Widen(filePath).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    bool isValid = false;
    IMAGE_DOS_HEADER dos{};
    DWORD bytesRead = 0;
    if (ReadFile(hFile, &dos, sizeof(dos), &bytesRead, nullptr) && bytesRead == sizeof(dos) &&
        dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0 && dos.e_lfanew < 0x10000) {
        LARGE_INTEGER offset{};
        offset.QuadPart = dos.e_lfanew;
        DWORD signature = 0;
        IMAGE_FILE_HEADER header{};
        if (SetFilePointerEx(hFile, offset, nullptr, FILE_BEGIN) &&
            ReadFile(hFile, &signature, sizeof(signature), &bytesRead, nullptr) && bytesRead == sizeof(signature) &&
            signature == IMAGE_NT_SIGNATURE &&
            ReadFile(hFile, &header, sizeof(header), &bytesRead, nullptr) && bytesRead == sizeof(header)) {
            // War3 1.27 is a 32-bit process; x64 modules would only fail later with error 193.
            isValid = header.Machine == IMAGE_FILE_MACHINE_I386;
            if (!isValid)
                WriteLog(LoaderLogLevel::WARNING_LEVEL, "Not a 32-bit (x86) module: " + filePath, "SECURITY");
        }
    }
    CloseHandle(hFile);
    // A raw MPQ may use the same MIX/ASI/DLL suffix as a resource container.
    // Accept it only after full bounded archive-header validation.
    DWORD fileSignature = 0;
    memcpy(&fileSignature, &dos, sizeof(fileSignature));
    if (!isValid && fileSignature == 0x1a51504d)
        isValid = ResourceArchive::Inspect(Widen(filePath)).kind == ResourceArchive::Kind::Archive;
    return isValid;
}
