#include "Launcher.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace launcher {
namespace {
HRESULT PickFolder(std::wstring& folder)
{
    ComPtr<IFileOpenDialog> dialog;
    HRESULT result = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(result)) return result;
    DWORD options = 0;
    if (FAILED(result = dialog->GetOptions(&options))) return result;
    if (FAILED(result = dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM))) return result;
    dialog->SetTitle(L"Choose a folder for the launcher");
    if (FAILED(result = dialog->Show(nullptr))) return result;
    ComPtr<IShellItem> item;
    if (FAILED(result = dialog->GetResult(&item))) return result;
    PWSTR path = nullptr;
    if (FAILED(result = item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return result;
    folder = path;
    CoTaskMemFree(path);
    return S_OK;
}

HRESULT PickShortcutLocation(const std::wstring& folder, std::wstring& shortcut)
{
    ComPtr<IFileSaveDialog> dialog;
    HRESULT result = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(result)) return result;
    DWORD options = 0;
    if (FAILED(result = dialog->GetOptions(&options))) return result;
    if (FAILED(result = dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NODEREFERENCELINKS))) return result;
    const COMDLG_FILTERSPEC types[] = {{L"Launcher shortcut", L"*.lnk"}};
    dialog->SetFileTypes(1, types);
    dialog->SetDefaultExtension(L"lnk");
    dialog->SetFileName((FolderName(folder) + L".lnk").c_str());
    dialog->SetTitle(L"Save the launcher shortcut");

    PWSTR localAppData = nullptr;
    result = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &localAppData);
    if (FAILED(result)) return result;
    const std::wstring shortcutFolder = std::wstring(localAppData) + L"\\FolderLauncher";
    CoTaskMemFree(localAppData);
    const int created = SHCreateDirectoryExW(nullptr, shortcutFolder.c_str(), nullptr);
    if (created != ERROR_SUCCESS && created != ERROR_ALREADY_EXISTS && created != ERROR_FILE_EXISTS) {
        return HRESULT_FROM_WIN32(created);
    }

    ComPtr<IShellItem> location;
    result = SHCreateItemFromParsingName(shortcutFolder.c_str(), nullptr, IID_PPV_ARGS(&location));
    if (FAILED(result)) return result;
    if (FAILED(result = dialog->SetFolder(location.Get()))) return result;
    if (FAILED(result = dialog->Show(nullptr))) return result;
    ComPtr<IShellItem> item;
    if (FAILED(result = dialog->GetResult(&item))) return result;
    PWSTR path = nullptr;
    if (FAILED(result = item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return result;
    shortcut = path;
    CoTaskMemFree(path);
    return S_OK;
}

int RunSetup()
{
    std::wstring folder;
    std::wstring shortcut;
    HRESULT result = PickFolder(folder);
    if (SUCCEEDED(result)) result = PickShortcutLocation(folder, shortcut);
    if (SUCCEEDED(result)) result = CreateShortcut(folder, shortcut);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return 0;
    if (FAILED(result)) {
        ShowError(nullptr, L"Could not create the launcher shortcut.", result);
        return 1;
    }
    SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, shortcut.c_str(), nullptr);
    const auto message = L"Shortcut saved to\n" + shortcut +
        L"\n\nIn File Explorer, right-click the shortcut and choose Show more options > Pin to taskbar.";
    MessageBoxW(nullptr, message.c_str(), AppName, MB_OK | MB_ICONINFORMATION);
    return 0;
}

int Run(HINSTANCE instance, int count, wchar_t** args, POINT launchPoint)
{
    if (count == 1) return RunSetup();
    if (count == 4 && std::wstring(args[1]) == L"--create-shortcut") {
        return SUCCEEDED(CreateShortcut(args[2], args[3])) ? 0 : 1;
    }
    if (count == 5 && std::wstring(args[1]) == L"--folder" && std::wstring(args[3]) == L"--id") {
        if (FAILED(SetCurrentProcessExplicitAppUserModelID(args[4]))) return 1;
        return RunPopup(instance, args[2], launchPoint);
    }
    return 2;
}
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    POINT launchPoint{};
    GetCursorPos(&launchPoint);
    int count = 0;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return 1;
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const int result = SUCCEEDED(initialized) ? launcher::Run(instance, count, args, launchPoint) : 1;
    if (SUCCEEDED(initialized)) CoUninitialize();
    LocalFree(args);
    return result;
}
