#include "Launcher.h"
#include "MenuIcons.h"
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <process.h>
#include <windowsx.h>
#include <algorithm>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

namespace launcher {
namespace {
constexpr wchar_t PopupClass[] = L"FolderLauncher.Popup";
constexpr UINT DirectoryReady = WM_APP + 1;
constexpr UINT CheckActivation = WM_APP + 2;
constexpr UINT Dismiss = WM_APP + 3;
constexpr UINT ActivateRow = WM_APP + 4;
constexpr int MenuRowHeight = 26;
constexpr int MaxVisibleRows = 32;
constexpr int MenuIconSize = 16;

enum class Kind { OpenFolder, Directory, File, Status };

struct Row {
    std::wstring name;
    Kind kind;
};

struct DirectoryResult {
    HWND receiver;
    UINT_PTR request;
    std::wstring path;
    std::vector<Row> entries;
};

std::wstring WithSeparator(const std::wstring& path)
{
    if (!path.empty() && (path.back() == L'\\' || path.back() == L'/')) return path;
    return path + L'\\';
}

const wchar_t* DirectoryError(DWORD error)
{
    switch (error) {
    case ERROR_ACCESS_DENIED:
    case ERROR_NETWORK_ACCESS_DENIED:
    case ERROR_LOGON_FAILURE:
        return L"Access denied";
    case ERROR_FILE_NOT_FOUND:
    case ERROR_NO_MORE_FILES:
        return L"This folder is empty";
    default:
        return L"This folder is unavailable";
    }
}

unsigned __stdcall ReadDirectory(void* argument)
{
    std::unique_ptr<DirectoryResult> result(static_cast<DirectoryResult*>(argument));
    const auto pattern = WithSeparator(result->path) + L"*";
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, 0);
    if (search == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND) {
            const DWORD attributes = GetFileAttributesW(result->path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) error = GetLastError() == ERROR_ACCESS_DENIED
                ? ERROR_ACCESS_DENIED : ERROR_PATH_NOT_FOUND;
            else if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) error = ERROR_DIRECTORY;
        }
        result->entries.push_back({DirectoryError(error), Kind::Status});
    } else {
        do {
            std::wstring name = data.cFileName;
            if (name == L"." || name == L"..") continue;
            const Kind kind = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? Kind::Directory : Kind::File;
            result->entries.push_back({std::move(name), kind});
        } while (FindNextFileW(search, &data));
        const DWORD error = GetLastError();
        FindClose(search);

        if (error != ERROR_NO_MORE_FILES) {
            result->entries.push_back({L"Some items could not be loaded", Kind::Status});
        }
        if (result->entries.empty()) {
            result->entries.push_back({L"This folder is empty", Kind::Status});
        }
        const bool literal = SHRestricted(REST_NOSTRCMPLOGICAL) != 0;
        std::sort(result->entries.begin(), result->entries.end(), [literal](const Row& a, const Row& b) {
            if (a.kind != b.kind) return a.kind < b.kind;
            const int order = literal ? CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE,
                a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr, 0) - CSTR_EQUAL
                : StrCmpLogicalW(a.name.c_str(), b.name.c_str());
            if (order != 0) return order < 0;
            return CompareStringOrdinal(a.name.c_str(), -1, b.name.c_str(), -1, FALSE) == CSTR_LESS_THAN;
        });
    }

    // The popup thread owns the result after posting. A closed submenu is identified by its retired request number.
    auto* delivered = result.release();
    if (!PostMessageW(delivered->receiver, DirectoryReady, 0, reinterpret_cast<LPARAM>(delivered))) {
        delete delivered;
    }
    return 0;
}

class Popup;

struct VisibleIcon {
    RowIcon image;
    bool complete = false;
};

