#include "save_guard.hpp"

#include "log.hpp"
#include "save_policy.hpp"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <vector>

namespace coop {

namespace {

using namespace savepolicy;

using CreateFileWFn = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using CreateFileAFn = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using CreateFileMappingWFn = HANDLE(WINAPI*)(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR);
using CreateFileMappingAFn = HANDLE(WINAPI*)(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCSTR);
using WriteFileFn = BOOL(WINAPI*)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);
using DeleteFileWFn = BOOL(WINAPI*)(LPCWSTR);
using MoveFileWFn = BOOL(WINAPI*)(LPCWSTR, LPCWSTR);
using GetFileAttributesWFn = DWORD(WINAPI*)(LPCWSTR);
using GetFileAttributesExWFn = BOOL(WINAPI*)(LPCWSTR, GET_FILEEX_INFO_LEVELS, LPVOID);
using SetFileAttributesWFn = BOOL(WINAPI*)(LPCWSTR, DWORD);
using CreateDirectoryWFn = BOOL(WINAPI*)(LPCWSTR, LPSECURITY_ATTRIBUTES);
using RemoveDirectoryWFn = BOOL(WINAPI*)(LPCWSTR);
using FindFirstFileWFn = HANDLE(WINAPI*)(LPCWSTR, LPWIN32_FIND_DATAW);
using SetFileInformationByHandleFn = BOOL(WINAPI*)(HANDLE, FILE_INFO_BY_HANDLE_CLASS, LPVOID, DWORD);

struct Real {
    CreateFileWFn createFileW = CreateFileW;
    CreateFileAFn createFileA = CreateFileA;
    CreateFileMappingWFn createFileMappingW = CreateFileMappingW;
    CreateFileMappingAFn createFileMappingA = CreateFileMappingA;
    WriteFileFn writeFile = WriteFile;
    DeleteFileWFn deleteFileW = DeleteFileW;
    MoveFileWFn moveFileW = MoveFileW;
    GetFileAttributesWFn getFileAttributesW = GetFileAttributesW;
    GetFileAttributesExWFn getFileAttributesExW = GetFileAttributesExW;
    SetFileAttributesWFn setFileAttributesW = SetFileAttributesW;
    CreateDirectoryWFn createDirectoryW = CreateDirectoryW;
    RemoveDirectoryWFn removeDirectoryW = RemoveDirectoryW;
    FindFirstFileWFn findFirstFileW = FindFirstFileW;
    SetFileInformationByHandleFn setFileInformationByHandle = SetFileInformationByHandle;
} real;

std::wstring g_root, g_sandbox, g_discard, g_recovery;
std::vector<HANDLE> g_originalSaveLocks;
uint64_t g_recoverySerial = 0;
bool g_blocked = false;
SRWLOCK g_lock = SRWLOCK_INIT;
SRWLOCK g_transition = SRWLOCK_INIT;
SRWLOCK g_overlay = SRWLOCK_INIT;
std::set<std::wstring> g_deleted; // lower-case relative paths deleted during this session
std::set<std::wstring> g_pinned;  // lower-case adopted names protected until the next load completes
std::atomic<bool> g_installed{false}, g_active{false}, g_exclusive{false}, g_adopted{false};
std::atomic<int> g_notes{0}, g_readNotes{0}, g_trace{0};

// A file operation must finish mapping and opening before a sandbox transition can replace its files.
struct FileOperation {
    FileOperation() { AcquireSRWLockShared(&g_transition); }
    ~FileOperation() {
        DWORD error = GetLastError();
        ReleaseSRWLockShared(&g_transition);
        SetLastError(error);
    }
    FileOperation(const FileOperation&) = delete;
    FileOperation& operator=(const FileOperation&) = delete;
};
struct SandboxTransition {
    SandboxTransition() { AcquireSRWLockExclusive(&g_transition); }
    ~SandboxTransition() { ReleaseSRWLockExclusive(&g_transition); }
    SandboxTransition(const SandboxTransition&) = delete;
    SandboxTransition& operator=(const SandboxTransition&) = delete;
};

struct Mapped {
    bool guarded = false;
    bool refused = false;
    std::wstring path;
    std::wstring relative;
    bool discarded = false;
};

// Until SaveGuardEnable() the hooks are pure passthrough.
std::optional<std::wstring> Guarded(const std::wstring& path) {
    if (!g_active.load()) return std::nullopt;
    return SaveGamesRelative(path);
}

// Keep path mapping, the file operation, and its deletion bookkeeping in order for guarded paths.
struct OverlayOperation {
    explicit OverlayOperation(bool guarded) : guarded_(guarded) {
        if (guarded_) AcquireSRWLockExclusive(&g_overlay);
    }
    ~OverlayOperation() {
        DWORD error = GetLastError();
        if (guarded_) ReleaseSRWLockExclusive(&g_overlay);
        SetLastError(error);
    }
    OverlayOperation(const OverlayOperation&) = delete;
    OverlayOperation& operator=(const OverlayOperation&) = delete;
private:
    bool guarded_;
};

bool Exists(const std::wstring& path) { return real.getFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

bool Deleted(const std::wstring& relative) {
    AcquireSRWLockShared(&g_lock);
    bool deleted = g_deleted.contains(LowerCopy(relative));
    ReleaseSRWLockShared(&g_lock);
    return deleted;
}

bool Pinned(const std::wstring& relative) {
    AcquireSRWLockShared(&g_lock);
    bool pinned = g_pinned.contains(LowerCopy(relative));
    ReleaseSRWLockShared(&g_lock);
    return pinned;
}

void SetDeleted(const std::wstring& relative, bool deleted) {
    AcquireSRWLockExclusive(&g_lock);
    if (deleted)
        g_deleted.insert(LowerCopy(relative));
    else
        g_deleted.erase(LowerCopy(relative));
    ReleaseSRWLockExclusive(&g_lock);
}

// Caller holds both the transition and bookkeeping locks exclusively.
bool SwitchToRecovery(std::string& error) {
    std::error_code code;
    std::filesystem::create_directories(g_recovery, code);
    auto next = std::filesystem::path(g_recovery) / std::to_wstring(++g_recoverySerial);
    bool created = !code && std::filesystem::create_directory(next, code);
    if (!created && !code) code = std::make_error_code(std::errc::file_exists);
    if (created)
        g_root = next.wstring();
    else
        error = code.message();
    g_deleted.clear();
    g_pinned.clear();
    g_blocked = !created;
    g_exclusive = !created;
    g_adopted = false;
    g_readNotes = 0;
    return created;
}

std::string Narrow(const std::wstring& value) {
    std::string out;
    for (wchar_t c : value) out.push_back(c > 0 && c < 0x80 ? static_cast<char>(c) : '?');
    return out;
}

void CloseSaveLocks(std::vector<HANDLE>& locks) {
    for (HANDLE file : locks)
        if (!CloseHandle(file)) Log("save guard: cannot release an original save lock (error %lu)", GetLastError());
    locks.clear();
}

bool LockSaveFolder(const std::filesystem::path& folder, std::vector<HANDLE>& locks, std::string& error) {
    DWORD attributes = real.getFileAttributesW(folder.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return true;
        error = "cannot inspect " + Narrow(folder.wstring()) + " (error " + std::to_string(code) + ")";
        return false;
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        error = "save folder is not a regular directory: " + Narrow(folder.wstring());
        return false;
    }
    std::error_code code;
    for (std::filesystem::recursive_directory_iterator it(folder, code), end; !code && it != end; it.increment(code)) {
        const auto& path = it->path();
        attributes = real.getFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            error = "cannot inspect " + Narrow(path.wstring()) + " (error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            error = "save tree contains a reparse point: " + Narrow(path.wstring());
            return false;
        }
        if (attributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        HANDLE file = real.createFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            error = "cannot lock " + Narrow(path.wstring()) + " (error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        locks.push_back(file);
    }
    if (code) {
        error = "cannot enumerate " + Narrow(folder.wstring()) + ": " + code.message();
        return false;
    }
    return true;
}

bool LockOriginalSaves(std::vector<HANDLE>& locks, std::string& error) {
    DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (!size) {
        error = "LOCALAPPDATA is unavailable (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    std::wstring local(size, L'\0');
    DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local.data(), size);
    if (!length || length >= size) {
        error = "cannot read LOCALAPPDATA";
        return false;
    }
    local.resize(length);
    auto saved = std::filesystem::path(local) / L"BendGame" / L"Saved";
    DWORD attributes = real.getFileAttributesW(saved.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) {
            Log("save guard: no existing SaveGames directory to lock");
            return true;
        }
        error = "cannot inspect the saved directory (error " + std::to_string(code) + ")";
        return false;
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        error = "saved directory is not a regular directory";
        return false;
    }
    std::error_code code;
    for (std::filesystem::directory_iterator it(saved, code), end; !code && it != end; it.increment(code)) {
        const auto& path = it->path();
        attributes = real.getFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            error = "cannot inspect " + Narrow(path.wstring()) + " (error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        bool isSaveFolder = LowerCopy(path.filename().wstring()) == L"savegames";
        if (!isSaveFolder && !(attributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        auto folder = isSaveFolder ? path : path / L"SaveGames";
        DWORD folderAttributes = real.getFileAttributesW(folder.c_str());
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) && folderAttributes != INVALID_FILE_ATTRIBUTES) {
            error = "save directory parent is a reparse point: " + Narrow(path.wstring());
            return false;
        }
        if (!LockSaveFolder(folder, locks, error)) return false;
    }
    if (code) {
        error = "cannot enumerate the saved directory: " + code.message();
        return false;
    }
    return true;
}

void Note(const char* operation, const std::wstring& relative, const char* detail = "") {
    int count = ++g_notes;
    if (count <= 256)
        Log("save guard: %s SaveGames\\%s -> sandbox%s", operation, Narrow(relative).c_str(), detail);
    else if (count == 257)
        Log("save guard: further redirect messages suppressed");
}

void Trace(const char* operation, const wchar_t* path, long result) {
    if (g_trace.load() <= 0 || --g_trace < 0) return;
    Log("save guard trace: %s %s -> %ld", operation, Narrow(path ? path : L"(null)").c_str(), result);
}

bool HandlePath(HANDLE file, std::wstring& path) {
    DWORD size = GetFinalPathNameByHandleW(file, nullptr, 0, FILE_NAME_NORMALIZED);
    if (!size) return false;
    path.resize(size);
    DWORD length = GetFinalPathNameByHandleW(file, path.data(), size, FILE_NAME_NORMALIZED);
    if (!length || length >= size) {
        if (length) SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return false;
    }
    path.resize(length);
    return true;
}

bool RefuseOriginalHandle(HANDLE file, const char* operation, std::wstring* resolvedPath = nullptr) {
    if (resolvedPath) resolvedPath->clear();
    if (!g_active || GetFileType(file) != FILE_TYPE_DISK) return false;
    std::wstring path;
    if (!HandlePath(file, path)) {
        Log("save guard: cannot identify a disk handle (error %lu); refusing %s", GetLastError(), operation);
        return true;
    }
    if (resolvedPath) *resolvedPath = path;
    auto relative = Guarded(path);
    if (!relative) return false;
    Note(operation, *relative, " (refused, opened before sandbox)");
    return true;
}

bool SandboxHandleRelative(const std::wstring& source, std::optional<std::wstring>& relative) {
    if (source.empty()) return true;
    HANDLE directory = real.createFileW(g_root.c_str(), FILE_READ_ATTRIBUTES,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (directory == INVALID_HANDLE_VALUE) {
        Log("save guard: cannot identify the sandbox directory (error %lu); refusing rename", GetLastError());
        return false;
    }
    std::wstring root;
    bool resolved = HandlePath(directory, root);
    DWORD error = GetLastError();
    CloseHandle(directory);
    if (!resolved) {
        Log("save guard: cannot identify the sandbox directory (error %lu); refusing rename", error);
        return false;
    }
    root = Normalize(root);
    while (!root.empty() && root.back() == L'\\') root.pop_back();
    std::wstring path = Normalize(source), rootLower = LowerCopy(root), pathLower = LowerCopy(path);
    if (pathLower == rootLower)
        relative = std::wstring();
    else if (pathLower.size() > rootLower.size() && pathLower.starts_with(rootLower) &&
             pathLower[rootLower.size()] == L'\\')
        relative = path.substr(root.size() + 1);
    if (relative && !SafeRelative(*relative)) {
        Log("save guard: cannot resolve a safe sandbox rename source");
        return false;
    }
    return true;
}

bool ResolveRenameTarget(const FILE_RENAME_INFO& rename, std::wstring& target, bool& resolved) {
    if (!g_active || (!target.empty() && target.front() == L':')) return true;
    auto path = std::filesystem::path(target);
    if (path.is_absolute()) return true;
    DWORD error = ERROR_SUCCESS;
    if (rename.RootDirectory) {
        std::wstring directory;
        if (path.has_root_name() || path.has_root_directory())
            error = ERROR_INVALID_PARAMETER;
        else if (!HandlePath(rename.RootDirectory, directory))
            error = GetLastError();
        else
            target = (std::filesystem::path(directory) / path).lexically_normal().wstring();
    } else {
        // Resolve once: another thread can change the process's current directory before the rename.
        std::wstring full(32768, L'\0');
        DWORD length = GetFullPathNameW(target.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
        if (!length || length >= full.size())
            error = length ? ERROR_FILENAME_EXCED_RANGE : GetLastError();
        else {
            full.resize(length);
            target = std::move(full);
        }
    }
    if (error != ERROR_SUCCESS) {
        Log("save guard: cannot resolve a rename destination (error %lu); refusing rename", error);
        SetLastError(error);
        return false;
    }
    resolved = true;
    return true;
}

void NotePinnedRead(const Mapped& mapped, DWORD access, DWORD disposition, HANDLE file, DWORD error) {
    int count = ++g_readNotes;
    if (count <= 128) {
        Log("save guard: opened pinned save SaveGames\\%s -> %s (access=0x%08lx disposition=%lu opened=%d error=%lu)",
            Narrow(mapped.relative).c_str(), Narrow(mapped.path).c_str(), access, disposition,
            file != INVALID_HANDLE_VALUE, error);
    } else if (count == 129) {
        Log("save guard: further pinned-save reads suppressed");
    }
}

// Maps a game path. Writes always land in the sandbox; reads use the sandbox copy if present, a
// missing path if the file was deleted this session, otherwise the original. In exclusive mode (after
// adopting the host's saves) reads never fall back to the original, and writes to pinned adopted files
// go to a discard folder.
Mapped Map(const wchar_t* path, const std::optional<std::wstring>& relative, bool write, bool copyOnWrite) {
    Mapped mapped;
    mapped.path = path;
    if (!relative) return mapped;
    mapped.guarded = true;
    mapped.relative = *relative;
    if (g_blocked || !SafeRelative(*relative)) {
        mapped.refused = true;
        return mapped;
    }
    std::wstring sandbox = SandboxPath(g_root, *relative);
    bool exclusive = g_exclusive.load();
    if (!write) {
        if (exclusive || Exists(sandbox) || Deleted(*relative)) mapped.path = sandbox;
        return mapped;
    }
    if (exclusive && !relative->empty() && Pinned(*relative)) {
        mapped.path = SandboxPath(g_discard, *relative);
        mapped.discarded = true;
        return mapped;
    }
    if (exclusive) copyOnWrite = false;
    std::error_code ignored;
    std::filesystem::create_directories(std::filesystem::path(sandbox).parent_path(), ignored);
    if (copyOnWrite && !relative->empty() && !Exists(sandbox) && !Deleted(*relative) && Exists(path) &&
        !CopyFileW(path, sandbox.c_str(), TRUE))
        Log("save guard: copy-on-write failed for SaveGames\\%s (error %lu)", Narrow(*relative).c_str(), GetLastError());
    mapped.path = sandbox;
    return mapped;
}

void CommitMappedWrite(const Mapped& mapped) {
    if (mapped.guarded && !mapped.relative.empty() && !mapped.discarded)
        SetDeleted(mapped.relative, false);
}

HANDLE CreateFileMapped(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                        DWORD disposition, DWORD flags, HANDLE templateFile) {
    if (!name) return real.createFileW(name, access, share, security, disposition, flags, templateFile);
    auto relative = Guarded(name);
    OverlayOperation overlay(relative.has_value());
    bool write = IsWriteOpen(access, disposition);
    auto mapped = Map(name, relative, write, NeedsCopyOnWrite(disposition));
    if (mapped.refused) {
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }
    if (mapped.guarded && write)
        Note("write", mapped.relative, mapped.discarded ? " (discarded, host save pinned)" : "");
    bool pinnedSaveRead = mapped.guarded && !write && !mapped.relative.empty() &&
                          LowerCopy(mapped.relative).ends_with(L".sav") &&
                          (access & (GENERIC_READ | FILE_READ_DATA)) != 0 && Pinned(mapped.relative);
    HANDLE file = real.createFileW(mapped.path.c_str(), access, share, security, disposition, flags, templateFile);
    DWORD error = GetLastError();
    if (file != INVALID_HANDLE_VALUE && write) CommitMappedWrite(mapped);
    if (pinnedSaveRead)
        NotePinnedRead(mapped, access, disposition, file, file == INVALID_HANDLE_VALUE ? error : ERROR_SUCCESS);
    Trace("open", mapped.path.c_str(), file == INVALID_HANDLE_VALUE ? -static_cast<long>(error) : 0);
    SetLastError(error);
    return file;
}

HANDLE WINAPI HookCreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                              DWORD disposition, DWORD flags, HANDLE templateFile) {
    FileOperation operation;
    return CreateFileMapped(name, access, share, security, disposition, flags, templateFile);
}

HANDLE WINAPI HookCreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                              DWORD disposition, DWORD flags, HANDLE templateFile) {
    FileOperation operation;
    if (name) {
        int length = MultiByteToWideChar(CP_ACP, 0, name, -1, nullptr, 0);
        if (length > 0) {
            std::wstring wide(static_cast<size_t>(length), L'\0');
            MultiByteToWideChar(CP_ACP, 0, name, -1, wide.data(), length);
            if (Guarded(wide.c_str()))
                return CreateFileMapped(wide.c_str(), access, share, security, disposition, flags, templateFile);
        }
    }
    return real.createFileA(name, access, share, security, disposition, flags, templateFile);
}

BOOL WINAPI HookWriteFile(HANDLE file, LPCVOID buffer, DWORD size, LPDWORD written, LPOVERLAPPED overlapped) {
    FileOperation operation;
    if (RefuseOriginalHandle(file, "write")) {
        if (written) *written = 0;
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return real.writeFile(file, buffer, size, written, overlapped);
}

HANDLE WINAPI HookCreateFileMappingW(HANDLE file, LPSECURITY_ATTRIBUTES attributes, DWORD protect,
                                     DWORD maximumHigh, DWORD maximumLow, LPCWSTR name) {
    FileOperation operation;
    if (RefuseOriginalHandle(file, "create mapping")) {
        SetLastError(ERROR_ACCESS_DENIED);
        return nullptr;
    }
    return real.createFileMappingW(file, attributes, protect, maximumHigh, maximumLow, name);
}

HANDLE WINAPI HookCreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES attributes, DWORD protect,
                                     DWORD maximumHigh, DWORD maximumLow, LPCSTR name) {
    FileOperation operation;
    if (RefuseOriginalHandle(file, "create mapping")) {
        SetLastError(ERROR_ACCESS_DENIED);
        return nullptr;
    }
    return real.createFileMappingA(file, attributes, protect, maximumHigh, maximumLow, name);
}

BOOL WINAPI HookDeleteFileW(LPCWSTR name) {
    FileOperation operation;
    auto relative = name ? Guarded(name) : std::nullopt;
    if (!relative) return real.deleteFileW(name);
    OverlayOperation overlay(true);
    if (g_blocked || !SafeRelative(*relative)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    std::wstring sandbox = SandboxPath(g_root, *relative);
    if (g_exclusive && Pinned(*relative)) {
        Note("delete", *relative, " (ignored, host save pinned)");
        return TRUE;
    }
    bool sandboxExists = Exists(sandbox);
    bool existed = sandboxExists || (!g_exclusive && !Deleted(*relative) && Exists(name));
    if (sandboxExists && !real.deleteFileW(sandbox.c_str())) {
        DWORD error = GetLastError();
        Note("delete", *relative, " (failed)");
        SetLastError(error);
        return FALSE;
    }
    SetDeleted(*relative, true);
    Note("delete", *relative, existed ? "" : " (missing)");
    if (!existed) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    return TRUE;
}

BOOL WINAPI HookMoveFileW(LPCWSTR from, LPCWSTR to) {
    FileOperation operation;
    if (!from || !to) return real.moveFileW(from, to);
    auto fromRelative = Guarded(from);
    auto toRelative = Guarded(to);
    if (!fromRelative && !toRelative) return real.moveFileW(from, to);
    OverlayOperation overlay(true);
    if ((fromRelative && !SafeRelative(*fromRelative)) || (toRelative && !SafeRelative(*toRelative))) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    auto source = Map(from, fromRelative, false, false);
    auto target = Map(to, toRelative, true, false);
    if (source.refused || target.refused) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    BOOL ok;
    // Never move a real save or a pinned host save; copy it instead and hide the original for the
    // rest of the session.
    bool pinnedSource = fromRelative && g_exclusive && Pinned(*fromRelative);
    if ((fromRelative && source.path == from) || pinnedSource)
        ok = CopyFileW(source.path.c_str(), target.path.c_str(), TRUE);
    else
        ok = real.moveFileW(source.path.c_str(), target.path.c_str());
    DWORD error = GetLastError();
    if (ok) {
        if (fromRelative && !pinnedSource) SetDeleted(*fromRelative, true);
        CommitMappedWrite(target);
    }
    Note("move", toRelative ? *toRelative : *fromRelative, ok ? "" : " (failed)");
    SetLastError(error);
    return ok;
}

DWORD WINAPI HookGetFileAttributesW(LPCWSTR name) {
    FileOperation operation;
    if (!name) return real.getFileAttributesW(name);
    auto relative = Guarded(name);
    OverlayOperation overlay(relative.has_value());
    auto mapped = Map(name, relative, false, false);
    if (mapped.refused) {
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_FILE_ATTRIBUTES;
    }
    DWORD result = real.getFileAttributesW(mapped.path.c_str());
    DWORD error = GetLastError();
    Trace("attributes", mapped.path.c_str(), static_cast<long>(result));
    SetLastError(error);
    return result;
}

BOOL WINAPI HookGetFileAttributesExW(LPCWSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info) {
    FileOperation operation;
    if (!name) return real.getFileAttributesExW(name, level, info);
    auto relative = Guarded(name);
    OverlayOperation overlay(relative.has_value());
    auto mapped = Map(name, relative, false, false);
    if (mapped.refused) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    BOOL result = real.getFileAttributesExW(mapped.path.c_str(), level, info);
    DWORD error = GetLastError();
    Trace("attributes-ex", mapped.path.c_str(), result);
    SetLastError(error);
    return result;
}

BOOL WINAPI HookSetFileAttributesW(LPCWSTR name, DWORD attributes) {
    FileOperation operation;
    if (!name) return real.setFileAttributesW(name, attributes);
    auto relative = Guarded(name);
    OverlayOperation overlay(relative.has_value());
    auto mapped = Map(name, relative, true, true);
    if (mapped.refused) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    BOOL result = real.setFileAttributesW(mapped.path.c_str(), attributes);
    DWORD error = GetLastError();
    if (result) CommitMappedWrite(mapped);
    SetLastError(error);
    return result;
}

BOOL WINAPI HookCreateDirectoryW(LPCWSTR name, LPSECURITY_ATTRIBUTES security) {
    FileOperation operation;
    if (!name) return real.createDirectoryW(name, security);
    auto relative = Guarded(name);
    OverlayOperation overlay(relative.has_value());
    auto mapped = Map(name, relative, true, false);
    if (mapped.refused) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    BOOL result = real.createDirectoryW(mapped.path.c_str(), security);
    DWORD error = GetLastError();
    if (result) CommitMappedWrite(mapped);
    SetLastError(error);
    return result;
}

BOOL WINAPI HookRemoveDirectoryW(LPCWSTR name) {
    FileOperation operation;
    auto relative = name ? Guarded(name) : std::nullopt;
    if (!relative) return real.removeDirectoryW(name);
    OverlayOperation overlay(true);
    if (g_blocked || !SafeRelative(*relative)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    Note("remove directory", *relative);
    return real.removeDirectoryW(SandboxPath(g_root, *relative).c_str());
}

HANDLE WINAPI HookFindFirstFileW(LPCWSTR pattern, LPWIN32_FIND_DATAW data) {
    FileOperation operation;
    if (!pattern) return real.findFirstFileW(pattern, data);
    std::wstring value = pattern;
    Trace("find", pattern, g_exclusive);
    auto relative = Guarded(pattern);
    OverlayOperation overlay(relative.has_value());
    auto mapped = Map(pattern, relative, false, false);
    if (mapped.refused) {
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }
    // Exact lookups follow the sandbox; wildcard listings enumerate the real folder unless the host's
    // saves were adopted, in which case the sandbox is the only visible SaveGames folder.
    if (value.find_first_of(L"*?") == std::wstring::npos || g_exclusive)
        return real.findFirstFileW(mapped.path.c_str(), data);
    return real.findFirstFileW(pattern, data);
}

BOOL WINAPI HookSetFileInformationByHandle(HANDLE file, FILE_INFO_BY_HANDLE_CLASS type, LPVOID info, DWORD size) {
    FileOperation operation;
    bool renameType = type == FileRenameInfo || type == static_cast<FILE_INFO_BY_HANDLE_CLASS>(22);
    OverlayOperation overlay(g_active && renameType);
    std::wstring sourcePath;
    if (RefuseOriginalHandle(file, "set file information", renameType ? &sourcePath : nullptr)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (!renameType || !info || size < offsetof(FILE_RENAME_INFO, FileName))
        return real.setFileInformationByHandle(file, type, info, size);
    auto rename = static_cast<const FILE_RENAME_INFO*>(info);
    size_t chars = rename->FileNameLength / sizeof(wchar_t);
    if (offsetof(FILE_RENAME_INFO, FileName) + rename->FileNameLength > size)
        return real.setFileInformationByHandle(file, type, info, size);
    std::optional<std::wstring> sourceRelative;
    if (!SandboxHandleRelative(sourcePath, sourceRelative)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (sourceRelative && (g_blocked || sourceRelative->empty() || (g_exclusive && Pinned(*sourceRelative)))) {
        Note("rename", *sourceRelative, " (refused, sandbox source protected)");
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    std::wstring target(rename->FileName, chars);
    bool resolvedTarget = false;
    if (!ResolveRenameTarget(*rename, target, resolvedTarget)) return FALSE;
    auto relative = Guarded(target);
    if (!relative && !resolvedTarget) {
        BOOL result = real.setFileInformationByHandle(file, type, info, size);
        DWORD error = GetLastError();
        if (result && sourceRelative) SetDeleted(*sourceRelative, true);
        SetLastError(error);
        return result;
    }
    auto mapped = Map(target.c_str(), relative, true, false);
    if (mapped.refused) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    std::vector<uint8_t> buffer(offsetof(FILE_RENAME_INFO, FileName) + (mapped.path.size() + 1) * sizeof(wchar_t));
    std::memcpy(buffer.data(), info, offsetof(FILE_RENAME_INFO, FileName));
    auto replacement = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    replacement->RootDirectory = nullptr;
    replacement->FileNameLength = static_cast<DWORD>(mapped.path.size() * sizeof(wchar_t));
    std::memcpy(replacement->FileName, mapped.path.c_str(), (mapped.path.size() + 1) * sizeof(wchar_t));
    if (relative) Note("rename", *relative);
    BOOL result = real.setFileInformationByHandle(file, type, buffer.data(), static_cast<DWORD>(buffer.size()));
    DWORD error = GetLastError();
    if (result) {
        if (sourceRelative) SetDeleted(*sourceRelative, true);
        CommitMappedWrite(mapped);
    }
    SetLastError(error);
    return result;
}

// Replaces one KERNEL32 import of the game executable and returns the previous target.
bool PatchImport(HMODULE module, const char* function, void* hook, void** original) {
    auto base = reinterpret_cast<uint8_t*>(module);
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress) return false;
    for (auto import = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress); import->Name; ++import) {
        if (_stricmp(reinterpret_cast<const char*>(base + import->Name), "KERNEL32.dll") != 0) continue;
        if (!import->OriginalFirstThunk) return false;
        auto names = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + import->OriginalFirstThunk);
        auto slots = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + import->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) continue;
            auto byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(byName->Name), function) != 0) continue;
            DWORD protection;
            if (!VirtualProtect(&slots->u1.Function, sizeof(void*), PAGE_READWRITE, &protection)) return false;
            *original = reinterpret_cast<void*>(slots->u1.Function);
            slots->u1.Function = reinterpret_cast<ULONGLONG>(hook);
            VirtualProtect(&slots->u1.Function, sizeof(void*), protection, &protection);
            return true;
        }
    }
    return false;
}

