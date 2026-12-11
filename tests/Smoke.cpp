#include "../src/Launcher.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace {
void Require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

struct Process {
    HANDLE handle;
    ~Process()
    {
        if (handle) {
            if (WaitForSingleObject(handle, 0) == WAIT_TIMEOUT) TerminateProcess(handle, 1);
            CloseHandle(handle);
        }
    }

    void Wait() const
    {
        Require(WaitForSingleObject(handle, 5000) == WAIT_OBJECT_0, "Process did not exit");
        DWORD code = 1;
        Require(GetExitCodeProcess(handle, &code) && code == 0, "Process returned an error");
    }
};

Process Open(const fs::path& path, const std::wstring& arguments = L"")
{
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.nShow = SW_SHOWNORMAL;
    info.lpFile = path.c_str();
    info.lpParameters = arguments.empty() ? nullptr : arguments.c_str();
    Require(ShellExecuteExW(&info) && info.hProcess, "Could not launch process");
    return Process{info.hProcess};
}

std::wstring CheckLink(const fs::path& shortcut, const fs::path& executable, const fs::path& folder)
{
    ComPtr<IShellLinkW> link;
    Require(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))),
        "Could not create shell link object");
    ComPtr<IPersistFile> file;
    Require(SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Load(shortcut.c_str(), STGM_READ)), "Could not read shortcut");

    wchar_t path[32768]{};
    wchar_t arguments[32768]{};
    Require(SUCCEEDED(link->GetPath(path, static_cast<int>(std::size(path)), nullptr, SLGP_RAWPATH))
        && fs::equivalent(path, executable), "Incorrect executable target");
    Require(SUCCEEDED(link->GetArguments(arguments, static_cast<int>(std::size(arguments)))), "Could not read arguments");

    int iconIndex = -1;
    wchar_t iconPath[32768]{};
    Require(SUCCEEDED(link->GetIconLocation(iconPath, static_cast<int>(std::size(iconPath)), &iconIndex))
        && iconIndex == 0 && fs::exists(iconPath), "Shortcut did not reference its generated icon");
    for (const int size : {16, 24, 32, 42, 48, 96}) {
        const auto icon = static_cast<HICON>(LoadImageW(nullptr, iconPath, IMAGE_ICON, size, size, LR_LOADFROMFILE));
        Require(icon != nullptr, "Windows could not load a generated icon");
        DestroyIcon(icon);
    }

    ComPtr<IPropertyStore> store;
    PROPVARIANT value{};
    Require(SUCCEEDED(link.As(&store)) && SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value))
        && value.vt == VT_LPWSTR, "Could not read shortcut AppUserModelID");
    const std::wstring appId = value.pwszVal;
    PropVariantClear(&value);
    Require(appId.rfind(launcher::AppIdPrefix, 0) == 0, "Incorrect shortcut AppUserModelID");

    int count = 0;
    const auto command = std::wstring(L"launcher ") + arguments;
    wchar_t** args = CommandLineToArgvW(command.c_str(), &count);
    const bool matches = args && count == 5 && std::wstring(args[1]) == L"--folder" && folder == args[2]
        && std::wstring(args[3]) == L"--id" && appId == args[4];
    LocalFree(args);
    Require(matches, "Shortcut did not preserve folder and identity");
    return appId;
}

struct FindPopup {
    DWORD process;
    std::wstring title;
    HWND match = nullptr;
};

BOOL CALLBACK FindPopupWindow(HWND window, LPARAM parameter)
{
    auto& query = *reinterpret_cast<FindPopup*>(parameter);
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process != query.process) return TRUE;
    wchar_t title[1024]{};
    GetWindowTextW(window, title, static_cast<int>(std::size(title)));
    if (query.title != title || !IsWindowVisible(window)) return TRUE;
    query.match = window;
    return FALSE;
}

