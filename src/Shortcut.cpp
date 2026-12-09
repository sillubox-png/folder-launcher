#include "Launcher.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <wrl/client.h>
#include <array>

using Microsoft::WRL::ComPtr;

namespace launcher {
namespace {
std::wstring QuoteArgument(const std::wstring& value)
{
    std::wstring quoted = L"\"";
    size_t slashes = 0;
    for (wchar_t character : value) {
        if (character == L'\\') {
            ++slashes;
            continue;
        }
        quoted.append(character == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        slashes = 0;
        quoted += character;
    }
    quoted.append(2 * slashes, L'\\');
    return quoted + L'"';
}
}

HRESULT CreateShortcut(const std::wstring& folder, const std::wstring& shortcut)
{
    if (folder.empty() || shortcut.size() < 5 ||
        CompareStringOrdinal(shortcut.c_str() + shortcut.size() - 4, 4, L".lnk", 4, TRUE) != CSTR_EQUAL) {
        return E_INVALIDARG;
    }

    GUID identity{};
    HRESULT result = CoCreateGuid(&identity);
    if (FAILED(result)) return result;
    std::array<wchar_t, 39> guid{};
    StringFromGUID2(identity, guid.data(), static_cast<int>(guid.size()));
    const std::wstring iconId(guid.data() + 1, 36);
    const std::wstring appId = AppIdPrefix + iconId;
    const std::wstring arguments = L"--folder " + QuoteArgument(folder) + L" --id " + appId;

    std::wstring executable(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!length || length == executable.size()) return HRESULT_FROM_WIN32(GetLastError());
    executable.resize(length);

    ComPtr<IShellLinkW> link;
    result = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
    if (FAILED(result)) return result;
    if (FAILED(result = link->SetPath(executable.c_str()))) return result;
    if (FAILED(result = link->SetArguments(arguments.c_str()))) return result;
    if (FAILED(result = link->SetDescription(FolderName(folder).c_str()))) return result;

    ComPtr<IPropertyStore> properties;
    if (FAILED(result = link.As(&properties))) return result;
    PROPVARIANT value{};
    if (FAILED(result = InitPropVariantFromString(appId.c_str(), &value))) return result;
    result = properties->SetValue(PKEY_AppUserModel_ID, value);
    PropVariantClear(&value);
    if (FAILED(result)) return result;
    if (FAILED(result = properties->Commit())) return result;

    ComPtr<IPersistFile> file;
    if (FAILED(result = link.As(&file))) return result;

    std::wstring iconPath;
    if (FAILED(result = CreateFolderIcon(folder, iconId, iconPath))) return result;
    result = link->SetIconLocation(iconPath.c_str(), 0);
    if (SUCCEEDED(result)) result = file->Save(shortcut.c_str(), TRUE);
    if (FAILED(result)) DeleteFileW(iconPath.c_str());
    return result;
}

std::wstring FolderName(const std::wstring& path)
{
    const auto end = path.find_last_not_of(L"\\/");
    if (end == std::wstring::npos) return L"Folder";
    const auto start = path.find_last_of(L"\\/", end);
    std::wstring name = path.substr(start == std::wstring::npos ? 0 : start + 1, end - start);
    if (name.size() == 2 && name[1] == L':') name = name.substr(0, 1) + L" Drive";
    return name;
}

void ShowError(HWND owner, const std::wstring& message, HRESULT error)
{
    wchar_t* systemMessage = nullptr;
    const DWORD code = HRESULT_FACILITY(error) == FACILITY_WIN32 ? HRESULT_CODE(error) : static_cast<DWORD>(error);
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, reinterpret_cast<LPWSTR>(&systemMessage), 0, nullptr);
    std::wstring text = message;
    if (systemMessage) text += L"\n\n" + std::wstring(systemMessage);
    LocalFree(systemMessage);
    MessageBoxW(owner, text.c_str(), AppName, MB_OK | MB_ICONERROR);
}
}
