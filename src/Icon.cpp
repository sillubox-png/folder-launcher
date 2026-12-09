#include "Launcher.h"
#include <icu.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <string_view>
#include <vector>

namespace launcher {
namespace {
constexpr std::array Sizes{16, 20, 24, 28, 30, 32, 36, 40, 42, 48, 64, 96, 128};

#pragma pack(push, 1)
struct IconHeader {
    WORD reserved = 0;
    WORD type = 1;
    WORD count = static_cast<WORD>(Sizes.size());
};

struct IconEntry {
    BYTE width;
    BYTE height;
    BYTE colors = 0;
    BYTE reserved = 0;
    WORD planes = 1;
    WORD bits = 32;
    DWORD length;
    DWORD offset;
};
#pragma pack(pop)

static_assert(sizeof(IconHeader) == 6 && sizeof(IconEntry) == 16);

struct Label {
    std::wstring_view first;
    std::wstring_view second;
};

HRESULT MakeLabel(const std::wstring& name, Label& label)
{
    UErrorCode status = U_ZERO_ERROR;
    UBreakIterator* characters = ubrk_open(UBRK_CHARACTER, nullptr,
        reinterpret_cast<const UChar*>(name.data()), static_cast<int32_t>(name.size()), &status);
    if (U_FAILURE(status)) return E_FAIL;

    std::array<int32_t, 6> ends{};
    size_t count = 0;
    while (count < ends.size()) {
        const int32_t end = ubrk_next(characters);
        if (end == UBRK_DONE) break;
        ends[count++] = end;
    }
    ubrk_close(characters);
    if (!count) return E_INVALIDARG;

    const std::wstring_view text(name.data(), ends[count - 1]);
    const size_t split = count > 3 ? ends[(count - 1) / 2] : text.size();
    label = {text.substr(0, split), text.substr(split)};
    return S_OK;
}

COLORREF FolderColor(const std::wstring& folder)
{
    constexpr std::array colors{RGB(255, 207, 100), RGB(138, 220, 247), RGB(173, 228, 146),
        RGB(216, 189, 255), RGB(255, 179, 194), RGB(119, 227, 197), RGB(255, 182, 134)};
    UINT32 hash = 2166136261u;
    for (wchar_t character : folder) {
        hash ^= character;
        hash *= 16777619u;
    }
    return colors[hash % colors.size()];
}

bool Fits(HDC dc, std::wstring_view text, int width)
{
    if (text.empty()) return true;
    SIZE measured{};
    return GetTextExtentPoint32W(dc, text.data(), static_cast<int>(text.size()), &measured)
        && measured.cx <= width;
}

void DrawLabel(HDC dc, Label label, int size, int top)
{
    const int inset = std::max(1, size / 16);
    const int bottom = size - 1;
    const int lineHeight = label.second.empty() ? bottom - top : (bottom - top) / 2;
    const int width = size - inset * 2;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(18, 30, 48));