struct Level {
    Popup& popup;
    std::wstring path;
    UINT_PTR request;
    HWND window = nullptr;
    HWND list = nullptr;
    HFONT font = nullptr;
    UINT dpi = USER_DEFAULT_SCREEN_DPI;
    int wheelRemainder = 0;
    int hoveredRow = LB_ERR;
    bool trackingMouse = false;
    RECT anchor{};
    std::vector<Row> rows{{L"Open this folder in Explorer", Kind::OpenFolder}, {L"Loading…", Kind::Status}};
    int iconTop = 0;
    std::vector<VisibleIcon> icons;

    Level(Popup& owner, std::wstring folder, UINT_PTR token)
        : popup(owner), path(std::move(folder)), request(token) {}

    ~Level()
    {
        if (window) DestroyWindow(window);
        if (font) DeleteObject(font);
    }

    int Scale(int value) const { return MulDiv(value, dpi, USER_DEFAULT_SCREEN_DPI); }
};

int ClickableRowAt(const Level& level, POINT point)
{
    const LRESULT hit = SendMessageW(level.list, LB_ITEMFROMPOINT, 0, MAKELPARAM(point.x, point.y));
    const int row = LOWORD(hit);
    RECT bounds{};
    if (HIWORD(hit) || static_cast<size_t>(row) >= level.rows.size() || level.rows[row].kind == Kind::Status ||
        SendMessageW(level.list, LB_GETITEMRECT, row, reinterpret_cast<LPARAM>(&bounds)) == LB_ERR ||
        !PtInRect(&bounds, point)) {
        return LB_ERR;
    }
    return row;
}

void SetHoveredRow(Level& level, int row)
{
    if (level.hoveredRow == row) return;
    const int selected = static_cast<int>(SendMessageW(level.list, LB_GETCURSEL, 0, 0));
    const int oldHighlight = level.hoveredRow == LB_ERR ? selected : level.hoveredRow;
    const int newHighlight = row == LB_ERR ? selected : row;
    level.hoveredRow = row;
    for (const int index : {oldHighlight, newHighlight}) {
        RECT bounds{};
        if (index != LB_ERR &&
            SendMessageW(level.list, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&bounds)) != LB_ERR) {
            InvalidateRect(level.list, &bounds, FALSE);
        }
    }
}

void RefreshHoveredRow(Level& level)
{
    if (!level.trackingMouse) return;
    POINT point{};
    const bool overList = GetCursorPos(&point) && WindowFromPoint(point) == level.list &&
        ScreenToClient(level.list, &point);
    SetHoveredRow(level, overList ? ClickableRowAt(level, point) : LB_ERR);
}

class Popup {
public:
    Popup(HINSTANCE instance, POINT point) : instance_(instance), point_(point) {}
    ~Popup() { Close(); }
    int Run(const std::wstring& folder);

private:
    HINSTANCE instance_;
    POINT point_;
    RECT work_{};
    std::vector<std::unique_ptr<Level>> levels_;
    UINT_PTR nextRequest_ = 0;
    HHOOK mouseHook_ = nullptr;
    UINT wheelLines_ = 3;
    bool closed_ = false;
    bool trackActivation_ = false;
    bool outsidePress_ = false;
    bool openFolder_ = false;
    std::wstring actionPath_;
    RowIcon folderIcon_;
    RowIcon fileIcon_;
    MenuIconLoader iconLoader_;
    static Popup* active_;

    bool AddLevel(const std::wstring& path, RECT anchor);
    void Read(Level& level);
    void Populate(Level& level, int selection);
    void Place(Level& level);
    void UpdateIconViewport(Level& level);
    void RequestVisibleIcons();
    void Scroll(Level& level, int delta);
    void Activate(Level& level, int index, bool directoriesOnly);
    void Back(Level& level);
    void CloseAfter(Level& level);
    void Close();
    bool OwnsWindow(HWND window) const;
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK ListProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
        UINT_PTR subclass, DWORD_PTR data);
    static LRESULT CALLBACK MouseProc(int code, WPARAM wParam, LPARAM lParam);
    void Draw(const Level& level, const DRAWITEMSTRUCT& item) const;
};

Popup* Popup::active_ = nullptr;

