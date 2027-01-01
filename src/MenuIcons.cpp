#include "MenuIcons.h"
#include <shellapi.h>
#include <shlwapi.h>
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>

namespace launcher {
namespace {
RowIcon Own(HICON icon)
{
    return icon ? RowIcon(icon, DestroyIcon) : RowIcon{};
}

RowIcon ReadShellIcon(const std::wstring& name, UINT flags, bool large)
{
    SHFILEINFOW info{};
    if (!SHGetFileInfoW(name.c_str(), FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
        SHGFI_ICON | flags | (large ? SHGFI_LARGEICON : SHGFI_SMALLICON))) {
        return {};
    }
    return Own(info.hIcon);
}

}

RowIcon StockRowIcon(bool folder, bool large)
{
    SHSTOCKICONINFO info{sizeof(info)};
    if (FAILED(SHGetStockIconInfo(folder ? SIID_FOLDER : SIID_DOCNOASSOC,
        SHGSI_ICON | (large ? SHGSI_LARGEICON : SHGSI_SMALLICON), &info))) {
        return {};
    }
    return Own(info.hIcon);
}

struct MenuIconLoader::State {
    struct Job {
        HWND receiver;
        std::vector<IconRequest> items;
        std::vector<const IconRequest*> localItems;
        std::atomic_size_t next = 0;
        std::atomic_bool canceled = false;

        Job(HWND owner, std::vector<IconRequest> requests) : receiver(owner), items(std::move(requests)) {}
    };

    std::mutex mutex;
    std::condition_variable changed;
    std::shared_ptr<Job> pending;
    std::shared_ptr<Job> active;
    std::shared_ptr<Job> forSecondWorker;
    bool stopped = false;

    void Run()
    {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (FAILED(initialized)) return;

        std::unordered_map<std::wstring, RowIcon> fileTypes;
        std::array<UINT, 26> driveTypes{};
        for (;;) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock lock(mutex);
                changed.wait(lock, [this] { return stopped || pending; });
                if (stopped) break;
                job = std::exchange(pending, nullptr);
                active = job;
            }

            // Resolve type icons first, using only the extension. One slow custom icon
            // should not delay the standard icons for the rest of the menu.
            for (const auto& item : job->items) {
                if (job->canceled) break;
                if (item.folder) continue;
                const wchar_t* extension = PathFindExtensionW(item.path.c_str());
                std::wstring key = (item.large ? L"L" : L"S") + std::wstring(extension);
                if (fileTypes.size() >= 64) fileTypes.clear();
                auto [entry, inserted] = fileTypes.try_emplace(std::move(key));
                if (inserted) entry->second = ReadShellIcon(extension, SHGFI_USEFILEATTRIBUTES, item.large);
                if (entry->second) Publish(*job, item, entry->second, false);
            }
            for (const auto& item : job->items) {
                if (job->canceled) break;
                const int drive = PathGetDriveNumberW(item.path.c_str());
                bool local = false;
                if (drive >= 0) {
                    if (!driveTypes[drive]) {
                        const wchar_t root[]{static_cast<wchar_t>(L'A' + drive), L':', L'\\', L'\0'};
                        driveTypes[drive] = GetDriveTypeW(root);
                    }
                    // Use file-type icons for UNC paths and mapped network shares.
                    local = driveTypes[drive] == DRIVE_FIXED || driveTypes[drive] == DRIVE_REMOVABLE ||
                        driveTypes[drive] == DRIVE_CDROM || driveTypes[drive] == DRIVE_RAMDISK;
                }
                if (local) job->localItems.push_back(&item);
                else Publish(*job, item, {}, true);
            }
            if (job->localItems.size() > 1) {
                std::lock_guard lock(mutex);
                if (!job->canceled) {
                    forSecondWorker = job;
                    changed.notify_all();
                }
            }
            Extract(*job);
        }
        CoUninitialize();
    }

    void RunSecondWorker()
    {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (FAILED(initialized)) return;
        for (;;) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock lock(mutex);
                changed.wait(lock, [this] { return stopped || forSecondWorker; });
                if (stopped) break;
                job = std::exchange(forSecondWorker, nullptr);
            }
            Extract(*job);
        }
        CoUninitialize();
    }

    void Extract(Job& job)
    {
        while (!job.canceled) {
            const size_t index = job.next.fetch_add(1, std::memory_order_relaxed);
            if (index >= job.localItems.size()) break;
            const auto& item = *job.localItems[index];
            Publish(job, item, ReadShellIcon(item.path, 0, item.large), true);
        }
    }

    void Publish(const Job& job, const IconRequest& item, RowIcon icon, bool complete)
    {
        auto result = std::make_unique<IconResult>(IconResult{item.level, item.row, std::move(icon), complete});
        std::lock_guard lock(mutex);
        if (!job.canceled && PostMessageW(job.receiver, RowIconReady, 0, reinterpret_cast<LPARAM>(result.get()))) {
            result.release();
        }
    }
};

MenuIconLoader::~MenuIconLoader()
{
    Stop();
}

void MenuIconLoader::Request(HWND receiver, std::vector<IconRequest> items)
{
    if (!state_) {
        if (items.empty()) return;
        auto state = std::make_shared<State>();
        try {
            std::thread([state] { state->Run(); }).detach();
        } catch (const std::system_error&) {
            return;
        }
        try {
            std::thread([state] { state->RunSecondWorker(); }).detach();
        } catch (const std::system_error&) {
            // The first worker can complete all lookups on its own.
        }
        state_ = std::move(state);
    }
    {
        std::lock_guard lock(state_->mutex);
        if (state_->active) state_->active->canceled = true;
        state_->forSecondWorker.reset();
        state_->pending = items.empty() ? nullptr : std::make_shared<State::Job>(receiver, std::move(items));
    }
    state_->changed.notify_all();
}

void MenuIconLoader::Stop()
{
    if (!state_) return;
    {
        std::lock_guard lock(state_->mutex);
        state_->stopped = true;
        state_->pending.reset();
        state_->forSecondWorker.reset();
        if (state_->active) state_->active->canceled = true;
    }
    state_->changed.notify_all();
    state_.reset();
}
}
