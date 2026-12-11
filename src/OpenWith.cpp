#include "Launcher.h"
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace launcher {
namespace {
HRESULT BrowseAndOpen(const std::wstring& path)
{
    ComPtr<IFileOpenDialog> dialog;
    HRESULT error = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(error)) return error;
    const COMDLG_FILTERSPEC programs[] = {{L"Applications", L"*.exe"}};
    if (FAILED(error = dialog->SetFileTypes(1, programs))) return error;
    if (FAILED(error = dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST))) return error;
    dialog->SetTitle(L"Choose an application");
    dialog->SetOkButtonLabel(L"Open with this app");
    if (FAILED(error = dialog->Show(nullptr))) return error;
    ComPtr<IShellItem> program;
    if (FAILED(error = dialog->GetResult(&program))) return error;
    PWSTR executable = nullptr;
    if (FAILED(error = program->GetDisplayName(SIGDN_FILESYSPATH, &executable))) return error;
    const std::wstring parameters = L"\"" + path + L"\"";
    SHELLEXECUTEINFOW action{sizeof(action)};
    action.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    action.lpFile = executable;
    action.lpParameters = parameters.c_str();
    action.nShow = SW_SHOWNORMAL;
    error = ShellExecuteExW(&action) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    CoTaskMemFree(executable);
    return error;
}

struct AppChoice {
    std::wstring label;
    ComPtr<IAssocHandler> handler;
};
}

HRESULT OpenWith(const std::wstring& path)
{
    std::vector<AppChoice> apps;
    ComPtr<IEnumAssocHandlers> enumeration;
    const wchar_t* extension = PathFindExtensionW(path.c_str());
    if (*extension && SUCCEEDED(SHAssocEnumHandlers(extension, ASSOC_FILTER_RECOMMENDED, &enumeration))) {
        ComPtr<IAssocHandler> handler;
        ULONG fetched = 0;
        while (enumeration->Next(1, handler.ReleaseAndGetAddressOf(), &fetched) == S_OK) {
            PWSTR name = nullptr;
            if (FAILED(handler->GetUIName(&name)) || !name) continue;
            std::wstring label(name);
            CoTaskMemFree(name);
            if (!label.empty() && std::none_of(apps.begin(), apps.end(), [&label](const auto& app) {
                return app.label == label;
            })) {
                apps.push_back({std::move(label), std::move(handler)});
            }
        }
    }

    constexpr int BrowseButton = 100;
    constexpr int FirstAppButton = BrowseButton + 1;
    std::vector<TASKDIALOG_BUTTON> buttons;
    for (size_t i = 0; i < apps.size(); ++i) {
        buttons.push_back({FirstAppButton + static_cast<int>(i), apps[i].label.c_str()});
    }
    buttons.push_back({BrowseButton, L"Browse for an application…"});

    const std::wstring name = FolderName(path);
    TASKDIALOGCONFIG dialog{sizeof(dialog)};
    dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    dialog.pszWindowTitle = L"Open with";
    dialog.pszMainInstruction = L"Choose an app to open this file";
    dialog.pszContent = name.c_str();
    dialog.cButtons = static_cast<UINT>(buttons.size());
    dialog.pButtons = buttons.data();
    int choice = IDCANCEL;
    HRESULT error = TaskDialogIndirect(&dialog, &choice, nullptr, nullptr);
    if (FAILED(error) || choice == IDCANCEL) return error;
    if (choice == BrowseButton) {
        error = BrowseAndOpen(path);
        return error == HRESULT_FROM_WIN32(ERROR_CANCELLED) ? S_OK : error;
    }

    ComPtr<IShellItem> item;
    if (FAILED(error = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item)))) return error;
    ComPtr<IDataObject> data;
    if (FAILED(error = item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)))) return error;
    return apps[choice - FirstAppButton].handler->Invoke(data.Get());
}
}