int Popup::Run(const std::wstring& folder)
{
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromPoint(point_, MONITOR_DEFAULTTONEAREST), &monitor)) return 1;
    work_ = monitor.rcWork;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &wheelLines_, 0);

    WNDCLASSEXW type{sizeof(type)};
    type.hInstance = instance_;
    type.lpfnWndProc = WindowProc;
    type.lpszClassName = PopupClass;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hbrBackground = GetSysColorBrush(COLOR_MENU);
    if (!RegisterClassExW(&type)) return 1;
    if (!AddLevel(folder, {point_.x, point_.y, point_.x, point_.y})) return 1;

    // WH_MOUSE_LL runs in this process and passes each event through. It also catches clicks on windows that do not activate.
    trackActivation_ = OwnsWindow(GetForegroundWindow());
    active_ = this;
    mouseHook_ = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, instance_, 0);
    MSG message{};
    BOOL status;
    while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    Close();

    if (actionPath_.empty()) return status < 0 ? 1 : 0;
    SHELLEXECUTEINFOW action{sizeof(action)};
    action.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    action.nShow = SW_SHOWNORMAL;
    PIDLIST_ABSOLUTE folderId = nullptr;
    HRESULT error = S_OK;
    if (openFolder_) {
        // Use the folder's shell ID so a same-named .lnk cannot be chosen during execution.
        SFGAOF attributes = 0;
        error = SHParseDisplayName(actionPath_.c_str(), nullptr, &folderId, SFGAO_FOLDER, &attributes);
        if (SUCCEEDED(error) && !(attributes & SFGAO_FOLDER)) error = HRESULT_FROM_WIN32(ERROR_DIRECTORY);
        action.fMask |= SEE_MASK_IDLIST;
        action.lpVerb = L"open";
        action.lpIDList = folderId;
    } else {
        action.lpFile = actionPath_.c_str();
    }
    if (SUCCEEDED(error) && !ShellExecuteExW(&action)) error = HRESULT_FROM_WIN32(GetLastError());
    CoTaskMemFree(folderId);
    if (FAILED(error)) {
        if (error != HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            ShowError(nullptr, L"Could not open " + actionPath_, error);
        }
        return 1;
    }
    return 0;
}

bool Popup::AddLevel(const std::wstring& path, RECT anchor)
{
    auto entry = std::make_unique<Level>(*this, path, ++nextRequest_);
    Level& level = *entry;
    level.anchor = anchor;
    HWND owner = levels_.empty() ? nullptr : levels_.back()->window;
    const auto title = FolderName(path) + L" — " + AppName;
    level.window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, PopupClass, title.c_str(),
        WS_POPUP | WS_BORDER | WS_CLIPCHILDREN, work_.left, work_.top, 1, 1, owner, nullptr, instance_, &level);
    if (!level.window) return false;

    level.dpi = GetDpiForWindow(level.window);
    if (!level.dpi) level.dpi = USER_DEFAULT_SCREEN_DPI;
    if (!owner) {
        const bool large = level.Scale(MenuIconSize) > 20;
        folderIcon_ = StockRowIcon(true, large);
        fileIcon_ = StockRowIcon(false, large);
    }
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, level.dpi)) {
        level.font = CreateFontIndirectW(&metrics.lfMenuFont);
    }

    level.list = CreateWindowExW(0, L"LISTBOX", nullptr,
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT,
        0, 0, 1, 1, level.window, reinterpret_cast<HMENU>(1), instance_, nullptr);
    if (!level.list || !SetWindowSubclass(level.list, ListProc, 1, reinterpret_cast<DWORD_PTR>(&level))) return false;
    if (level.font) SendMessageW(level.list, WM_SETFONT, reinterpret_cast<WPARAM>(level.font), FALSE);
    levels_.push_back(std::move(entry));
    Populate(level, 0);
    ShowWindow(level.window, SW_SHOW);
    if (!owner) SetForegroundWindow(level.window);
    SetFocus(level.list);
    Read(level);
    return true;
}

