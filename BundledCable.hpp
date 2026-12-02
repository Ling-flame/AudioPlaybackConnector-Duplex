#pragma once
#include <filesystem>
#include <fstream>
#include <shellapi.h>
#include <wil/resource.h>
#include <winrt/base.h>

namespace bundled_cable {
inline HRSRC resource() {
    return FindResourceW(nullptr, MAKEINTRESOURCEW(401), RT_RCDATA);
}

struct SetupDirectory {
    std::filesystem::path path;
    SetupDirectory() {
        GUID guid{};
        winrt::check_hresult(CoCreateGuid(&guid));
        wchar_t name[40]{};
        StringFromGUID2(guid, name, ARRAYSIZE(name));
        path = std::filesystem::temp_directory_path() / (std::wstring(L"BlueDuplex-") + name);
        if (!std::filesystem::create_directory(path))
            throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
    }
    SetupDirectory(const SetupDirectory&) = delete;
    ~SetupDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

inline std::filesystem::path unpack(const SetupDirectory& dir) {
    auto res = resource();
    winrt::check_bool(res != nullptr);
    auto size = SizeofResource(nullptr, res);
    auto data = LockResource(LoadResource(nullptr, res));
    winrt::check_bool(data && size);
    auto archive = dir.path / L"VB-CABLE.zip";
    std::ofstream file(archive, std::ios::binary);
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file.write(static_cast<const char*>(data), size);
    file.close();

    wchar_t system[MAX_PATH]{};
    auto len = GetSystemDirectoryW(system, ARRAYSIZE(system));
    winrt::check_bool(len && len < ARRAYSIZE(system));
    auto tar = std::filesystem::path(system) / L"tar.exe";
    std::wstring args = L"tar.exe -xf VB-CABLE.zip";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    winrt::check_bool(CreateProcessW(tar.c_str(), args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, dir.path.c_str(), &si, &pi));
    wil::unique_handle process(pi.hProcess), thread(pi.hThread);
    winrt::check_bool(WaitForSingleObject(process.get(), INFINITE) == WAIT_OBJECT_0);
    DWORD code = 0;
    winrt::check_bool(GetExitCodeProcess(process.get(), &code));
    if (code) throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_INVALID_DATA));
    return dir.path / L"VBCABLE_Setup_x64.exe";
}

inline void install() {
    SetupDirectory dir;
    auto setup = unpack(dir);
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"runas";
    info.lpFile = setup.c_str();
    info.lpDirectory = dir.path.c_str();
    info.nShow = SW_SHOWNORMAL;
    winrt::check_bool(ShellExecuteExW(&info));
    wil::unique_handle process(info.hProcess);
    winrt::check_bool(WaitForSingleObject(process.get(), INFINITE) == WAIT_OBJECT_0);
}
}