template <typename Fn>
bool Patch(HMODULE module, const char* function, Fn hook, Fn& original) {
    void* previous = nullptr;
    if (!PatchImport(module, function, reinterpret_cast<void*>(hook), &previous)) {
        Log("save guard: import %s not found; leaving the system function in place", function);
        return false;
    }
    original = reinterpret_cast<Fn>(previous);
    return true;
}

} // namespace

bool InstallSaveGuard(const std::wstring& sandboxRoot) {
    g_sandbox = Normalize(sandboxRoot);
    g_root = g_sandbox;
    g_discard = g_sandbox + L"-discard";
    g_recovery = g_sandbox + L"-recovery";
    HMODULE exe = GetModuleHandleW(nullptr);
    // Write paths are mandatory; without them the real saves would not be protected.
    bool ok = Patch(exe, "CreateFileW", HookCreateFileW, real.createFileW) &&
              Patch(exe, "WriteFile", HookWriteFile, real.writeFile) &&
              Patch(exe, "CreateFileMappingW", HookCreateFileMappingW, real.createFileMappingW) &&
              Patch(exe, "CreateFileMappingA", HookCreateFileMappingA, real.createFileMappingA) &&
              Patch(exe, "DeleteFileW", HookDeleteFileW, real.deleteFileW) &&
              Patch(exe, "MoveFileW", HookMoveFileW, real.moveFileW) &&
              Patch(exe, "SetFileInformationByHandle", HookSetFileInformationByHandle, real.setFileInformationByHandle);
    if (!ok) {
        Log("save guard: FAILED to install write hooks; joining a host will not protect your saves");
        return false;
    }
    Patch(exe, "CreateFileA", HookCreateFileA, real.createFileA);
    Patch(exe, "GetFileAttributesW", HookGetFileAttributesW, real.getFileAttributesW);
    Patch(exe, "GetFileAttributesExW", HookGetFileAttributesExW, real.getFileAttributesExW);
    Patch(exe, "SetFileAttributesW", HookSetFileAttributesW, real.setFileAttributesW);
    Patch(exe, "CreateDirectoryW", HookCreateDirectoryW, real.createDirectoryW);
    Patch(exe, "RemoveDirectoryW", HookRemoveDirectoryW, real.removeDirectoryW);
    Patch(exe, "FindFirstFileW", HookFindFirstFileW, real.findFirstFileW);
    g_installed = true;
    Log("save guard: hooks ready (passthrough until you join a host)");
    return true;
}

