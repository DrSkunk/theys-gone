#ifdef COOP_SAVE_GUARD_TEST_DLL

#include "../src/coop/net.hpp"
#include "../src/coop/save_guard.hpp"
#include "../src/coop/save_transfer.hpp"
#include "../src/coop/savesync.hpp"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

// The guard patches the executable's imports, so it must run from a separate DLL.
extern "C" __declspec(dllexport) bool GuardInstall(const wchar_t* path) {
    return coop::InstallSaveGuard(path);
}
extern "C" __declspec(dllexport) bool GuardEnable() { return coop::SaveGuardEnable(); }
extern "C" __declspec(dllexport) bool GuardActive() { return coop::SaveGuardActive(); }
extern "C" __declspec(dllexport) bool GuardAdopted() { return coop::SaveGuardAdopted(); }
extern "C" __declspec(dllexport) bool GuardPinned() { return coop::SaveGuardPinned(); }
extern "C" __declspec(dllexport) bool GuardAdopt(const unsigned char* data, size_t size) {
    std::string error;
    std::vector<coop::AdoptedFile> files{{L"slot.sav", std::vector<uint8_t>(data, data + size)}};
    bool ok = coop::SaveGuardAdopt(files, error);
    if (!ok) std::fprintf(stderr, "adoption failed: %s\n", error.c_str());
    return ok;
}
extern "C" __declspec(dllexport) bool GuardAdoptPartial() {
    std::string error;
    // A component longer than the filesystem limit fails after slot.sav has been written.
    std::vector<coop::AdoptedFile> files{{L"slot.sav", {'H', 'O', 'S', 'T'}},
                                         {std::wstring(256, L'x') + L".sav", {'X'}}};
    bool ok = coop::SaveGuardAdopt(files, error);
    if (!ok) std::fprintf(stderr, "adoption failed: %s\n", error.c_str());
    return ok;
}
extern "C" __declspec(dllexport) bool GuardRecover() {
    std::string error;
    bool ok = coop::SaveGuardRecover(error);
    if (!ok) std::fprintf(stderr, "recovery failed: %s\n", error.c_str());
    return ok;
}
extern "C" __declspec(dllexport) void GuardLoaded() { coop::SaveGuardLoaded(); }
extern "C" __declspec(dllexport) void GuardRelease() { coop::SaveGuardRelease(); }
extern "C" __declspec(dllexport) bool GuardProbeExists(const wchar_t* path) {
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}
extern "C" __declspec(dllexport) bool GuardProbeCanWrite(const wchar_t* path) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    CloseHandle(file);
    return true;
}
extern "C" __declspec(dllexport) bool GuardProbeCanDelete(const wchar_t* path) {
    return DeleteFileW(path) != 0;
}

class FixtureTransport final : public coop::Transport {
public:
    void SendRaw(const void*, int) override {}
    bool Receive(coop::StatePacket&, const std::function<void(const char*, int)>&) override { return false; }
    bool HasPeer() const override { return true; }
    std::string PeerText() const override { return "fixture"; }
};

extern "C" __declspec(dllexport) bool GuardFailResyncVerification() {
    using namespace coop::savesync;
    FixtureTransport transport;
    coop::SaveTransferGuestReset();
    coop::SaveTransferConfigure(false, true);
    coop::SaveTransferContext context{};
    context.net = &transport;
    context.session = 1;
    context.peerSession = 2;
    context.connected = true;
    coop::SaveTransferTick(context);
    for (uint32_t transfer = 1; transfer <= 3; ++transfer) {
        OfferPacket offer{MakeHeader(kOffer, context.peerSession, transfer), 1, {}};
        ChunkPacket chunk{};
        chunk.header = MakeHeader(kChunk, context.peerSession, transfer);
        chunk.size = 1;
        chunk.data[0] = 'X';
        if (!coop::SaveTransferHandle(reinterpret_cast<const char*>(&offer), sizeof(offer), context) ||
            !coop::SaveTransferHandle(reinterpret_cast<const char*>(&chunk),
                                      static_cast<int>(offsetof(ChunkPacket, data) + chunk.size), context))
            return false;
        context.now += 1;
        coop::SaveTransferTick(context);
    }
    return coop::SaveTransferFailed();
}

#else

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <vector>

extern "C" __declspec(dllimport) bool GuardInstall(const wchar_t*);
extern "C" __declspec(dllimport) bool GuardEnable();
extern "C" __declspec(dllimport) bool GuardActive();
extern "C" __declspec(dllimport) bool GuardAdopted();
extern "C" __declspec(dllimport) bool GuardPinned();
extern "C" __declspec(dllimport) bool GuardAdopt(const unsigned char*, size_t);
extern "C" __declspec(dllimport) bool GuardAdoptPartial();
extern "C" __declspec(dllimport) bool GuardRecover();
extern "C" __declspec(dllimport) void GuardLoaded();
extern "C" __declspec(dllimport) void GuardRelease();
extern "C" __declspec(dllimport) bool GuardProbeExists(const wchar_t*);
extern "C" __declspec(dllimport) bool GuardProbeCanWrite(const wchar_t*);
extern "C" __declspec(dllimport) bool GuardProbeCanDelete(const wchar_t*);
extern "C" __declspec(dllimport) bool GuardFailResyncVerification();

namespace fs = std::filesystem;

fs::path RealSave(const fs::path& root) {
    return root / L"BendGame" / L"Saved" / L"test" / L"SaveGames" / L"slot.sav";
}

bool TestDeleteFailure(const fs::path& real, const fs::path& saved) {
    HANDLE file = CreateFileW(real.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        std::cerr << "cannot create sandbox deletion fixture\n";
        return false;
    }
    CloseHandle(file);
    bool readOnly = SetFileAttributesW(saved.c_str(), FILE_ATTRIBUTE_READONLY) != 0;
    bool deleted = DeleteFileW(real.c_str()) != 0;
    DWORD deletionError = deleted ? ERROR_SUCCESS : GetLastError();
    bool remained = GuardProbeExists(saved.c_str());
    bool restored = SetFileAttributesW(saved.c_str(), FILE_ATTRIBUTE_NORMAL) != 0;
    bool removed = DeleteFileW(real.c_str()) != 0;
    bool gone = !GuardProbeExists(saved.c_str());
    bool ok = readOnly && !deleted && deletionError == ERROR_ACCESS_DENIED && remained && restored && removed && gone;
    std::cout << (ok ? "PASS" : "FAIL") << " sandbox delete failure: reported=" << !deleted
              << " error=" << deletionError << " remained=" << remained << " retry-removed=" << (removed && gone)
              << '\n';
    return ok;
}