void Popup::Read(Level& level)
{
    auto* request = new DirectoryResult{levels_.front()->window, level.request, level.path, {}};
    const auto worker = _beginthreadex(nullptr, 0, ReadDirectory, request, 0, nullptr);
    if (worker) {
        CloseHandle(reinterpret_cast<HANDLE>(worker));
        return;
    }
    delete request;
    level.rows.back().name = L"Could not load this folder";
    Populate(level, 0);
}

void Popup::Populate(Level& level, int selection)
{
    const HWND list = level.list;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    SendMessageW(list, LB_INITSTORAGE, level.rows.size(), static_cast<LPARAM>(level.rows.size() * 48));
    for (const auto& row : level.rows) SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row.name.c_str()));
    SendMessageW(list, LB_SETCURSEL, selection, 0);
    Place(level);
    RefreshHoveredRow(level);
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
}

void Popup::Place(Level& level)
{
    const int workWidth = work_.right - work_.left;
    const int workHeight = work_.bottom - work_.top;
    const int borderX = GetSystemMetricsForDpi(SM_CXBORDER, level.dpi);
    const int borderY = GetSystemMetricsForDpi(SM_CYBORDER, level.dpi);
    const int width = std::min(workWidth, level.Scale(350));
    const int rowHeight = level.Scale(MenuRowHeight);
    const int maxRows = std::clamp((workHeight - 2 * borderY) / rowHeight, 1, MaxVisibleRows);
    const int height = std::min(workHeight,
        std::min(static_cast<int>(level.rows.size()), maxRows) * rowHeight + 2 * borderY);
    const auto& anchor = level.anchor;

    int x;
    int y;
    if (&level == levels_.front().get()) {
        x = point_.x - width / 2;
        y = point_.y - height;
        if (point_.y >= work_.bottom) y = work_.bottom - height;
        else if (point_.y <= work_.top || y < work_.top) y = point_.y;
        if (point_.x <= work_.left || point_.x >= work_.right) y = point_.y - rowHeight / 2;
    } else {
        x = anchor.right - borderX;
        if (x + width > work_.right) x = anchor.left - width + borderX;
        y = anchor.top - borderY;
    }
    x = std::clamp<int>(x, work_.left, work_.right - width);
    y = std::clamp<int>(y, work_.top, work_.bottom - height);
    SetWindowPos(level.window, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

void Popup::UpdateIconViewport(Level& level)
{
    if (closed_ || levels_.empty()) return;
    RECT bounds{};
    GetClientRect(level.list, &bounds);
    const int height = level.Scale(MenuRowHeight);
    const int top = static_cast<int>(SendMessageW(level.list, LB_GETTOPINDEX, 0, 0));
    const int visible = std::min<int>((bounds.bottom + height - 1) / height, static_cast<int>(level.rows.size()) - top);
    if (visible <= 0 || (top == level.iconTop && static_cast<size_t>(visible) == level.icons.size())) return;

    std::vector<VisibleIcon> icons(visible);
    for (int row = 0; row < visible; ++row) {
        const int old = top + row - level.iconTop;
        if (old >= 0 && static_cast<size_t>(old) < level.icons.size()) icons[row] = std::move(level.icons[old]);
    }
    level.icons = std::move(icons);
    level.iconTop = top;
    RequestVisibleIcons();
}

void Popup::RequestVisibleIcons()
{
    std::vector<IconRequest> requests;
    for (auto entry = levels_.rbegin(); entry != levels_.rend(); ++entry) {
        const auto& level = **entry;
        const bool large = level.Scale(MenuIconSize) > 20;
        const auto base = WithSeparator(level.path);
        for (size_t slot = 0; slot < level.icons.size(); ++slot) {
            const int index = level.iconTop + static_cast<int>(slot);
            const Row& row = level.rows[index];
            if (!level.icons[slot].complete && (row.kind == Kind::File || row.kind == Kind::Directory)) {
                requests.push_back({level.request, index, base + row.name, row.kind == Kind::Directory, large});
            }
        }
    }
    iconLoader_.Request(levels_.front()->window, std::move(requests));
}

void Popup::Scroll(Level& level, int delta)
{
    const HWND list = level.list;
    RECT bounds{};
    GetClientRect(list, &bounds);
    const int page = std::max<int>(1, (bounds.bottom - bounds.top) / level.Scale(MenuRowHeight));
    const int last = std::max(0, static_cast<int>(level.rows.size()) - page);
    const int top = static_cast<int>(SendMessageW(list, LB_GETTOPINDEX, 0, 0));
    const int lines = wheelLines_ == WHEEL_PAGESCROLL ? page
        : std::min(static_cast<int>(std::min(wheelLines_, static_cast<UINT>(page))) * 2, page);

    // Keep fractional wheel input so smaller touchpad movements can still scroll a row.
    const int movement = level.wheelRemainder + delta * lines;
    level.wheelRemainder = movement % WHEEL_DELTA;
    const int next = std::clamp(top - movement / WHEEL_DELTA, 0, last);
    if (next != top) {
        CloseAfter(level);
        // Change the viewport with painting suspended so Windows does not
        // animate the list's first scroll. Let the next paint draw the new rows.
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LB_SETTOPINDEX, next, 0);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        RefreshHoveredRow(level);
        RedrawWindow(list, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME);
    }
}

void Popup::Activate(Level& level, int index, bool directoriesOnly)
{
    if (index < 0 || static_cast<size_t>(index) >= level.rows.size()) return;
    const auto& row = level.rows[index];
    if (row.kind == Kind::Directory) {
        RECT rowBounds{};
        if (SendMessageW(level.list, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&rowBounds)) == LB_ERR) return;
        MapWindowPoints(level.list, nullptr, reinterpret_cast<POINT*>(&rowBounds), 2);
        RECT parent{};
        GetWindowRect(level.window, &parent);
        rowBounds.left = parent.left;
        rowBounds.right = parent.right;
        CloseAfter(level);
        AddLevel(WithSeparator(level.path) + row.name, rowBounds);
    } else if (!directoriesOnly && row.kind != Kind::Status) {
        openFolder_ = row.kind == Kind::OpenFolder;
        actionPath_ = openFolder_ ? level.path : WithSeparator(level.path) + row.name;
        Close();
    }
}

