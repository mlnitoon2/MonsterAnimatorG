// Native portable updater. Fixed HTTPS origin, verified payloads, no shell or elevation.
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <array>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<unsigned char>;
constexpr size_t maxFile = 24 * 1024 * 1024;
constexpr std::array<const wchar_t*, 3> names = {L"MonsterAnimatorG.exe", L"MonsterAnimatorG.gd",
                                                 L"MonsterAnimatorGUpdater.exe"};
bool interactive = false;
void require(bool ok, const char* error) {
    if (!ok) {
        throw std::runtime_error(error);
    }
}
struct Handle {
    HANDLE h = nullptr;
    ~Handle() {
        if (h && h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
        }
    }
};
struct Http {
    HINTERNET h = nullptr;
    ~Http() {
        if (h) {
            WinHttpCloseHandle(h);
        }
    }
};
Bytes read(const fs::path& path, size_t limit = maxFile) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    require(bool(f), "Cannot read local file.");
    auto n = f.tellg();
    require(n >= 0 && static_cast<std::uint64_t>(n) <= limit, "Local file too large.");
    Bytes b(static_cast<size_t>(n));
    f.seekg(0);
    require(bool(f.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(b.size()))),
            "Cannot read complete file.");
    return b;
}
void write(const fs::path& path, const Bytes& b) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    require(bool(f.write(reinterpret_cast<const char*>(b.data()),
                         static_cast<std::streamsize>(b.size()))),
            "Cannot stage update.");
    f.close();
    require(bool(f), "Cannot finish staged file.");
}
std::string hash(std::span<const unsigned char> b) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    require(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0,
            "SHA-256 unavailable.");
    std::array<unsigned char, 32> digest{};
    auto result =
        BCryptHash(alg, nullptr, 0, const_cast<PUCHAR>(b.data()), static_cast<ULONG>(b.size()),
                   digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(alg, 0);
    require(result == 0, "SHA-256 failed.");
    constexpr char hex[] = "0123456789abcdef";
    std::string s;
    for (auto v : digest) {
        s += hex[v >> 4];
        s += hex[v & 15];
    }
    return s;
}
Bytes download(const wchar_t* host, const std::wstring& path, size_t limit) {
    Http session{WinHttpOpen(L"MonsterAnimatorG-Updater/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                             WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    require(session.h != nullptr, "Could not open HTTPS session.");
    WinHttpSetTimeouts(session.h, 5000, 5000, 10000, 15000);
    Http connection{WinHttpConnect(session.h, host, INTERNET_DEFAULT_HTTPS_PORT, 0)};
    require(connection.h != nullptr, "Could not connect to GitHub.");
    Http request{WinHttpOpenRequest(connection.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                    WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    require(request.h != nullptr, "Could not open update request.");
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    require(WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)),
            "Could not restrict redirects.");
    require(WinHttpSendRequest(request.h, L"Cache-Control: no-cache\r\nPragma: no-cache\r\n",
                               static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(request.h, nullptr),
            "Could not download update from GitHub.");
    DWORD status = 0, len = sizeof(status);
    require(WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &len,
                                WINHTTP_NO_HEADER_INDEX) &&
                status == 200,
            "No published update available.");
    Bytes b;
    std::array<unsigned char, 16384> buffer{};
    for (;;) {
        DWORD n = 0;
        require(WinHttpReadData(request.h, buffer.data(), static_cast<DWORD>(buffer.size()), &n),
                "Update download interrupted.");
        if (!n) {
            break;
        }
        require(n <= limit - b.size(), "Update exceeds download limit.");
        b.insert(b.end(), buffer.begin(), buffer.begin() + n);
    }
    return b;
}
// Resolve main exactly once. Every manifest and payload request then uses
// the same immutable Git commit, even when a new build is published mid-download.
std::wstring publishedCommit() {
    auto bytes =
        download(L"api.github.com", L"/repos/mlnitoon2/MonsterAnimatorG/git/ref/heads/main", 16384);
    std::string json(bytes.begin(), bytes.end());
    auto object = json.find("\"object\"");
    require(object != std::string::npos, "Invalid published update reference.");
    auto field = json.find("\"sha\"", object);
    require(field != std::string::npos, "Missing published update commit.");
    auto colon = json.find(':', field + 5);
    require(colon != std::string::npos, "Invalid published update commit.");
    auto start = json.find_first_not_of(" \t\r\n", colon + 1);
    require(start != std::string::npos && json[start] == '"', "Invalid published update commit.");
    auto end = json.find('"', start + 1);
    require(end != std::string::npos && end - start == 41, "Invalid published update commit.");
    auto sha = json.substr(start + 1, 40);
    require(sha.find_first_not_of("0123456789abcdef") == std::string::npos,
            "Invalid published update commit.");
    return std::wstring(sha.begin(), sha.end());
}
Bytes downloadPayload(const std::wstring& commit, const wchar_t* file, size_t limit) {
    return download(L"raw.githubusercontent.com",
                    L"/mlnitoon2/MonsterAnimatorG/" + commit + L"/update/" + file, limit);
}
using Manifest = std::array<std::string, 3>;
Manifest manifest(const Bytes& b) {
    std::istringstream in(std::string(b.begin(), b.end()));
    std::string version, extra;
    Manifest m;
    require(bool(in >> version >> m[0] >> m[1] >> m[2]) && version == "MAGUPDATE1" &&
                !(in >> extra),
            "Unsupported update manifest.");
    for (const auto& s : m) {
        require(s.size() == 64 && s.find_first_not_of("0123456789abcdef") == std::string::npos,
                "Invalid SHA-256 in manifest.");
    }
    return m;
}
fs::path ownFolder() {
    wchar_t b[32768]{};
    DWORD n = GetModuleFileNameW(nullptr, b, 32768);
    require(n && n < 32768, "Cannot locate updater.");
    return fs::path(b).parent_path();
}
bool sameHash(const fs::path& p, const std::string& expected) {
    try {
        return hash(read(p)) == expected;
    } catch (...) {
        return false;
    }
}
void install(const fs::path& folder, const std::array<Bytes, 3>& files, const Manifest& m) {
    auto stage = folder / (L".mag-update-" + std::to_wstring(GetCurrentProcessId()));
    require(CreateDirectoryW(stage.c_str(), nullptr), "Cannot create update staging folder.");
    std::array<bool, 2> backed{}, installed{};
    try {
        for (size_t i = 0; i < 3; ++i) {
            write(stage / names[i], files[i]);
            require(sameHash(stage / names[i], m[i]), "Staged file hash mismatch.");
        }
        for (size_t i = 0; i < 2; ++i) {
            auto dest = folder / names[i], backup = stage / (std::wstring(names[i]) + L".old");
            if (fs::exists(dest)) {
                require(MoveFileExW(dest.c_str(), backup.c_str(), MOVEFILE_WRITE_THROUGH),
                        "Cannot back up files. Close other editor instances.");
                backed[i] = true;
            }
            require(MoveFileExW((stage / names[i]).c_str(), dest.c_str(), MOVEFILE_WRITE_THROUGH),
                    "Cannot install application file.");
            installed[i] = true;
        }
        if (!sameHash(folder / names[2], m[2])) {
            require(MoveFileExW((stage / names[2]).c_str(),
                                (folder / L"MonsterAnimatorGUpdater.next").c_str(),
                                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH),
                    "Cannot stage updater replacement.");
        }
    } catch (...) {
        bool restored = true;
        for (size_t i = 0; i < 2; ++i) {
            auto dest = folder / names[i], backup = stage / (std::wstring(names[i]) + L".old");
            if (installed[i] && !DeleteFileW(dest.c_str())) {
                restored = false;
            }
            if (backed[i] && !MoveFileExW(backup.c_str(), dest.c_str(),
                                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                restored = false;
            }
        }
        if (!restored) {
            throw std::runtime_error(
                "Rollback incomplete. Original files remain in .mag-update-* beside the editor.");
        }
        std::error_code ec;
        fs::remove_all(stage, ec);
        throw;
    }
    std::error_code ec;
    fs::remove_all(stage, ec);
}
int run(int argc, wchar_t** argv) {
    if (argc == 3 && std::wstring_view(argv[1]) == L"--verify") {
        fs::path folder = argv[2];
        auto m = manifest(read(folder / L"manifest.txt", 4096));
        for (size_t i = 0; i < 3; ++i) {
            require(sameHash(folder / names[i], m[i]), "Payload hash mismatch.");
        }
        return 0;
    }
    require(argc == 3, "Start the updater from MonsterAnimatorG.");
    interactive = std::wstring_view(argv[2]) == L"manual";
    require(interactive || std::wstring_view(argv[2]) == L"auto", "Invalid updater mode.");
    auto folder = ownFolder();
    Handle lock{CreateFileW((folder / L"MonsterAnimatorG.update.lock").c_str(),
                            GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr)};
    if (lock.h == INVALID_HANDLE_VALUE) {
        if (interactive) {
            MessageBoxW(nullptr, L"Another update check is running, or the folder is not writable.",
                        L"MonsterAnimatorG", MB_OK);
        }
        return 0;
    }
    size_t used = 0;
    auto id = std::stoul(argv[1], &used);
    require(used == std::wstring_view(argv[1]).size() && id > 0, "Invalid editor process.");
    Handle editor{OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                              static_cast<DWORD>(id))};
    require(editor.h != nullptr, "Editor process unavailable.");
    wchar_t editorPath[32768]{};
    DWORD n = 32768;
    require(QueryFullProcessImageNameW(editor.h, 0, editorPath, &n) &&
                _wcsicmp(editorPath, (folder / names[0]).c_str()) == 0,
            "Updater must run beside the editor.");
    const auto commit = publishedCommit();
    auto m = manifest(downloadPayload(commit, L"manifest.txt", 4096));
    bool current = true;
    for (size_t i = 0; i < 3; ++i) {
        current = current && sameHash(folder / names[i], m[i]);
    }
    if (current) {
        if (interactive) {
            MessageBoxW(nullptr, L"You're running the latest published build.", L"MonsterAnimatorG",
                        MB_OK);
        }
        return 0;
    }
    if (MessageBoxW(nullptr,
                    L"A new published build is available. Download it now?\n\nYour projects and "
                    L"settings will not be changed.",
                    L"MonsterAnimatorG update", MB_YESNO | MB_ICONINFORMATION) != IDYES) {
        return 0;
    }
    interactive = true;
    std::array<Bytes, 3> files;
    for (size_t i = 0; i < 3; ++i) {
        // Avoid downloading unchanged files. Verify every file regardless of origin.
        files[i] = sameHash(folder / names[i], m[i]) ? read(folder / names[i])
                                                     : downloadPayload(commit, names[i], maxFile);
        if (files[i].empty() || hash(files[i]) != m[i]) {
            std::wstring name(names[i]);
            throw std::runtime_error("Update hash mismatch for " +
                                     std::string(name.begin(), name.end()) +
                                     ". Nothing installed.");
        }
    }
    MessageBoxW(
        nullptr,
        L"Download verified. Save your project and close MonsterAnimatorG normally.\n\nAfter you "
        L"click OK, the updater will wait for the editor to exit before installing.",
        L"MonsterAnimatorG update", MB_OK | MB_ICONINFORMATION);
    if (WaitForSingleObject(editor.h, 10 * 60 * 1000) != WAIT_OBJECT_0) {
        MessageBoxW(nullptr,
                    L"Editor is still running. Update cancelled; existing files were not changed.",
                    L"MonsterAnimatorG update", MB_OK | MB_ICONWARNING);
        return 0;
    }
    install(folder, files, m);
    // Launch only the verified editor that was just installed. Its startup waits
    // for this updater to exit before promoting the pending updater executable.
    const auto exe = folder / names[0];
    std::wstring cmd = L"\"" + exe.wstring() + L"\" --after-update " +
                       std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    require(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                           folder.c_str(), &startup, &process),
            "Update installed, but automatic restart failed. Open MonsterAnimatorG normally.");
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return 0;
}
} // namespace
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return 1;
    }
    int code = 1;
    try {
        code = run(argc, argv);
    } catch (const std::exception& e) {
        if (interactive) {
            MessageBoxA(nullptr, e.what(), "MonsterAnimatorG update", MB_OK | MB_ICONERROR);
        }
    }
    LocalFree(argv);
    return code;
}
