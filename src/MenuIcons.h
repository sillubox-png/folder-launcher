#pragma once

#include "Launcher.h"
#include <memory>
#include <type_traits>
#include <vector>

namespace launcher {
using RowIcon = std::shared_ptr<std::remove_pointer_t<HICON>>;

constexpr UINT RowIconReady = WM_APP + 5;

struct IconRequest {
    UINT_PTR level;
    int row;
    std::wstring path;
    bool folder;
    bool large;
};

struct IconResult {
    UINT_PTR level;
    int row;
    RowIcon icon;
    bool complete;
};

RowIcon StockRowIcon(bool folder, bool large);

class MenuIconLoader {
public:
    ~MenuIconLoader();
    void Request(HWND receiver, std::vector<IconRequest> items);
    void Stop();

private:
    struct State;
    std::shared_ptr<State> state_;
};
}