    for (int height = lineHeight + 1; height > 0; --height) {
        HFONT font = CreateFontW(-height, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        if (!font) continue;
        const HGDIOBJ oldFont = SelectObject(dc, font);
        const bool fits = Fits(dc, label.first, width) && Fits(dc, label.second, width);
        if (fits) {
            const UINT format = DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX;
            RECT line{inset, top, size - inset, top + lineHeight};
            DrawTextW(dc, label.first.data(), static_cast<int>(label.first.size()), &line, format);
            if (!label.second.empty()) {
                line.top = line.bottom;
                line.bottom = bottom;
                DrawTextW(dc, label.second.data(), static_cast<int>(label.second.size()), &line, format);
            }
        }
        SelectObject(dc, oldFont);
        DeleteObject(font);
        if (fits) break;
    }
}

template<typename T>
void Append(std::vector<BYTE>& data, const T& value)
{
    const auto* bytes = reinterpret_cast<const BYTE*>(&value);
    data.insert(data.end(), bytes, bytes + sizeof(value));
}

DWORD MaskStride(int size)
{
    return static_cast<DWORD>(((size + 31) / 32) * 4);
}

bool AddImage(std::vector<BYTE>& ico, Label label, COLORREF color, int size)
{
    BITMAPINFO bitmap{};
    auto& header = bitmap.bmiHeader;
    header.biSize = sizeof(header);
    header.biWidth = size;
    header.biHeight = size;
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;

    void* buffer = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP image = CreateDIBSection(dc, &bitmap, DIB_RGB_COLORS, &buffer, nullptr, 0);
    if (!dc || !image) {
        if (image) DeleteObject(image);
        if (dc) DeleteDC(dc);
        return false;
    }

    auto* pixels = static_cast<UINT32*>(buffer);
    std::fill_n(pixels, size * size, 0u);
    const HGDIOBJ oldImage = SelectObject(dc, image);
    SelectObject(dc, GetStockObject(DC_PEN));
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCPenColor(dc, RGB(51, 65, 81));
    SetDCBrushColor(dc, color);

    const int top = std::max(3, size / 5);
    const int radius = std::max(2, size / 7);
    RoundRect(dc, 0, 0, size * 5 / 9, top + radius, radius, radius);
    RoundRect(dc, 0, top, size, size, radius, radius);
    DrawLabel(dc, label, size, top + 1);
    GdiFlush();

    header.biHeight = size * 2;  // ICO DIB height includes the AND mask.
    Append(ico, header);
    std::vector<BYTE> mask(MaskStride(size) * size);
    for (int row = 0; row < size; ++row) {
        for (int column = 0; column < size; ++column) {
            auto& pixel = pixels[row * size + column];
            if (pixel & 0x00ffffff) pixel |= 0xff000000;
            else mask[row * MaskStride(size) + column / 8] |= static_cast<BYTE>(0x80 >> (column % 8));
        }
    }
    const auto* bytes = reinterpret_cast<const BYTE*>(pixels);
    ico.insert(ico.end(), bytes, bytes + size * size * 4);
    ico.insert(ico.end(), mask.begin(), mask.end());

    SelectObject(dc, oldImage);
    DeleteObject(image);
    DeleteDC(dc);
    return true;
}
}

HRESULT CreateFolderIcon(const std::wstring& folder, const std::wstring& iconId, std::wstring& iconPath)
{
    const auto name = FolderName(folder);
    Label label;
    const HRESULT labeled = MakeLabel(name, label);
    if (FAILED(labeled)) return labeled;

    std::vector<BYTE> ico;
    Append(ico, IconHeader{});
    DWORD offset = sizeof(IconHeader) + sizeof(IconEntry) * static_cast<DWORD>(Sizes.size());
    for (const int size : Sizes) {
        const DWORD length = sizeof(BITMAPINFOHEADER) + size * (size * 4 + MaskStride(size));
        const auto side = static_cast<BYTE>(size);
        Append(ico, IconEntry{side, side, 0, 0, 1, 32, length, offset});
        offset += length;
    }
    ico.reserve(offset);
    const COLORREF color = FolderColor(folder);
    for (const int size : Sizes) {
        if (!AddImage(ico, label, color, size)) return E_OUTOFMEMORY;
    }

    std::wstring appData(32768, L'\0');
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", appData.data(), static_cast<DWORD>(appData.size()));
    if (!length || length >= appData.size()) return HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);
    appData.resize(length);
    const auto directory = std::filesystem::path(appData) / L"FolderLauncher" / L"Icons";
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return HRESULT_FROM_WIN32(error.value());

    iconPath = (directory / (iconId + L".ico")).wstring();
    const HANDLE file = CreateFileW(iconPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());

    DWORD written = 0;
    const DWORD size = static_cast<DWORD>(ico.size());
    const BOOL success = WriteFile(file, ico.data(), size, &written, nullptr);
    const DWORD writeError = !success ? GetLastError() : written == size ? ERROR_SUCCESS : ERROR_WRITE_FAULT;
    CloseHandle(file);
    if (writeError != ERROR_SUCCESS) DeleteFileW(iconPath.c_str());
    return HRESULT_FROM_WIN32(writeError);
}
}
