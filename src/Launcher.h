#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <string>

namespace launcher {
constexpr wchar_t AppName[] = L"Folder Launcher";
constexpr wchar_t AppIdPrefix[] = L"FolderLauncher.Folder.";

HRESULT CreateShortcut(const std::wstring& folder, const std::wstring& shortcut);
HRESULT CreateFolderIcon(const std::wstring& folder, const std::wstring& iconId, std::wstring& iconPath);
std::wstring FolderName(const std::wstring& path);
void ShowError(HWND owner, const std::wstring& message, HRESULT error);
int RunPopup(HINSTANCE instance, const std::wstring& folder, POINT launchPoint);
HRESULT OpenWith(const std::wstring& path);
}