HWND WaitForPopup(const Process& process, const wchar_t* folder)
{
    FindPopup query{GetProcessId(process.handle), std::wstring(folder) + L" — Folder Launcher"};
    for (int attempt = 0; attempt < 160; ++attempt) {
        EnumWindows(FindPopupWindow, reinterpret_cast<LPARAM>(&query));
        if (query.match) {
            const LONG_PTR style = GetWindowLongPtrW(query.match, GWL_EXSTYLE);
            Require((style & WS_EX_TOOLWINDOW) && !(style & WS_EX_APPWINDOW), "Unexpected taskbar window style");
            return query.match;
        }
        if (WaitForSingleObject(process.handle, 0) != WAIT_TIMEOUT) {
            DWORD exitCode = 0;
            GetExitCodeProcess(process.handle, &exitCode);
            throw std::runtime_error("Launcher exited before showing a popup with code " + std::to_string(exitCode));
        }
        Sleep(25);
    }
    throw std::runtime_error("Popup did not appear on the test desktop");
}

LRESULT ListMessage(HWND window, UINT message, WPARAM wParam = 0, LPARAM lParam = 0)
{
    DWORD_PTR result = 0;
    Require(SendMessageTimeoutW(window, message, wParam, lParam, SMTO_ABORTIFHUNG, 1000, &result),
        "Could not send message to test popup");
    return static_cast<LRESULT>(result);
}

void CheckRows(HWND list, const std::vector<std::wstring>& expected, int attempts = 160)
{
    std::vector<std::wstring> actual;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        actual.clear();
        const LRESULT count = ListMessage(list, LB_GETCOUNT);
        for (LRESULT index = 0; index < count; ++index) {
            wchar_t name[1024]{};
            ListMessage(list, LB_GETTEXT, index, reinterpret_cast<LPARAM>(name));
            actual.emplace_back(name);
        }
        if (actual == expected) return;
        Sleep(25);
    }
    std::wcerr << L"Expected:";
    for (const auto& row : expected) std::wcerr << L" [" << row << L"]";
    std::wcerr << L"\nFound:";
    for (const auto& row : actual) std::wcerr << L" [" << row << L"]";
    std::wcerr << L'\n';
    throw std::runtime_error("Popup rows did not match");
}

void Key(HWND list, int index, WPARAM key)
{
    ListMessage(list, LB_SETCURSEL, index);
    PostMessageW(list, WM_KEYDOWN, key, 0);
}

void Type(HWND list, const wchar_t* text)
{
    for (const wchar_t* character = text; *character; ++character) ListMessage(list, WM_CHAR, *character);
}

void Click(HWND list, int index)
{
    RECT row{};
    ListMessage(list, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row));
    const auto point = MAKELPARAM(row.left + 5, row.top + 5);
    ListMessage(list, WM_LBUTTONDOWN, MK_LBUTTON, point);
    ListMessage(list, WM_LBUTTONUP, 0, point);
}

void WriteMarkerShortcut(const fs::path& shortcut, const fs::path& marker)
{
    wchar_t self[32768]{};
    GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
    ComPtr<IShellLinkW> link;
    Require(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))),
        "Could not create marker shortcut");
    Require(SUCCEEDED(link->SetPath(self)), "Could not set marker executable");
    const std::wstring arguments = L"--marker \"" + marker.wstring() + L"\"";
    Require(SUCCEEDED(link->SetArguments(arguments.c_str())), "Could not set marker arguments");
    ComPtr<IPersistFile> file;
    Require(SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Save(shortcut.c_str(), TRUE)), "Could not save marker shortcut");
}

void CheckDeniedFolder(const fs::path& folder)
{
    const auto executable = fs::absolute(L"release/FolderLauncher.exe");
    const auto process = Open(executable, L"--folder \"" + folder.wstring() + L"\" --id FolderLauncher.Test.Denied");
    const auto list = FindWindowExW(WaitForPopup(process, folder.filename().c_str()), nullptr, L"LISTBOX", nullptr);
    CheckRows(list, {L"Open this folder in Explorer", L"Access denied"});
    Key(list, 0, VK_ESCAPE);
    process.Wait();
    std::cout << "A Windows ACL-denied folder displayed Access denied and dismissed normally.\n";
}