bool TestAdoption(const fs::path& root) {
    auto real = RealSave(root);
    auto sandbox = root / L"sandbox";
    fs::create_directories(real.parent_path());
    {
        std::ofstream original(real, std::ios::binary);
        original << "own save";
        if (!original) {
            std::cerr << "cannot create guest save fixture\n";
            return false;
        }
    }
    // Ensure the executable imports the mandatory hooks even though this test only writes.
    DeleteFileW((root / L"absent").c_str());
    MoveFileW((root / L"absent").c_str(), (root / L"also-absent").c_str());
    if (!GuardInstall(sandbox.c_str()) || !GuardEnable()) {
        std::cerr << "cannot enable save guard\n";
        return false;
    }

    auto saved = sandbox / L"slot.sav";
    bool deleteFailureHandled = TestDeleteFailure(real, saved);
    std::vector<unsigned char> host(64u << 20, 'H');
    std::atomic<bool> run{true}, start{false}, done{false}, adopted{false};
    std::atomic<int> ready{0}, overlapping{0}, writes{0};
    std::vector<std::thread> writers;
    for (int i = 0; i < 8; ++i) {
        writers.emplace_back([&] {
            ++ready;
            while (!start && !done) std::this_thread::yield();
            while (run) {
                if (!done) ++overlapping;
                HANDLE file = CreateFileW(real.c_str(), GENERIC_WRITE,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                          nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file != INVALID_HANDLE_VALUE) {
                    DWORD written = 0;
                    if (WriteFile(file, "guest", 5, &written, nullptr) && written == 5) ++writes;
                    CloseHandle(file);
                }
            }
        });
    }
    while (ready != 8) std::this_thread::yield();
    std::thread adopter([&] {
        adopted = GuardAdopt(host.data(), host.size());
        done = true;
    });
    while (!done && !GuardProbeExists(saved.c_str())) std::this_thread::yield();
    bool observed = !done;
    start = true;
    adopter.join();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    run = false;
    for (auto& writer : writers) writer.join();

    std::error_code error;
    auto size = fs::file_size(saved, error);
    std::vector<unsigned char> loaded(host.size());
    std::ifstream adoptedFile(saved, std::ios::binary);
    adoptedFile.read(reinterpret_cast<char*>(loaded.data()), static_cast<std::streamsize>(loaded.size()));
    bool hostUnchanged = !error && size == host.size() && adoptedFile && loaded == host;
    adoptedFile.close();

    GuardLoaded();
    HANDLE progress = CreateFileW(real.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    bool progressWritten = progress != INVALID_HANDLE_VALUE &&
                           WriteFile(progress, "progress", 8, &written, nullptr) && written == 8;
    if (progress != INVALID_HANDLE_VALUE) CloseHandle(progress);
    std::ifstream progressFile(saved, std::ios::binary);
    std::string progressValue((std::istreambuf_iterator<char>(progressFile)), {});
    progressFile.close();

    GuardRelease();
    std::ifstream original(real, std::ios::binary);
    std::string originalValue((std::istreambuf_iterator<char>(original)), {});
    bool ownUnchanged = original && originalValue == "own save";
    bool concurrencyOk = adopted && observed && overlapping > 0 && writes > 0 && hostUnchanged &&
                         progressWritten && progressValue == "progress" && ownUnchanged;
    std::cout << (concurrencyOk ? "PASS" : "FAIL") << " adoption concurrency: adopted=" << adopted
              << " observed-writing=" << observed << " overlapping=" << overlapping << " writes=" << writes
              << " host-unchanged=" << hostUnchanged
              << " progress-after-load=" << (progressWritten && progressValue == "progress")
              << " own-save-unchanged=" << ownUnchanged << '\n';
    return deleteFailureHandled && concurrencyOk;
}

bool ReadFileContents(const fs::path& path, std::string& value) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    char buffer[64]{};
    DWORD read = 0;
    bool ok = ReadFile(file, buffer, sizeof(buffer), &read, nullptr) != 0;
    CloseHandle(file);
    if (ok) value.assign(buffer, read);
    return ok;
}

bool WriteFileContents(const fs::path& path, const char* value, DWORD size) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, value, size, &written, nullptr) && written == size;
    CloseHandle(file);
    return ok;
}

bool RenameByHandle(HANDLE file, const fs::path& target, HANDLE directory = nullptr) {
    std::wstring name = target.wstring();
    size_t bytes = offsetof(FILE_RENAME_INFO, FileName) + (name.size() + 1) * sizeof(wchar_t);
    std::vector<unsigned char> buffer(bytes);
    auto info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    info->RootDirectory = directory;
    info->FileNameLength = static_cast<DWORD>(name.size() * sizeof(wchar_t));
    std::memcpy(info->FileName, name.c_str(), (name.size() + 1) * sizeof(wchar_t));
    return SetFileInformationByHandle(file, FileRenameInfo, info, static_cast<DWORD>(bytes)) != 0;
}

