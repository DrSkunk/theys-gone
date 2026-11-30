#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <cwchar>
#include <string>

namespace {
int Error(const char* stage, DWORD code) {
    std::fprintf(stderr, "exit-supervisor: %s failed: %lu\n", stage, code);
    return 1;
}

bool ValidToken(const wchar_t* token) {
    if (std::wcslen(token) != 36) return false;
    for (size_t i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (token[i] != L'-') return false;
        } else if (!((token[i] >= L'0' && token[i] <= L'9') ||
                     (token[i] >= L'a' && token[i] <= L'f'))) {
            return false;
        }
    }
    return true;
}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return Error("CommandLineToArgvW", GetLastError());
    if (argc != 4 || !ValidToken(argv[3])) {
        LocalFree(argv);
        std::fputs("exit-supervisor: expected executable, report path and UUID token\n", stderr);
        return 2;
    }
    const std::wstring executable = argv[1], report = argv[2], token = argv[3];
    LocalFree(argv);
    if (executable.find(L'"') != std::wstring::npos) {
        std::fputs("exit-supervisor: invalid executable path\n", stderr);
        return 2;
    }
    std::wstring command = L"\"" + executable + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE, 0,
                        nullptr, nullptr, &startup, &process))
        return Error("CreateProcessW", GetLastError());
    CloseHandle(process.hThread);
    DWORD waited;
    while ((waited = WaitForSingleObject(process.hProcess, INFINITE)) != WAIT_OBJECT_0) {
        Error("wait (child will not be terminated)", waited == WAIT_FAILED ? GetLastError() : ERROR_INVALID_DATA);
        Sleep(1000);
    }
    DWORD code = 0;
    bool read = GetExitCodeProcess(process.hProcess, &code);
    DWORD error = read ? ERROR_SUCCESS : GetLastError();
    CloseHandle(process.hProcess);
    if (!read) return Error("wait or exit-code query", error);

    char text[160]{};
    int length = std::snprintf(text, sizeof(text), "theys-gone-exit-v1 %ls %lu %lu\n",
                               token.c_str(), process.dwProcessId, code);
    if (length <= 0 || static_cast<size_t>(length) >= sizeof(text))
        return Error("format report", ERROR_INSUFFICIENT_BUFFER);
    const std::wstring temporary = report + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return Error("create temporary report", GetLastError());
    DWORD written = 0;
    bool saved = WriteFile(file, text, static_cast<DWORD>(length), &written, nullptr);
    error = saved ? ERROR_WRITE_FAULT : GetLastError();
    saved = saved && written == static_cast<DWORD>(length);
    if (saved && !FlushFileBuffers(file)) {
        saved = false;
        error = GetLastError();
    }
    if (!CloseHandle(file) && saved) {
        saved = false;
        error = GetLastError();
    }
    if (!saved) return Error("write report", error);
    if (!MoveFileExW(temporary.c_str(), report.c_str(), MOVEFILE_WRITE_THROUGH))
        return Error("publish report", GetLastError());
    return 0;
}