void CheckNetworkStall(const fs::path& folder)
{
    const auto executable = fs::absolute(L"release/FolderLauncher.exe");
    const auto process = Open(executable, L"--folder \"" + folder.wstring() + L"\" --id FolderLauncher.Test.Network");
    const auto list = FindWindowExW(WaitForPopup(process, folder.filename().c_str()), nullptr, L"LISTBOX", nullptr);
    const std::vector<std::wstring> loading{L"Open this folder in Explorer", L"Loading…"};
    CheckRows(list, loading, 1);
    Sleep(1000);
    CheckRows(list, loading, 1);

    const auto started = GetTickCount64();
    Key(list, 0, VK_ESCAPE);
    Require(WaitForSingleObject(process.handle, 1500) == WAIT_OBJECT_0,
        "Launcher did not exit promptly while the network read was pending");
    process.Wait();
    std::cout << "The UNC popup was still loading after 1 second. Escape closed it and the process exited in "
              << GetTickCount64() - started << " ms.\n";
}

void CheckLongMenu(const fs::path& executable, const fs::path& folder)
{
    fs::create_directory(folder);
    std::vector<std::wstring> expected{L"Open this folder in Explorer"};
    for (int item = 100; item < 196; ++item) {
        std::wstring name = L"Item " + std::to_wstring(item) + L".txt";
        std::ofstream(folder / name) << item;
        expected.push_back(std::move(name));
    }

    const auto process = Open(executable, L"--folder \"" + folder.wstring() + L"\" --id FolderLauncher.Test.LongMenu");
    const HWND popup = WaitForPopup(process, folder.filename().c_str());
    const HWND list = FindWindowExW(popup, nullptr, L"LISTBOX", nullptr);
    CheckRows(list, expected);

    RECT client{}, bounds{};
    MONITORINFO monitor{sizeof(monitor)};
    Require(GetClientRect(list, &client) && GetWindowRect(popup, &bounds)
        && GetMonitorInfoW(MonitorFromWindow(popup, MONITOR_DEFAULTTONEAREST), &monitor), "Could not check popup bounds");
    Require(bounds.left >= monitor.rcWork.left && bounds.top >= monitor.rcWork.top
        && bounds.right <= monitor.rcWork.right && bounds.bottom <= monitor.rcWork.bottom,
        "Long menu extended outside the monitor work area");
    const auto itemHeight = ListMessage(list, LB_GETITEMHEIGHT);
    Require(itemHeight > 0, "Invalid popup row height");
    const auto rows = client.bottom / itemHeight;
    const auto borders = bounds.bottom - bounds.top - client.bottom;
    const auto available = (monitor.rcWork.bottom - monitor.rcWork.top - borders) / itemHeight;
    Require(rows == std::min<LRESULT>(32, available), "Long menu did not display the expected number of rows");

    UINT wheelLines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &wheelLines, 0);
    const auto expectedStep = wheelLines == WHEEL_PAGESCROLL ? rows : std::min<LRESULT>(rows, 2LL * wheelLines);
    for (int half = 1; half <= 2; ++half) {
        ListMessage(list, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA / 2)));
        Require(ListMessage(list, LB_GETTOPINDEX) == expectedStep * half / 2, "Fractional wheel input did not scroll");
    }
    ListMessage(list, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA));
    Require(ListMessage(list, LB_GETTOPINDEX) == 0, "Wheel did not return to the start of the list");

    ListMessage(list, LB_SETCURSEL, rows - 1);
    ListMessage(list, WM_KEYDOWN, VK_DOWN);
    Require(ListMessage(list, LB_GETCURSEL) == rows && ListMessage(list, LB_GETTOPINDEX) == 1,
        "Down arrow did not scroll the next row into view");
    ListMessage(list, LB_SETCURSEL, 1);
    ListMessage(list, WM_KEYDOWN, VK_UP);
    Require(ListMessage(list, LB_GETCURSEL) == 0 && ListMessage(list, LB_GETTOPINDEX) == 0,
        "Up arrow did not scroll back to the first row");
    ListMessage(list, WM_KEYDOWN, VK_NEXT);
    Require(ListMessage(list, LB_GETCURSEL) > 0, "Page Down did not advance the selection");
    ListMessage(list, WM_KEYDOWN, VK_PRIOR);
    Require(ListMessage(list, LB_GETCURSEL) == 0, "Page Up did not return to the first row");
    ListMessage(list, WM_KEYDOWN, VK_END);
    Require(ListMessage(list, LB_GETCURSEL) == static_cast<LRESULT>(expected.size()) - 1,
        "End did not select the last row");
    ListMessage(list, WM_KEYDOWN, VK_HOME);
    Require(ListMessage(list, LB_GETCURSEL) == 0 && ListMessage(list, LB_GETTOPINDEX) == 0,
        "Home did not scroll to the first row");

    Type(list, L"i");
    Require(ListMessage(list, LB_GETCURSEL) == 1, "Single-letter search did not select the first match");
    Type(list, L"i");
    Require(ListMessage(list, LB_GETCURSEL) == 2, "Repeated letter did not cycle to the next match");
    Type(list, L"t");
    Sleep(600);
    Type(list, L"em 19");
    Require(ListMessage(list, LB_GETCURSEL) == 91, "Multi-character search did not narrow the selection");
    Sleep(600);
    Type(list, L"5");
    Require(ListMessage(list, LB_GETCURSEL) == 96, "Search reset before one second had elapsed since the last key");
    Require(ListMessage(list, LB_GETTOPINDEX) > 0, "The match did not scroll into view");
    Type(list, L"\b4");
    Require(ListMessage(list, LB_GETCURSEL) == 95, "Backspace did not allow correcting the search");
    Sleep(1100);
    Type(list, L"i");
    Require(ListMessage(list, LB_GETCURSEL) == 96, "The next key did not start a fresh search after one second");

    Key(list, 0, VK_ESCAPE);
    process.Wait();
    std::cout << "Long menu displayed " << rows << " rows within the work area. Wheel and keyboard scrolling passed.\n";
    std::cout << "Multi-character search, cycling, Backspace, scroll into view and the one-second reset passed.\n";
}