void Popup::Back(Level& level)
{
    if (&level == levels_.front().get()) {
        Close();
    } else {
        auto parent = std::find_if(levels_.begin(), levels_.end(), [&level](const auto& entry) {
            return entry.get() == &level;
        });
        Level& previous = **std::prev(parent);
        CloseAfter(previous);
        SetActiveWindow(previous.window);
        SetFocus(previous.list);
    }
}

void Popup::CloseAfter(Level& level)
{
    if (levels_.back().get() == &level) return;
    while (levels_.back().get() != &level) levels_.pop_back();
    RequestVisibleIcons();
}

void Popup::Close()
{
    if (closed_) return;
    closed_ = true;
    if (mouseHook_) UnhookWindowsHookEx(mouseHook_);
    active_ = nullptr;
    iconLoader_.Stop();
    while (!levels_.empty()) levels_.pop_back();
    MSG pending{};
    while (PeekMessageW(&pending, nullptr, DirectoryReady, DirectoryReady, PM_REMOVE)) {
        delete reinterpret_cast<DirectoryResult*>(pending.lParam);
    }
    while (PeekMessageW(&pending, nullptr, RowIconReady, RowIconReady, PM_REMOVE)) {
        delete reinterpret_cast<IconResult*>(pending.lParam);
    }
    PostQuitMessage(0);
}

bool Popup::OwnsWindow(HWND window) const
{
    return std::any_of(levels_.begin(), levels_.end(), [window](const auto& level) {
        return level->window == window;
    });
}

