#include "editor_internal.hpp"

namespace magwin {
void launchUpdater(bool manual) {
    wchar_t path[32768]{};
    DWORD n = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    if (!n || n >= std::size(path)) {
        return;
    }
    auto folder = fs::path(path).parent_path();
    auto updater = folder / L"MonsterAnimatorGUpdater.exe";
    auto pending = folder / L"MonsterAnimatorGUpdater.next";
    std::error_code ec;
    if (fs::exists(pending, ec)) {
        MoveFileExW(pending.c_str(), updater.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    if (!fs::exists(updater, ec)) {
        if (manual) {
            MessageBoxW(mainWindow, L"Updater missing. Extract the complete official ZIP first.",
                        L"MonsterAnimatorG", MB_OK | MB_ICONWARNING);
        }
        return;
    }
    std::wstring cmd = L"\"" + updater.wstring() + L"\" " + std::to_wstring(GetCurrentProcessId()) +
                       (manual ? L" manual" : L" auto");
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(updater.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       folder.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else if (manual) {
        MessageBoxW(mainWindow, L"Could not start the updater.", L"MonsterAnimatorG",
                    MB_OK | MB_ICONERROR);
    }
}


} // namespace magwin