bool SaveGuardEnable() {
    SandboxTransition transition;
    if (g_active) return true;
    if (!g_installed) return false;
    std::vector<HANDLE> locks;
    std::string lockError;
    if (!LockOriginalSaves(locks, lockError)) {
        CloseSaveLocks(locks);
        Log("save guard: cannot protect the original saves: %s", lockError.c_str());
        return false;
    }
    g_root = g_sandbox;
    g_recoverySerial = 0;
    g_blocked = false;
    std::error_code error;
    std::filesystem::remove_all(g_discard, error);
    if (!error) std::filesystem::remove_all(g_sandbox, error);
    if (!error) std::filesystem::remove_all(g_recovery, error);
    if (!error) std::filesystem::create_directories(g_discard, error);
    if (!error) std::filesystem::create_directories(g_root, error);
    if (error) {
        CloseSaveLocks(locks);
        Log("save guard: cannot prepare sandbox %s (%s)", Narrow(g_root).c_str(), error.message().c_str());
        return false;
    }
    g_originalSaveLocks = std::move(locks);
    g_active = true;
    Log("save guard: guest save sandbox active until you leave to the title menu; SaveGames writes go to %s; "
        "%u original files locked", Narrow(g_root).c_str(), static_cast<unsigned>(g_originalSaveLocks.size()));
    return true;
}