bool TestDeletedOverlay(const fs::path& root) {
    const auto folder = RealSave(root).parent_path();
    const auto opened = folder / L"deleted-open.sav";
    const auto moved = folder / L"deleted-move.sav";
    const auto attributed = folder / L"deleted-attributes.sav";
    const auto renamed = folder / L"deleted-rename.sav";
    const auto directory = folder / L"deleted-directory.sav";
    const auto concurrent = folder / L"deleted-concurrent.sav";
    const auto source = root / L"rename-source";
    const auto handleSource = root / L"rename-handle-source";
    const auto missing = root / L"missing-source";
    if (!WriteFileContents(opened, "original", 8) || !WriteFileContents(moved, "original", 8) ||
        !WriteFileContents(attributed, "original", 8) || !WriteFileContents(renamed, "original", 8) ||
        !WriteFileContents(directory, "original", 8) || !WriteFileContents(concurrent, "original", 8) ||
        !WriteFileContents(source, "moved", 5) || !WriteFileContents(handleSource, "renamed", 7) || !GuardEnable()) {
        std::cerr << "cannot create deleted overlay fixture\n";
        return false;
    }
    auto hidden = [](const fs::path& path) {
        std::string value;
        if (ReadFileContents(path, value) || GetLastError() != ERROR_FILE_NOT_FOUND) return false;
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND)
            return false;
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes) ||
            GetLastError() != ERROR_FILE_NOT_FOUND)
            return false;
        WIN32_FIND_DATAW data{};
        HANDLE found = FindFirstFileW(path.c_str(), &data);
        if (found != INVALID_HANDLE_VALUE) {
            FindClose(found);
            return false;
        }
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    };

    bool openDeleted = DeleteFileW(opened.c_str()) && hidden(opened);
    HANDLE absent = CreateFileW(opened.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool openFailed = absent == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND;
    if (absent != INVALID_HANDLE_VALUE) CloseHandle(absent);
    bool hiddenAfterOpen = hidden(opened);

    bool moveDeleted = DeleteFileW(moved.c_str()) && hidden(moved);
    bool moveFailed = !MoveFileW(missing.c_str(), moved.c_str()) && GetLastError() == ERROR_FILE_NOT_FOUND;
    bool hiddenAfterMove = hidden(moved);

    bool attributesDeleted = DeleteFileW(attributed.c_str()) && hidden(attributed);
    bool attributesFailed = !SetFileAttributesW(attributed.c_str(), FILE_ATTRIBUTE_READONLY) &&
                            GetLastError() == ERROR_FILE_NOT_FOUND;
    bool hiddenAfterAttributes = hidden(attributed);

    bool renameDeleted = DeleteFileW(renamed.c_str()) && hidden(renamed);
    bool renameFailed = !RenameByHandle(INVALID_HANDLE_VALUE, renamed) && GetLastError() == ERROR_INVALID_HANDLE;
    bool hiddenAfterRename = hidden(renamed);

    bool directoryDeleted = DeleteFileW(directory.c_str()) && hidden(directory);
    auto shadow = root / L"sandbox" / directory.filename();
    bool shadowCreated = WriteFileContents(shadow, "shadow", 6);
    bool directoryFailed = !CreateDirectoryW(directory.c_str(), nullptr) && GetLastError() == ERROR_ALREADY_EXISTS;
    bool shadowRemoved = DeleteFileW(shadow.c_str()) != 0;
    bool hiddenAfterDirectory = hidden(directory);
    bool directoryCreated = CreateDirectoryW(directory.c_str(), nullptr) != 0;
    DWORD directoryAttributes = GetFileAttributesW(directory.c_str());
    directoryCreated = directoryCreated && directoryAttributes != INVALID_FILE_ATTRIBUTES &&
                       (directoryAttributes & FILE_ATTRIBUTE_DIRECTORY);

    std::string value;
    bool recreated = WriteFileContents(opened, "new", 3) && ReadFileContents(opened, value) && value == "new";
    SetLastError(ERROR_SUCCESS);
    HANDLE existing = CreateFileW(opened.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool existingReported = existing != INVALID_HANDLE_VALUE && GetLastError() == ERROR_ALREADY_EXISTS;
    if (existing != INVALID_HANDLE_VALUE) CloseHandle(existing);
    SetLastError(ERROR_SUCCESS);
    bool nullSourceFailed = !MoveFileW(nullptr, opened.c_str()) && GetLastError() != ERROR_SUCCESS;
    SetLastError(ERROR_SUCCESS);
    bool nullTargetFailed = !MoveFileW(opened.c_str(), nullptr) && GetLastError() != ERROR_SUCCESS;
    bool movedIn = MoveFileW(source.c_str(), moved.c_str()) && ReadFileContents(moved, value) && value == "moved";
    HANDLE sourceHandle = CreateFileW(handleSource.c_str(), GENERIC_READ | DELETE,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool renamedIn = sourceHandle != INVALID_HANDLE_VALUE && RenameByHandle(sourceHandle, renamed);
    if (sourceHandle != INVALID_HANDLE_VALUE) CloseHandle(sourceHandle);
    renamedIn = renamedIn && ReadFileContents(renamed, value) && value == "renamed";

    bool initiallyDeleted = DeleteFileW(concurrent.c_str()) && hidden(concurrent);
    std::atomic<int> overlaps{0}, created{0}, deleted{0};
    int missingRounds = 0;
    bool concurrentConsistent = true;
    for (int round = 0; round < 12; ++round) {
        std::atomic<bool> start{false}, opening{false}, deleting{false}, creatorFinished{false};
        std::atomic<int> ready{0};
        std::thread creator([&] {
            ++ready;
            while (!start) std::this_thread::yield();
            for (int i = 0; i < 80; ++i) {
                opening = true;
                if (deleting) ++overlaps;
                HANDLE file = CreateFileW(concurrent.c_str(), GENERIC_WRITE,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file != INVALID_HANDLE_VALUE) {
                    ++created;
                    CloseHandle(file);
                }
                opening = false;
                std::this_thread::yield();
            }
            creatorFinished = true;
        });
        std::thread remover([&] {
            ++ready;
            while (!start) std::this_thread::yield();
            for (int i = 0; i < 80; ++i) {
                deleting = true;
                if (opening) ++overlaps;
                if (DeleteFileW(concurrent.c_str())) ++deleted;
                deleting = false;
                std::this_thread::yield();
            }
            if (round == 0) {
                while (!creatorFinished) std::this_thread::yield();
                if (DeleteFileW(concurrent.c_str())) ++deleted;
            }
        });
        while (ready != 2) std::this_thread::yield();
        start = true;
        creator.join();
        remover.join();
        bool sandboxExists = GuardProbeExists((root / L"sandbox" / concurrent.filename()).c_str());
        if (!sandboxExists) ++missingRounds;
        concurrentConsistent = concurrentConsistent &&
                               (sandboxExists ? GetFileAttributesW(concurrent.c_str()) != INVALID_FILE_ATTRIBUTES
                                              : hidden(concurrent));
    }
    bool concurrencyOk = initiallyDeleted && overlaps > 0 && created > 0 && deleted > 0 &&
                         missingRounds > 0 && concurrentConsistent;
    GuardRelease();
    bool originalUnchanged = ReadFileContents(opened, value) && value == "original" &&
                             ReadFileContents(moved, value) && value == "original" &&
                             ReadFileContents(attributed, value) && value == "original" &&
                             ReadFileContents(renamed, value) && value == "original" &&
                             ReadFileContents(directory, value) && value == "original" &&
                             ReadFileContents(concurrent, value) && value == "original";
    bool removed = DeleteFileW(opened.c_str()) && DeleteFileW(moved.c_str()) && DeleteFileW(attributed.c_str()) &&
                   DeleteFileW(renamed.c_str()) && DeleteFileW(directory.c_str()) && DeleteFileW(concurrent.c_str());
    bool errorsPreserved = openFailed && moveFailed && attributesFailed && renameFailed && existingReported &&
                           directoryFailed && nullSourceFailed && nullTargetFailed;
    bool ok = openDeleted && openFailed && hiddenAfterOpen && moveDeleted && moveFailed && hiddenAfterMove &&
              attributesDeleted && attributesFailed && hiddenAfterAttributes && renameDeleted && renameFailed &&
              hiddenAfterRename && directoryDeleted && shadowCreated && shadowRemoved && hiddenAfterDirectory &&
              directoryCreated && recreated && errorsPreserved && movedIn && renamedIn && concurrencyOk &&
              originalUnchanged && removed;
    std::cout << (ok ? "PASS" : "FAIL") << " deleted overlay: failed-open-hidden=" << hiddenAfterOpen
              << " failed-move-hidden=" << hiddenAfterMove << " failed-attributes-hidden=" << hiddenAfterAttributes
              << " failed-rename-hidden=" << hiddenAfterRename << " failed-directory-hidden=" << hiddenAfterDirectory
              << " recreated=" << recreated << " directory-created=" << directoryCreated
              << " errors-preserved=" << errorsPreserved << " moved-in=" << movedIn << " renamed-in=" << renamedIn
              << " concurrent=" << concurrencyOk << " overlaps=" << overlaps << " missing-rounds=" << missingRounds
              << " own-unchanged=" << originalUnchanged
              << '\n';
    return ok;
}

bool TestSandboxHandleRename(const fs::path& root) {
    const auto folder = RealSave(root).parent_path();
    const auto source = folder / L"handle-source.sav";
    const auto outsideSource = folder / L"handle-outside-source.sav";
    const auto destination = folder / L"handle-destination.sav";
    const auto occupied = folder / L"handle-occupied.sav";
    const auto outside = root / L"handle-outside-destination";
    const auto unrelated = root / L"sandbox-other";
    const auto unrelatedDestination = root / L"unrelated-destination";
    if (!WriteFileContents(source, "original", 8) || !WriteFileContents(outsideSource, "original", 8) ||
        !WriteFileContents(unrelated, "original", 8) || !GuardEnable()) {
        std::cerr << "cannot create sandbox handle rename fixture\n";
        return false;
    }
    if (!WriteFileContents(root / L"sandbox" / occupied.filename(), "occupied", 8)) {
        std::cerr << "cannot create occupied sandbox target\n";
        GuardRelease();
        return false;
    }

    auto openSource = [](const fs::path& path) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD written = 0;
        if (file != INVALID_HANDLE_VALUE &&
            (!WriteFile(file, "sandbox!", 8, &written, nullptr) || written != 8)) {
            CloseHandle(file);
            return INVALID_HANDLE_VALUE;
        }
        return file;
    };
    auto hidden = [](const fs::path& path) {
        return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
    };
    std::string value;
    HANDLE file = openSource(source);
    bool failed = file != INVALID_HANDLE_VALUE && !RenameByHandle(file, occupied) &&
                  (GetLastError() == ERROR_ALREADY_EXISTS || GetLastError() == ERROR_FILE_EXISTS);
    bool sourcePreserved = ReadFileContents(source, value) && value == "sandbox!";
    bool moved = file != INVALID_HANDLE_VALUE && RenameByHandle(file, destination);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    bool sourceHidden = hidden(source);
    bool destinationVisible = ReadFileContents(destination, value) && value == "sandbox!";

    file = openSource(outsideSource);
    bool movedOut = file != INVALID_HANDLE_VALUE && RenameByHandle(file, outside);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    bool outsideSourceHidden = hidden(outsideSource);
    bool outsideVisible = ReadFileContents(outside, value) && value == "sandbox!";

    file = openSource(unrelated);
    bool unrelatedMoved = file != INVALID_HANDLE_VALUE && RenameByHandle(file, unrelatedDestination);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    unrelatedMoved = unrelatedMoved && ReadFileContents(unrelatedDestination, value) && value == "sandbox!";

    const unsigned char host[] = {'H', 'O', 'S', 'T'};
    bool adopted = GuardAdopt(host, sizeof(host));
    auto pinned = root / L"sandbox" / L"slot.sav";
    file = CreateFileW(pinned.c_str(), GENERIC_READ | DELETE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool pinnedBlocked = file != INVALID_HANDLE_VALUE && !RenameByHandle(file, root / L"pinned-destination") &&
                         GetLastError() == ERROR_ACCESS_DENIED;
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    bool pinnedIntact = ReadFileContents(pinned, value) && value == "HOST";
    GuardRelease();
    bool originalUnchanged = ReadFileContents(source, value) && value == "original" &&
                             ReadFileContents(outsideSource, value) && value == "original" &&
                             ReadFileContents(RealSave(root), value) && value == "own save";
    bool removed = DeleteFileW(source.c_str()) && DeleteFileW(outsideSource.c_str());
    bool ok = failed && sourcePreserved && moved && sourceHidden && destinationVisible &&
              movedOut && outsideSourceHidden && outsideVisible && unrelatedMoved && adopted && pinnedBlocked &&
              pinnedIntact && originalUnchanged && removed;
    std::cout << (ok ? "PASS" : "FAIL") << " sandbox handle rename: failed-preserved=" << (failed && sourcePreserved)
              << " moved=" << moved << " source-hidden=" << sourceHidden << " destination-visible=" << destinationVisible
              << " moved-out=" << movedOut << " outside-source-hidden=" << outsideSourceHidden
              << " outside-visible=" << outsideVisible << " unrelated=" << unrelatedMoved
              << " pinned-protected=" << (adopted && pinnedBlocked && pinnedIntact)
              << " own-unchanged=" << originalUnchanged << '\n';
    return ok;
}

bool TestRelativeHandleRename(const fs::path& root) {
    const auto folder = RealSave(root).parent_path();
    const auto dirSource = root / L"relative-directory-source";
    const auto cwdSource = root / L"relative-cwd-source";
    const auto dirTarget = folder / L"relative-directory.sav";
    const auto cwdTarget = folder / L"relative-cwd.sav";
    std::error_code error;
    auto oldDirectory = fs::current_path(error);
    HANDLE directory = CreateFileW(folder.c_str(), FILE_LIST_DIRECTORY,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                   OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (error || directory == INVALID_HANDLE_VALUE || !WriteFileContents(dirSource, "directory", 9) ||
        !WriteFileContents(cwdSource, "cwd", 3) || !SetCurrentDirectoryW(folder.c_str()) || !GuardEnable()) {
        std::cerr << "cannot create relative handle rename fixture\n";
        if (directory != INVALID_HANDLE_VALUE) CloseHandle(directory);
        if (!error) SetCurrentDirectoryW(oldDirectory.c_str());
        return false;
    }

    auto rename = [](const fs::path& source, const wchar_t* name, HANDLE relativeTo) {
        HANDLE file = CreateFileW(source.c_str(), GENERIC_READ | DELETE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        bool moved = file != INVALID_HANDLE_VALUE && RenameByHandle(file, name, relativeTo);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        return moved;
    };
    std::string value;
    bool dirMoved = rename(dirSource, L"relative-directory.sav", directory);
    bool dirVisible = ReadFileContents(dirTarget, value) && value == "directory";
    bool dirProtected = !GuardProbeExists(dirTarget.c_str());
    bool cwdMoved = rename(cwdSource, L"relative-cwd.sav", nullptr);
    bool cwdVisible = ReadFileContents(cwdTarget, value) && value == "cwd";
    bool cwdProtected = !GuardProbeExists(cwdTarget.c_str());
    bool restored = SetCurrentDirectoryW(oldDirectory.c_str()) != 0;
    CloseHandle(directory);
    GuardRelease();
    bool originalsMissing = !GuardProbeExists(dirTarget.c_str()) && !GuardProbeExists(cwdTarget.c_str());
    bool ok = dirMoved && dirVisible && dirProtected && cwdMoved && cwdVisible && cwdProtected &&
              restored && originalsMissing;
    std::cout << (ok ? "PASS" : "FAIL") << " relative handle rename: directory=" << dirMoved
              << " directory-visible=" << dirVisible << " directory-protected=" << dirProtected
              << " cwd=" << cwdMoved << " cwd-visible=" << cwdVisible << " cwd-protected=" << cwdProtected
              << " restored=" << restored << " originals-missing=" << originalsMissing << '\n';
    return ok;
}

bool TestFailedAdoption(const fs::path& root) {
    const auto real = RealSave(root);
    const auto sandbox = root / L"sandbox";
    const auto recovery = root / L"sandbox-recovery";
    const auto sentinel = sandbox / L"readonly";
    const auto partial = sandbox / L"slot.sav";
    const unsigned char host[] = {'H', 'O', 'S', 'T'};
    if (!GuardEnable() || !WriteFileContents(sentinel, "lock", 4) ||
        !SetFileAttributesW(sentinel.c_str(), FILE_ATTRIBUTE_READONLY)) {
        std::cerr << "cannot create adoption cleanup failure fixture\n";
        return false;
    }

    bool rejected = !GuardAdopt(host, sizeof(host));
    bool guarded = GuardActive() && !GuardAdopted() && !GuardPinned();
    std::string value;
    bool ownReadable = ReadFileContents(real, value) && value == "own save";
    bool redirected = WriteFileContents(real, "recovery", 8) &&
                      ReadFileContents(real, value) && value == "recovery";
    bool restored = SetFileAttributesW(sentinel.c_str(), FILE_ATTRIBUTE_NORMAL) != 0;
    bool partialRejected = !GuardAdoptPartial();
    bool partialWritten = ReadFileContents(recovery / L"1" / L"slot.sav", value) && value == "HOST";
    bool partialHidden = partialWritten && GuardActive() && !GuardAdopted() && !GuardPinned() &&
                         ReadFileContents(real, value) && value == "own save";
    GuardRelease();
    bool ownUnchanged = ReadFileContents(real, value) && value == "own save";
    bool recovered = rejected && guarded && ownReadable && redirected && restored &&
                     partialRejected && partialHidden && ownUnchanged;
    std::cout << (recovered ? "PASS" : "FAIL") << " failed adoption recovery: rejected=" << rejected
              << " guarded=" << guarded << " own-readable=" << ownReadable << " redirected=" << redirected
              << " partial-written=" << partialWritten << " partial-hidden=" << partialHidden
              << " own-unchanged=" << ownUnchanged << '\n';

    if (!GuardEnable() || !WriteFileContents(recovery, "block", 5) ||
        !WriteFileContents(sentinel, "lock", 4) || !WriteFileContents(partial, "partial", 7) ||
        !SetFileAttributesW(sentinel.c_str(), FILE_ATTRIBUTE_READONLY) ||
        !SetFileAttributesW(partial.c_str(), FILE_ATTRIBUTE_READONLY)) {
        std::cerr << "cannot create unavailable recovery fixture\n";
        return false;
    }
    bool rejectedAgain = !GuardAdopt(host, sizeof(host));
    value.clear();
    bool readBlocked = !ReadFileContents(real, value) && GetLastError() == ERROR_ACCESS_DENIED;
    bool writeBlocked = !WriteFileContents(real, "bad", 3) && GetLastError() == ERROR_ACCESS_DENIED;
    bool attributesBlocked = GetFileAttributesW(real.c_str()) == INVALID_FILE_ATTRIBUTES &&
                             GetLastError() == ERROR_ACCESS_DENIED;
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    bool attributesExBlocked = !GetFileAttributesExW(real.c_str(), GetFileExInfoStandard, &attributes) &&
                               GetLastError() == ERROR_ACCESS_DENIED;
    bool setAttributesBlocked = !SetFileAttributesW(real.c_str(), FILE_ATTRIBUTE_NORMAL) &&
                                GetLastError() == ERROR_ACCESS_DENIED;
    WIN32_FIND_DATAW found{};
    HANDLE listing = FindFirstFileW((real.parent_path() / L"*").c_str(), &found);
    bool listingBlocked = listing == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED;
    if (listing != INVALID_HANDLE_VALUE) FindClose(listing);
    bool deleteBlocked = !DeleteFileW(real.c_str()) && GetLastError() == ERROR_ACCESS_DENIED;
    bool moveBlocked = !MoveFileW(real.c_str(), (real.parent_path() / L"other.sav").c_str()) &&
                       GetLastError() == ERROR_ACCESS_DENIED;
    bool createDirectoryBlocked = !CreateDirectoryW((real.parent_path() / L"other").c_str(), nullptr) &&
                                  GetLastError() == ERROR_ACCESS_DENIED;
    bool removeDirectoryBlocked = !RemoveDirectoryW(real.parent_path().c_str()) && GetLastError() == ERROR_ACCESS_DENIED;
    bool closed = rejectedAgain && GuardActive() && !GuardAdopted() && !GuardPinned() &&
                  readBlocked && writeBlocked && attributesBlocked && attributesExBlocked && setAttributesBlocked &&
                  listingBlocked && deleteBlocked && moveBlocked && createDirectoryBlocked && removeDirectoryBlocked;
    restored = SetFileAttributesW(sentinel.c_str(), FILE_ATTRIBUTE_NORMAL) != 0 &&
               SetFileAttributesW(partial.c_str(), FILE_ATTRIBUTE_NORMAL) != 0;
    GuardRelease();
    ownUnchanged = ReadFileContents(real, value) && value == "own save";
    bool reenabled = GuardEnable() && WriteFileContents(real, "fresh", 5) &&
                     GuardProbeExists((sandbox / L"slot.sav").c_str());
    GuardRelease();
    bool finalUnchanged = ReadFileContents(real, value) && value == "own save";
    bool failClosed = closed && restored && ownUnchanged && reenabled && finalUnchanged;
    std::cout << (failClosed ? "PASS" : "FAIL") << " unavailable recovery: rejected=" << rejectedAgain
              << " read-blocked=" << readBlocked << " write-blocked=" << writeBlocked
              << " attributes-blocked=" << (attributesBlocked && attributesExBlocked && setAttributesBlocked)
              << " listing-blocked=" << listingBlocked
              << " delete-blocked=" << deleteBlocked << " move-blocked=" << moveBlocked << " reenabled=" << reenabled
              << " directory-blocked=" << (createDirectoryBlocked && removeDirectoryBlocked)
              << " own-unchanged=" << (ownUnchanged && finalUnchanged) << '\n';
    return recovered && failClosed;
}

bool TestFailedResync(const fs::path& root, bool blockRecovery) {
    const auto real = RealSave(root);
    const auto recovery = root / L"sandbox-recovery";
    const unsigned char host[] = {'H', 'O', 'S', 'T'};
    if (!GuardEnable() || (blockRecovery && !WriteFileContents(recovery, "block", 5)) ||
        !GuardAdopt(host, sizeof(host))) {
        std::cerr << "cannot create failed resync fixture\n";
        return false;
    }
    GuardLoaded();
    std::string value;
    bool hostVisible = ReadFileContents(real, value) && value == "HOST";
    bool failed = GuardFailResyncVerification();
    bool guarded = GuardActive() && !GuardAdopted() && !GuardPinned();
    bool recovered = false;
    if (blockRecovery) {
        bool readBlocked = !ReadFileContents(real, value) && GetLastError() == ERROR_ACCESS_DENIED;
        bool writeBlocked = !WriteFileContents(real, "bad", 3) && GetLastError() == ERROR_ACCESS_DENIED;
        recovered = readBlocked && writeBlocked;
    } else {
        bool ownReadable = ReadFileContents(real, value) && value == "own save";
        bool redirected = WriteFileContents(real, "recovery", 8) &&
                          ReadFileContents(real, value) && value == "recovery";
        recovered = ownReadable && redirected;
    }
    GuardRelease();
    bool ownUnchanged = ReadFileContents(real, value) && value == "own save";
    bool ok = hostVisible && failed && guarded && recovered && ownUnchanged;
    std::cout << (ok ? "PASS" : "FAIL") << " failed resync" << (blockRecovery ? " without recovery" : "")
              << ": host-visible=" << hostVisible << " rejected=" << failed << " guarded=" << guarded
              << " recovered=" << recovered << " own-unchanged=" << ownUnchanged << '\n';
    return ok;
}

bool TestReturnRecovery(const fs::path& root, bool blockRecovery) {
    const auto real = RealSave(root);
    const auto menu = real.parent_path() / L"mainmenu.sav";
    const auto recovery = root / L"sandbox-recovery";
    const unsigned char host[] = {'H', 'O', 'S', 'T'};
    if (!WriteFileContents(menu, "own menu", 8) || !GuardEnable() ||
        (blockRecovery && !WriteFileContents(recovery, "block", 5)) || !GuardAdopt(host, sizeof(host))) {
        std::cerr << "cannot create return recovery fixture\n";
        return false;
    }
    GuardLoaded();
    std::string value;
    bool hostVisible = ReadFileContents(real, value) && value == "HOST";
    bool menuHidden = !ReadFileContents(menu, value);
    bool switched = GuardRecover();
    bool guarded = GuardActive() && !GuardAdopted() && !GuardPinned();
    bool protectedReadsAndWrites;
    if (blockRecovery) {
        bool readBlocked = !ReadFileContents(menu, value) && GetLastError() == ERROR_ACCESS_DENIED;
        bool writeBlocked = !WriteFileContents(real, "bad", 3) && GetLastError() == ERROR_ACCESS_DENIED;
        protectedReadsAndWrites = !switched && readBlocked && writeBlocked;
    } else {
        bool ownReadable = ReadFileContents(real, value) && value == "own save" &&
                           ReadFileContents(menu, value) && value == "own menu";
        bool redirected = WriteFileContents(real, "progress", 8) &&
                          ReadFileContents(real, value) && value == "progress" &&
                          WriteFileContents(menu, "sandbox menu", 12) &&
                          ReadFileContents(menu, value) && value == "sandbox menu";
        protectedReadsAndWrites = switched && ownReadable && redirected;
    }
    GuardRelease();
    bool ownUnchanged = ReadFileContents(real, value) && value == "own save" &&
                        ReadFileContents(menu, value) && value == "own menu";
    bool removed = DeleteFileW(menu.c_str()) != 0;
    bool ok = hostVisible && menuHidden && guarded && protectedReadsAndWrites && ownUnchanged && removed;
    std::cout << (ok ? "PASS" : "FAIL") << " return recovery" << (blockRecovery ? " without recovery" : "")
              << ": host-visible=" << hostVisible << " menu-hidden=" << menuHidden << " guarded=" << guarded
              << " recovered-or-blocked=" << protectedReadsAndWrites << " own-unchanged=" << ownUnchanged
              << " fixture-removed=" << removed << '\n';
    return ok;
}

bool TestPreopenedSaveHandle(const fs::path& root) {
    const auto real = root / L"outside" / L"Saved" / L"test" / L"SaveGames" / L"slot.sav";
    fs::create_directories(real.parent_path());
    if (!WriteFileContents(real, "own save", 8)) {
        std::cerr << "cannot create outside save fixture\n";
        return false;
    }
    HANDLE preopened = CreateFileW(real.c_str(), GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (preopened == INVALID_HANDLE_VALUE || !GuardEnable()) {
        std::cerr << "cannot create pre-opened save handle fixture\n";
        if (preopened != INVALID_HANDLE_VALUE) CloseHandle(preopened);
        return false;
    }
    HANDLE wideMapping = CreateFileMappingW(preopened, nullptr, PAGE_READWRITE, 0, 0, nullptr);
    bool wideMappingBlocked = !wideMapping && GetLastError() == ERROR_ACCESS_DENIED;
    if (wideMapping) CloseHandle(wideMapping);
    HANDLE ansiMapping = CreateFileMappingA(preopened, nullptr, PAGE_READWRITE, 0, 0, nullptr);
    bool ansiMappingBlocked = !ansiMapping && GetLastError() == ERROR_ACCESS_DENIED;
    if (ansiMapping) CloseHandle(ansiMapping);
    DWORD written = 1;
    bool blocked = !WriteFile(preopened, "HOST", 4, &written, nullptr);
    DWORD error = GetLastError();
    FILE_END_OF_FILE_INFO end{};
    bool truncateBlocked = !SetFileInformationByHandle(preopened, FileEndOfFileInfo, &end, sizeof(end)) &&
                           GetLastError() == ERROR_ACCESS_DENIED;
    CloseHandle(preopened);
    bool redirected = WriteFileContents(real, "sandbox", 7);
    HANDLE sandbox = CreateFileW(real.c_str(), GENERIC_READ | GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE sandboxMapping = sandbox != INVALID_HANDLE_VALUE
                                ? CreateFileMappingW(sandbox, nullptr, PAGE_READWRITE, 0, 0, nullptr)
                                : nullptr;
    auto view = sandboxMapping ? static_cast<char*>(MapViewOfFile(sandboxMapping, FILE_MAP_WRITE, 0, 0, 0)) : nullptr;
    bool sandboxMapped = view != nullptr;
    if (view) {
        *view = 'S';
        bool flushed = FlushViewOfFile(view, 0) != 0;
        bool unmapped = UnmapViewOfFile(view) != 0;
        sandboxMapped = flushed && unmapped;
    }
    if (sandboxMapping) CloseHandle(sandboxMapping);
    std::string sandboxValue;
    sandboxMapped = sandboxMapped && ReadFileContents(real, sandboxValue) && sandboxValue == "Sandbox";
    end.EndOfFile.QuadPart = 3;
    bool sandboxTruncated = sandbox != INVALID_HANDLE_VALUE &&
                            SetFileInformationByHandle(sandbox, FileEndOfFileInfo, &end, sizeof(end));
    if (sandbox != INVALID_HANDLE_VALUE) CloseHandle(sandbox);
    bool unrelated = WriteFileContents(root / L"unrelated", "allowed", 7);
    HANDLE other = CreateFileW((root / L"unrelated").c_str(), GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE otherMapping = other != INVALID_HANDLE_VALUE
                              ? CreateFileMappingA(other, nullptr, PAGE_READWRITE, 0, 0, nullptr)
                              : nullptr;
    bool unrelatedMapped = otherMapping != nullptr;
    if (otherMapping) CloseHandle(otherMapping);
    if (other != INVALID_HANDLE_VALUE) CloseHandle(other);
    HANDLE anonymous = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, nullptr);
    bool anonymousMapped = anonymous != nullptr;
    if (anonymous) CloseHandle(anonymous);
    GuardRelease();
    std::string original;
    bool ownUnchanged = ReadFileContents(real, original) && original == "own save";
    bool ok = wideMappingBlocked && ansiMappingBlocked && blocked && error == ERROR_ACCESS_DENIED &&
              written == 0 && truncateBlocked &&
              redirected && sandboxMapped && sandboxTruncated && unrelated && unrelatedMapped &&
              anonymousMapped && ownUnchanged;
    std::cout << (ok ? "PASS" : "FAIL") << " pre-opened save handle: blocked=" << blocked
              << " error=" << error << " bytes-written=" << written << " redirected=" << redirected
              << " mappings-blocked=" << (wideMappingBlocked && ansiMappingBlocked)
              << " sandbox-mapped=" << sandboxMapped << " unrelated-mapped=" << unrelatedMapped
              << " anonymous-mapped=" << anonymousMapped
              << " truncate-blocked=" << truncateBlocked << " sandbox-truncated=" << sandboxTruncated
              << " unrelated=" << unrelated << " own-unchanged=" << ownUnchanged << '\n';
    return ok;
}

bool TestMappedSaveBeforeJoin(const fs::path& root) {
    const auto real = RealSave(root);
    const auto fallback = root / L"BendGame" / L"Saved" / L"SaveGames" / L"fallback.sav";
    const auto other = root / L"BendGame" / L"Saved" / L"other" / L"SaveGames" / L"other.sav";
    fs::create_directories(fallback.parent_path());
    fs::create_directories(other.parent_path());
    if (!WriteFileContents(fallback, "fallback", 8) || !WriteFileContents(other, "other", 5)) {
        std::cerr << "cannot create other original save fixtures\n";
        return false;
    }
    HANDLE file = CreateFileW(real.c_str(), GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE mapping = file != INVALID_HANDLE_VALUE ? CreateFileMappingW(file, nullptr, PAGE_READWRITE, 0, 0, nullptr)
                                                   : nullptr;
    void* view = mapping ? MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, 0) : nullptr;
    if (mapping) CloseHandle(mapping);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (!view) {
        std::cerr << "cannot create an existing mapped save fixture\n";
        return false;
    }
    bool started = GuardEnable();
    bool rejected = !started && !GuardActive();
    if (started) GuardRelease();
    bool locksRolledBack = GuardProbeCanWrite(real.c_str()) && GuardProbeCanWrite(fallback.c_str()) &&
                           GuardProbeCanWrite(other.c_str());
    bool unmapped = UnmapViewOfFile(view) != 0;
    HANDLE writer = CreateFileW(real.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool writerStarted = writer != INVALID_HANDLE_VALUE && GuardEnable();
    if (writerStarted) GuardRelease();
    bool writerRejected = writer != INVALID_HANDLE_VALUE && !writerStarted && !GuardActive();
    if (writer != INVALID_HANDLE_VALUE) CloseHandle(writer);

    HANDLE reader = CreateFileW(real.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool enabled = reader != INVALID_HANDLE_VALUE && GuardEnable();
    bool guarded = enabled && GuardActive();
    bool outsideWriteBlocked = guarded && !GuardProbeCanWrite(real.c_str()) && GetLastError() == ERROR_SHARING_VIOLATION;
    bool outsideDeleteBlocked = guarded && !GuardProbeCanDelete(real.c_str()) &&
                                GetLastError() == ERROR_SHARING_VIOLATION;
    bool otherSavesLocked = guarded && !GuardProbeCanWrite(fallback.c_str()) &&
                            GetLastError() == ERROR_SHARING_VIOLATION && !GuardProbeCanWrite(other.c_str()) &&
                            GetLastError() == ERROR_SHARING_VIOLATION;
    std::string value;
    bool originalReadable = guarded && ReadFileContents(real, value) && value == "own save";
    HANDLE copy = guarded ? CreateFileW(real.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)
                          : INVALID_HANDLE_VALUE;
    DWORD written = 0;
    bool copyWritten = copy != INVALID_HANDLE_VALUE && WriteFile(copy, "X", 1, &written, nullptr) && written == 1;
    if (copy != INVALID_HANDLE_VALUE) CloseHandle(copy);
    bool copyOnWrite = copyWritten && ReadFileContents(real, value) && value == "Xwn save";
    bool redirected = guarded && WriteFileContents(real, "sandbox", 7);
    if (reader != INVALID_HANDLE_VALUE) CloseHandle(reader);
    GuardRelease();
    bool unlocked = GuardProbeCanWrite(real.c_str()) && GuardProbeCanWrite(fallback.c_str()) &&
                    GuardProbeCanWrite(other.c_str());
    bool originalUnchanged = ReadFileContents(real, value) && value == "own save";
    const auto blocker = root / L"sandbox" / L"enable-blocker";
    bool blockedFixture = WriteFileContents(blocker, "block", 5) &&
                          SetFileAttributesW(blocker.c_str(), FILE_ATTRIBUTE_READONLY);
    bool blockedStarted = blockedFixture && GuardEnable();
    if (blockedStarted) GuardRelease();
    bool prepareRejected = blockedFixture && !blockedStarted && !GuardActive();
    bool prepareLocksReleased = GuardProbeCanWrite(real.c_str()) && GuardProbeCanWrite(fallback.c_str()) &&
                                GuardProbeCanWrite(other.c_str());
    bool blockerRemoved = SetFileAttributesW(blocker.c_str(), FILE_ATTRIBUTE_NORMAL) &&
                          DeleteFileW(blocker.c_str());
    bool reenabled = blockerRemoved && GuardEnable();
    if (reenabled) GuardRelease();
    const auto broken = root / L"BendGame" / L"Saved" / L"bad" / L"SaveGames";
    fs::create_directories(broken.parent_path());
    bool malformed = WriteFileContents(broken, "not a directory", 15);
    bool malformedRejected = malformed && !GuardEnable() && !GuardActive() && GuardProbeCanWrite(real.c_str());
    bool malformedRemoved = DeleteFileW(broken.c_str()) != 0;
    const auto alternateLocal = root / L"alternate";
    const auto direct = alternateLocal / L"BendGame" / L"Saved" / L"SaveGames";
    fs::create_directories(direct.parent_path());
    bool directFixture = WriteFileContents(direct, "not a directory", 15) &&
                         SetEnvironmentVariableW(L"LOCALAPPDATA", alternateLocal.c_str());
    bool directStarted = directFixture && GuardEnable();
    if (directStarted) GuardRelease();
    bool directRejected = directFixture && !directStarted;
    bool missingLocalRejected = SetEnvironmentVariableW(L"LOCALAPPDATA", nullptr) && !GuardEnable() && !GuardActive();
    bool localRestored = SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str()) != 0;
    bool ok = rejected && locksRolledBack && unmapped && writerRejected && guarded &&
              outsideWriteBlocked && outsideDeleteBlocked &&
              otherSavesLocked && originalReadable && copyOnWrite && redirected && unlocked && originalUnchanged &&
              prepareRejected && prepareLocksReleased && blockerRemoved && reenabled;
    ok = ok && malformedRejected && malformedRemoved && directRejected && missingLocalRejected && localRestored;
    std::cout << (ok ? "PASS" : "FAIL") << " pre-existing mapped save: join-rejected=" << rejected
              << " locks-rolled-back=" << locksRolledBack << " writer-rejected=" << writerRejected
              << " join-after-unmap=" << guarded
              << " outside-write-blocked=" << outsideWriteBlocked << " outside-delete-blocked=" << outsideDeleteBlocked
              << " other-saves-locked=" << otherSavesLocked
              << " original-readable=" << originalReadable << " copy-on-write=" << copyOnWrite
              << " redirected=" << redirected << " unlocked=" << unlocked
              << " original-unchanged=" << originalUnchanged << " prepare-rejected=" << prepareRejected
              << " prepare-locks-released=" << prepareLocksReleased << " reenabled=" << reenabled
              << " malformed-rejected=" << malformedRejected
              << " direct-malformed-rejected=" << directRejected
              << " missing-local-rejected=" << missingLocalRejected
              << '\n';
    return ok;
}

int wmain() {
    auto root = fs::temp_directory_path() / (L"theys-gone-guard-test-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    if (!fs::create_directory(root, error)) {
        std::cerr << "cannot create isolated test directory: " << error.message() << '\n';
        return 1;
    }
    if (!SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str())) {
        std::cerr << "cannot configure isolated local application data\n";
        fs::remove_all(root, error);
        if (error) std::cerr << "cannot remove isolated test directory: " << error.message() << '\n';
        return 1;
    }
    bool ok = TestAdoption(root);
    if (!TestDeletedOverlay(root)) ok = false;
    if (!TestSandboxHandleRename(root)) ok = false;
    if (!TestRelativeHandleRename(root)) ok = false;
    if (!TestFailedAdoption(root)) ok = false;
    if (!TestFailedResync(root, false)) ok = false;
    if (!TestFailedResync(root, true)) ok = false;
    if (!TestReturnRecovery(root, false)) ok = false;
    if (!TestReturnRecovery(root, true)) ok = false;
    if (!TestPreopenedSaveHandle(root)) ok = false;
    if (!TestMappedSaveBeforeJoin(root)) ok = false;
    fs::remove_all(root, error);
    if (error) {
        std::cerr << "cannot remove isolated test directory: " << error.message() << '\n';
        return 1;
    }
    return ok ? 0 : 1;
}

#endif
