#include "coop.hpp"
#include "log.hpp"

#include <windows.h>

#include <string>

namespace {
HMODULE g_self = nullptr;
volatile LONG g_started = 0;

std::string ModuleOffset(uintptr_t address) {
    HMODULE module = nullptr;
    char path[MAX_PATH] = "?";
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCSTR>(address), &module) || !module)
        return std::to_string(address);
    GetModuleFileNameA(module, path, MAX_PATH);
    std::string name = path;
    if (auto slash = name.find_last_of("\\/"); slash != std::string::npos) name.erase(0, slash + 1);
    char text[MAX_PATH + 32];
    std::snprintf(text, sizeof text, "%s+0x%llx", name.c_str(),
                  static_cast<unsigned long long>(address - reinterpret_cast<uintptr_t>(module)));
    return text;
}

// The shipping game writes no log or crash report of its own, so a fatal fault would otherwise leave no trace.
LONG CALLBACK LogFatalException(EXCEPTION_POINTERS* info) {
    static volatile LONG logged = 0;
    DWORD code = info->ExceptionRecord->ExceptionCode;
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: case EXCEPTION_IN_PAGE_ERROR: case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION: case EXCEPTION_INT_DIVIDE_BY_ZERO: case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_BREAKPOINT: case 0xC0000409: case 0xC0000420: break;
    default: return EXCEPTION_CONTINUE_SEARCH;
    }
    if (InterlockedIncrement(&logged) > 8) return EXCEPTION_CONTINUE_SEARCH;
    auto at = reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress);
    std::string detail;
    if (code == EXCEPTION_ACCESS_VIOLATION && info->ExceptionRecord->NumberParameters >= 2) {
        char text[64];
        std::snprintf(text, sizeof text, " (%s 0x%llx)", info->ExceptionRecord->ExceptionInformation[0] ? "write" : "read",
                      static_cast<unsigned long long>(info->ExceptionRecord->ExceptionInformation[1]));
        detail = text;
    }
    char registers[480] = "";
    if (code == EXCEPTION_ACCESS_VIOLATION) {
        const auto& context = *info->ContextRecord;
        std::snprintf(registers, sizeof registers,
                      "; regs rip=0x%llx rax=0x%llx rbx=0x%llx rcx=0x%llx rdx=0x%llx rsi=0x%llx rdi=0x%llx "
                      "rbp=0x%llx rsp=0x%llx r8=0x%llx r9=0x%llx "
                      "r10=0x%llx r11=0x%llx r12=0x%llx r13=0x%llx r14=0x%llx r15=0x%llx",
                      static_cast<unsigned long long>(context.Rip), static_cast<unsigned long long>(context.Rax),
                      static_cast<unsigned long long>(context.Rbx),
                      static_cast<unsigned long long>(context.Rcx), static_cast<unsigned long long>(context.Rdx),
                      static_cast<unsigned long long>(context.Rsi), static_cast<unsigned long long>(context.Rdi),
                      static_cast<unsigned long long>(context.Rbp), static_cast<unsigned long long>(context.Rsp),
                      static_cast<unsigned long long>(context.R8), static_cast<unsigned long long>(context.R9),
                      static_cast<unsigned long long>(context.R10), static_cast<unsigned long long>(context.R11),
                      static_cast<unsigned long long>(context.R12), static_cast<unsigned long long>(context.R13),
                      static_cast<unsigned long long>(context.R14), static_cast<unsigned long long>(context.R15));
    }
    // Return addresses near the top of the stack that point into a module give a rough call chain.
    std::string chain;
    auto stack = reinterpret_cast<const uintptr_t*>(info->ContextRecord->Rsp);
    MEMORY_BASIC_INFORMATION region{};
    if (code != EXCEPTION_STACK_OVERFLOW && VirtualQuery(stack, &region, sizeof region) && region.State == MEM_COMMIT) {
        auto end = reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize;
        for (int i = 0, found = 0; i < 256 && found < 10 && reinterpret_cast<uintptr_t>(stack + i + 1) <= end; ++i) {
            HMODULE module = nullptr;
            if (stack[i] > 0x10000 &&
                GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(stack[i]), &module) && module) {
                chain += " " + ModuleOffset(stack[i]);
                ++found;
            }
        }
    }
    coop::Log("fault: exception 0x%08lx at %s%s thread %lu%s; stack%s", code, ModuleOffset(at).c_str(), detail.c_str(),
              GetCurrentThreadId(), registers, chain.c_str());
    return EXCEPTION_CONTINUE_SEARCH;
}

void Start() {
    if (InterlockedExchange(&g_started, 1)) return;
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(g_self, path, MAX_PATH);
    std::wstring base(path, n);
    if (auto dot = base.find_last_of(L'.'); dot != std::wstring::npos) base.resize(dot);
    coop::Install(base);
    AddVectoredExceptionHandler(0, LogFatalException);
}
} // namespace

// Ultimate ASI Loader calls this after loading the plugin when it is exported.
extern "C" __declspec(dllexport) void InitializeASI() { Start(); }

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        DisableThreadLibraryCalls(inst);
        Start();
    } else if (reason == DLL_PROCESS_DETACH && reserved) {
        // ExitProcess, not TerminateProcess: the game chose to quit.
        coop::LogIfFree("process: exiting");
    }
    return TRUE;
}