void Popup::Draw(const Level& level, const DRAWITEMSTRUCT& item) const
{
    if (item.itemID >= level.rows.size()) return;
    const Row& row = level.rows[item.itemID];
    const bool disabled = row.kind == Kind::Status;
    const bool highlighted = !disabled && (level.hoveredRow == LB_ERR ? (item.itemState & ODS_SELECTED) != 0
        : item.itemID == static_cast<UINT>(level.hoveredRow));
    const int background = highlighted ? COLOR_HIGHLIGHT : COLOR_MENU;
    const int foreground = highlighted ? COLOR_HIGHLIGHTTEXT : disabled ? COLOR_GRAYTEXT : COLOR_MENUTEXT;

    FillRect(item.hDC, &item.rcItem, GetSysColorBrush(background));
    const HGDIOBJ oldFont = level.font ? SelectObject(item.hDC, level.font) : nullptr;
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, GetSysColor(foreground));
    RECT text = item.rcItem;
    if (!disabled) {
        const int slot = static_cast<int>(item.itemID) - level.iconTop;
        HICON icon = slot >= 0 && static_cast<size_t>(slot) < level.icons.size()
            ? level.icons[slot].image.get() : nullptr;
        if (!icon) icon = (row.kind == Kind::File ? fileIcon_ : folderIcon_).get();
        const int size = level.Scale(MenuIconSize);
        if (icon) DrawIconEx(item.hDC, text.left + level.Scale(10),
            text.top + (text.bottom - text.top - size) / 2, icon, size, size, 0, nullptr, DI_NORMAL);
    }
    text.left += level.Scale(34);
    text.right -= level.Scale(24);
    DrawTextW(item.hDC, row.name.c_str(), static_cast<int>(row.name.size()), &text,
        DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (row.kind == Kind::Directory) {
        const int right = item.rcItem.right - level.Scale(10);
        RECT chevron{right - level.Scale(12), item.rcItem.top, right, item.rcItem.bottom};
        DrawTextW(item.hDC, L"›", 1, &chevron, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
    }
    if (oldFont) SelectObject(item.hDC, oldFont);
}

LRESULT CALLBACK Popup::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* level = reinterpret_cast<Level*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!level) return DefWindowProcW(window, message, wParam, lParam);
    Popup& popup = level->popup;

    switch (message) {
    case WM_SIZE:
        if (level->list) MoveWindow(level->list, 0, 0, LOWORD(lParam), HIWORD(lParam), TRUE);
        return 0;
    case WM_MEASUREITEM:
        reinterpret_cast<MEASUREITEMSTRUCT*>(lParam)->itemHeight = level->Scale(MenuRowHeight);
        return TRUE;
    case WM_DRAWITEM:
        popup.Draw(*level, *reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_ACTIVATE:
        if (active_ == &popup && !popup.closed_) {
            if (LOWORD(wParam) != WA_INACTIVE) popup.trackActivation_ = true;
            else if (popup.trackActivation_ && !popup.outsidePress_) {
                PostMessageW(popup.levels_.front()->window, CheckActivation, 0, 0);
            }
        }
        break;
    case CheckActivation: {
        const HWND foreground = GetForegroundWindow();
        if (!popup.outsidePress_ && foreground && !popup.OwnsWindow(foreground)) popup.Close();
        return 0;
    }
    case ActivateRow:
        popup.Activate(*level, static_cast<int>(wParam), lParam != 0);
        return 0;
    case DirectoryReady: {
        const std::unique_ptr<DirectoryResult> result(reinterpret_cast<DirectoryResult*>(lParam));
        for (const auto& entry : popup.levels_) {
            if (entry->request != result->request) continue;
            const int selected = static_cast<int>(SendMessageW(entry->list, LB_GETCURSEL, 0, 0));
            entry->icons.clear();
            entry->rows.erase(entry->rows.begin() + 1, entry->rows.end());
            entry->rows.insert(entry->rows.end(), std::make_move_iterator(result->entries.begin()),
                std::make_move_iterator(result->entries.end()));
            popup.Populate(*entry, selected);
            break;
        }
        return 0;
    }
    case RowIconReady: {
        const std::unique_ptr<IconResult> result(reinterpret_cast<IconResult*>(lParam));
        for (const auto& entry : popup.levels_) {
            if (entry->request != result->level) continue;
            const int slot = result->row - entry->iconTop;
            if (slot < 0 || static_cast<size_t>(slot) >= entry->icons.size()) break;
            auto& current = entry->icons[slot];
            if (current.complete && !result->complete) break;
            current.complete = result->complete;
            if (result->icon && current.image != result->icon) {
                current.image = std::move(result->icon);
                RECT bounds{};
                if (SendMessageW(entry->list, LB_GETITEMRECT, result->row, reinterpret_cast<LPARAM>(&bounds)) != LB_ERR) {
                    InvalidateRect(entry->list, &bounds, FALSE);
                }
            }
            break;
        }
        return 0;
    }
    case WM_CLOSE:
    case WM_DISPLAYCHANGE:
    case Dismiss:
        popup.Close();
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK Popup::ListProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
    UINT_PTR subclass, DWORD_PTR data)
{
    auto& level = *reinterpret_cast<Level*>(data);
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, ListProc, subclass);
    }
    if (message == WM_MOUSEMOVE) {
        if (!level.trackingMouse) {
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window, 0};
            level.trackingMouse = TrackMouseEvent(&tracking) != FALSE;
        }
        SetHoveredRow(level, ClickableRowAt(level, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}));
    }
    if (message == WM_MOUSELEAVE) {
        level.trackingMouse = false;
        SetHoveredRow(level, LB_ERR);
    }
    if (message == WM_KEYDOWN) {
        SetHoveredRow(level, LB_ERR);
        switch (wParam) {
        case VK_ESCAPE:
            level.popup.Back(level);
            return 0;
        case VK_LEFT:
            if (&level != level.popup.levels_.front().get()) level.popup.Back(level);
            return 0;
        case VK_RIGHT:
        case VK_RETURN:
            PostMessageW(level.window, ActivateRow, SendMessageW(window, LB_GETCURSEL, 0, 0), wParam == VK_RIGHT);
            return 0;
        }
    }
    if (message == WM_LBUTTONUP) {
        const int index = ClickableRowAt(level, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        if (index != LB_ERR) {
            PostMessageW(level.window, ActivateRow, index, 0);
        }
    }
    if (message == WM_MOUSEWHEEL) {
        level.popup.Scroll(level, GET_WHEEL_DELTA_WPARAM(wParam));
        return 0;
    }
    if (message == WM_VSCROLL) {
        const auto command = LOWORD(wParam);
        const bool thumb = command == SB_THUMBTRACK || command == SB_THUMBPOSITION;
        // Keep native thumb tracking, then paint the new rows without the list animation.
        if (thumb) SendMessageW(window, WM_SETREDRAW, FALSE, 0);
        const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
        if (thumb) SendMessageW(window, WM_SETREDRAW, TRUE, 0);
        RefreshHoveredRow(level);
        if (thumb) RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        return result;
    }
    if (message == WM_PAINT) {
        const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
        level.popup.UpdateIconViewport(level);
        return result;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

LRESULT CALLBACK Popup::MouseProc(int code, WPARAM wParam, LPARAM lParam)
{
    if (code != HC_ACTION || !active_ || active_->levels_.empty()) {
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }
    const auto& levels = active_->levels_;
    switch (wParam) {
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN: {
        const POINT point = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam)->pt;
        active_->outsidePress_ = std::none_of(levels.begin(), levels.end(), [point](const auto& level) {
            RECT bounds{};
            return GetWindowRect(level->window, &bounds) && PtInRect(&bounds, point);
        });
        break;
    }
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
    case WM_XBUTTONUP:
        // Leave the destination window in charge of the complete click, including a click on another pin.
        if (active_->outsidePress_) PostMessageW(levels.front()->window, Dismiss, 0, 0);
        break;
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}
}

int RunPopup(HINSTANCE instance, const std::wstring& folder, POINT launchPoint)
{
    Popup menu(instance, launchPoint);
    return menu.Run(folder);
}
}