bool SaveGuardActive() { return g_active; }
bool SaveGuardAdopted() { return g_adopted; }

bool SaveGuardPinned() {
    AcquireSRWLockShared(&g_lock);
    bool pinned = !g_pinned.empty();
    ReleaseSRWLockShared(&g_lock);
    return pinned;
}

bool SaveGuardAdopt(const std::vector<AdoptedFile>& files, std::string& error) {
    SandboxTransition transition;
    if (!g_active) {
        error = "save guard is not active";
        return false;
    }
    for (const auto& file : files)
        if (file.name.empty() || file.name.find_first_of(L"\\/:") != std::wstring::npos || !SafeRelative(file.name)) {
            error = "invalid file name";
            return false;
        }
    // Keep deletion and pin bookkeeping synchronized while replacing the files.
    AcquireSRWLockExclusive(&g_lock);
    std::error_code code;
    std::vector<std::filesystem::path> old;
    for (std::filesystem::directory_iterator it(g_root, code), end; !code && it != end; it.increment(code))
        old.push_back(it->path());
    for (const auto& path : old) {
        if (code) break;
        std::filesystem::remove_all(path, code);
    }
    bool ok = !code;
    if (!ok) error = "cannot clear sandbox: " + code.message();
    for (const auto& file : files) {
        if (!ok) break;
        std::ofstream out(std::filesystem::path(SandboxPath(g_root, file.name)), std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(file.data.data()), static_cast<std::streamsize>(file.data.size()));
        out.close();
        ok = static_cast<bool>(out);
        if (!ok) error = "cannot write " + Narrow(file.name);
    }
    bool recovered = false;
    if (ok) {
        g_deleted.clear();
        g_pinned.clear();
        for (const auto& file : files) g_pinned.insert(LowerCopy(file.name));
        g_blocked = false;
        g_exclusive = true;
        g_adopted = true;
        g_readNotes = 0;
    } else {
        std::string recoveryError;
        recovered = SwitchToRecovery(recoveryError);
        if (!recovered) error += "; recovery sandbox unavailable: " + recoveryError;
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (!ok && error.empty()) error = "cannot clear sandbox";
    if (ok)
        Log("save guard: adopted %u host save files; real SaveGames folder hidden, pinned until the next load",
            static_cast<unsigned>(files.size()));
    else if (recovered)
        Log("save guard: FAILED to adopt %u host save files; recovery sandbox active; own saves readable, writes protected",
            static_cast<unsigned>(files.size()));
    else
        Log("save guard: FAILED to adopt %u host save files; recovery sandbox unavailable; SaveGames access blocked: %s",
            static_cast<unsigned>(files.size()), error.c_str());
    return ok;
}

bool SaveGuardRecover(std::string& error) {
    SandboxTransition transition;
    if (!g_active) {
        error = "save guard is not active";
        return false;
    }
    if (g_blocked) {
        error = "recovery sandbox unavailable; SaveGames access remains blocked";
        return false;
    }
    if (!g_exclusive) return true;
    AcquireSRWLockExclusive(&g_lock);
    bool recovered = SwitchToRecovery(error);
    ReleaseSRWLockExclusive(&g_lock);
    if (recovered)
        Log("save guard: recovery sandbox active; own saves readable, writes protected");
    else
        Log("save guard: recovery sandbox unavailable; SaveGames access blocked: %s", error.c_str());
    return recovered;
}

void SaveGuardLoaded() {
    SandboxTransition transition;
    AcquireSRWLockExclusive(&g_lock);
    bool had = !g_pinned.empty();
    g_pinned.clear();
    ReleaseSRWLockExclusive(&g_lock);
    if (had) Log("save guard: host save loaded; guest progress now saves into the sandbox");
}

void SaveGuardTrace(int calls) { g_trace = calls; }

void SaveGuardRelease() {
    SandboxTransition transition;
    if (!g_active) return;
    AcquireSRWLockExclusive(&g_lock);
    g_pinned.clear();
    g_deleted.clear();
    g_exclusive = false;
    g_adopted = false;
    g_blocked = false;
    g_active = false;
    ReleaseSRWLockExclusive(&g_lock);
    CloseSaveLocks(g_originalSaveLocks);
    g_notes = 0;
    g_readNotes = 0;
    Log("save guard: released on the title menu; your own saves load and save normally again");
}

} // namespace coop
