#pragma once

#include <shobjidl.h>
#include "resource.h"

// Owned by the render window's UI thread, including during window recreation.
class PresetTaskbar
{
public:
    enum Command { Previous = 0x5200, ToggleLock, Reload, Next };

    void Reset() { window_ = nullptr; }

    void Attach(HWND window, bool locked)
    {
        Reset();
        TaskbarSession session;
        if (!session.list)
            return;

        THUMBBUTTON buttons[] = {
            Button(window, Previous, IDI_PRESET_PREVIOUS, L"Previous preset"),
            LockButton(window, locked),
            Button(window, Reload, IDI_PRESET_RELOAD, L"Reload preset"),
            Button(window, Next, IDI_PRESET_NEXT, L"Next preset")
        };
        if (FAILED(session.list->ThumbBarAddButtons(window, ARRAYSIZE(buttons), buttons)))
            return;
        window_ = window;
        locked_ = locked;
    }

    bool Attached(HWND window) const { return window_ == window; }

    void SyncLock(bool locked)
    {
        if (window_ && locked != locked_)
        {
            auto button = LockButton(window_, locked);
            TaskbarSession session;
            if (session.list)
                session.list->ThumbBarUpdateButtons(window_, 1, &button);
            // Avoid retrying every frame if Explorer is restarting.
            locked_ = locked;
        }
    }

private:
    static THUMBBUTTON Button(HWND window, UINT command, int resource, const wchar_t* tip)
    {
        THUMBBUTTON button{};
        button.dwMask = THB_ICON | THB_TOOLTIP | THB_FLAGS;
        button.iId = command;
        button.dwFlags = THBF_ENABLED;
        auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(window, GWLP_HINSTANCE));
        // LR_SHARED icons belong to the module and survive Explorer restarts.
        button.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(resource),
            IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        lstrcpynW(button.szTip, tip, ARRAYSIZE(button.szTip));
        return button;
    }

    static THUMBBUTTON LockButton(HWND window, bool locked)
    {
        return Button(window, ToggleLock, locked ? IDI_PRESET_LOCKED : IDI_PRESET_UNLOCKED,
                      locked ? L"Unlock preset" : L"Lock preset");
    }

    // Keep COM scoped to shell calls so other render-thread clients may choose
    // their own apartment when loading media and camera devices.
    struct TaskbarSession
    {
        HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ITaskbarList3* list = nullptr;

        TaskbarSession()
        {
            if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE)
                return;
            if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                           IID_PPV_ARGS(&list))) && FAILED(list->HrInit()))
            {
                list->Release();
                list = nullptr;
            }
        }
        ~TaskbarSession()
        {
            if (list) list->Release();
            if (SUCCEEDED(apartment)) CoUninitialize();
        }
        TaskbarSession(const TaskbarSession&) = delete;
        TaskbarSession& operator=(const TaskbarSession&) = delete;
    };
    HWND window_ = nullptr;
    bool locked_ = false;
};