void Test()
{
    const fs::path executable = fs::absolute(L"release/FolderLauncher.exe");
    const fs::path root = fs::absolute(L"build") / (L"smoke-" + std::to_wstring(GetCurrentProcessId())
        + L"-" + std::to_wstring(GetTickCount64()));
    const auto alpha = root / L"Alpha Õhtu";
    const auto beta = root / L"Beta";
    const auto unavailable = root / L"Unavailable";
    const auto marker = root / L"shell-opened.txt";
    Require(SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str()), "Could not set the fixture icon location");
    fs::create_directories(alpha / L"Nested" / L"Deeper");
    fs::create_directories(alpha / L"Empty");
    fs::create_directories(beta);
    std::ofstream(alpha / L"Alpha 10.txt") << "10";
    std::ofstream(alpha / L"Alpha 2.txt") << "2";
    std::ofstream(alpha / L"Nested" / L"Deeper" / L"Tallinn õhtu 2.txt") << "Unicode";
    std::ofstream(beta / L"Beta marker.txt") << "Beta";
    WriteMarkerShortcut(alpha / L"Nested" / L"Deeper" / L"Õhtu marker.lnk", marker);

    std::set<std::wstring> identities;
    for (const auto& folder : {alpha, beta, unavailable}) {
        const auto shortcut = folder.wstring() + L".lnk";
        Open(executable, L"--create-shortcut \"" + folder.wstring() + L"\" \"" + shortcut + L"\"").Wait();
        Require(identities.insert(CheckLink(shortcut, executable, folder)).second, "Shortcuts shared AppUserModelID");
    }
    std::cout << "Shell links preserved three distinct AppUserModelIDs and their folder targets.\n" << std::flush;
    std::cout << "Shell desktop window visible to tests: " << (GetShellWindow() ? "yes" : "no") << '\n' << std::flush;

    constexpr wchar_t open[] = L"Open this folder in Explorer";
    const bool literal = SHRestricted(REST_NOSTRCMPLOGICAL) != 0;
    const auto alphaRows = literal
        ? std::vector<std::wstring>{open, L"Empty", L"Nested", L"Alpha 10.txt", L"Alpha 2.txt"}
        : std::vector<std::wstring>{open, L"Empty", L"Nested", L"Alpha 2.txt", L"Alpha 10.txt"};
    constexpr wchar_t shortcutName[] = L"Õhtu marker.lnk";
    constexpr wchar_t textName[] = L"Tallinn õhtu 2.txt";
    const bool markerFirst = literal ? CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE,
        shortcutName, -1, textName, -1, nullptr, nullptr, 0) == CSTR_LESS_THAN
        : StrCmpLogicalW(shortcutName, textName) < 0;
    for (int repeat = 0; repeat < 2; ++repeat) {
        const auto process = Open(alpha.wstring() + L".lnk");
        const auto main = FindWindowExW(WaitForPopup(process, L"Alpha Õhtu"), nullptr, L"LISTBOX", nullptr);
        CheckRows(main, alphaRows);
        if (repeat == 0) {
            Type(main, L"tall");
            Require(ListMessage(main, LB_GETCURSEL) == 0, "Search looked inside a closed subfolder");
            Key(main, 1, VK_RIGHT);
            const auto emptyWindow = WaitForPopup(process, L"Empty");
            const auto empty = FindWindowExW(emptyWindow, nullptr, L"LISTBOX", nullptr);
            CheckRows(empty, {open, L"This folder is empty"});
            Key(empty, 0, VK_ESCAPE);
            for (int attempt = 0; attempt < 100 && IsWindow(emptyWindow); ++attempt) Sleep(20);
            Require(!IsWindow(emptyWindow), "Escape did not close the submenu");
            Click(main, 2);
            const auto nested = FindWindowExW(WaitForPopup(process, L"Nested"), nullptr, L"LISTBOX", nullptr);
            CheckRows(nested, {open, L"Deeper"});
            Type(nested, L"dee");
            Require(ListMessage(nested, LB_GETCURSEL) == 1, "Search did not select a subfolder in the current menu");
            PostMessageW(nested, WM_KEYDOWN, VK_RETURN, 0);
            const auto deeper = FindWindowExW(WaitForPopup(process, L"Deeper"), nullptr, L"LISTBOX", nullptr);
            CheckRows(deeper, {open, markerFirst ? shortcutName : textName, markerFirst ? textName : shortcutName});
            Type(deeper, L"õhtu mar");
            Require(ListMessage(deeper, LB_GETCURSEL) == (markerFirst ? 1 : 2),
                "The submenu did not start a new case-insensitive Unicode search");
            PostMessageW(deeper, WM_KEYDOWN, VK_RETURN, 0);
        } else {
            Key(main, 0, VK_ESCAPE);
        }
        process.Wait();

        const auto other = Open(beta.wstring() + L".lnk");
        const auto betaList = FindWindowExW(WaitForPopup(other, L"Beta"), nullptr, L"LISTBOX", nullptr);
        CheckRows(betaList, {open, L"Beta marker.txt"});
        Key(betaList, 0, VK_ESCAPE);
        other.Wait();
    }
    for (int attempt = 0; attempt < 100 && !fs::exists(marker); ++attempt) Sleep(25);
    Require(fs::exists(marker), "Unicode shortcut did not invoke its normal shell action");

    const auto missing = Open(unavailable.wstring() + L".lnk");
    const auto missingList = FindWindowExW(WaitForPopup(missing, L"Unavailable"), nullptr, L"LISTBOX", nullptr);
    CheckRows(missingList, {open, L"This folder is unavailable"});
    Key(missingList, 0, VK_ESCAPE);
    missing.Wait();
    CheckLongMenu(executable, root / L"Long Menu");
    std::cout << "Two launches of each shortcut, natural sort, two submenu levels, empty and missing folders,\n"
                 "Unicode filenames, default shortcut action, Escape, tool window styles and process exit passed.\n";
}
}

int wmain(int count, wchar_t** args)
{
    if (count == 3 && std::wstring(args[1]) == L"--marker") {
        std::ofstream marker{fs::path(args[2])};
        marker << "Opened by the Windows shell";
        return marker ? 0 : 1;
    }
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) return 1;
    int result = 0;
    try {
        const std::wstring mode = count == 3 ? args[1] : L"";
        if (mode == L"--denied-folder") CheckDeniedFolder(args[2]);
        else if (mode == L"--stalled-network") CheckNetworkStall(args[2]);
        else Test();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    CoUninitialize();
    return result;
}
