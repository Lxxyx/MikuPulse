#pragma once
#include <shellapi.h>
#include <atomic>
#include "Desktop.h"
#include <thread>
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

// 系统托盘在主线程处理菜单。USB 线程独立发送心跳，菜单打开时也不会中断。
namespace Tray {
constexpr UINT callback = WM_APP + 1, refresh = WM_APP + 2;
constexpr wchar_t windowClass[] = L"MikuPulse.Tray";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
enum Action { Open = 1, Reconnect, Startup, Quit, ResetPanel, FirstPreset = 100 };
enum State { Connecting, Online, Offline, Occupied, Resetting };
atomic<bool> resetRequested{false};
atomic<bool> editingStorage{false};
atomic<bool> reconnect{false}, stopping{false};
HWND window;
NOTIFYICONDATAW icon{};
State state = Connecting;

struct Choice {
    wstring name;
    string settings;
};
vector<Choice> choices;
wstring current;

wstring wide(const string& text) {
    int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
    wstring result(size, 0);
    MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), result.data(), size);
    return result;
}

// 设置窗口负责序列化预设，后台只需读取名称和已经编码好的显示参数。
void readChoices() {
    choices.clear();
    current.clear();
    ifstream active("active.txt"), catalog("tray.txt");
    string id, line;
    for (int i = 0; i < 9; ++i) active >> id;
    while (getline(catalog, line)) {
        auto split = line.find('\t');
        if (split == string::npos) continue;
        Choice item{wide(line.substr(0, split)), line.substr(split + 1)};
        if (!id.empty() && item.settings.find(" tray " + id + " ") != string::npos)
            current = item.name;
        choices.push_back(item);
    }
}

void updateIcon(DWORD operation = NIM_MODIFY) {
    const wchar_t* status = state == Occupied ? L"AIGO 正在运行" :
                            state == Resetting ? L"正在重置机箱长屏" :
                            state == Offline ? L"设备未连接" :
                            state == Connecting ? L"正在连接" :
                            L"已连接";
    wstring tip = wstring(L"MikuPulse · ") + status;
    if (!current.empty()) tip += L"\n" + current;
    string cooler;
    ifstream("atmos.status") >> cooler;
    if (cooler == "online") tip += L"\nATMOS II · 已连接";
    if (cooler == "offline") tip += L"\nATMOS II · 未连接";
    if (cooler == "busy") tip += L"\nATMOS II · 已被占用";
    wcsncpy_s(icon.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(operation, &icon);
}

bool startsAtLogin() {
    DWORD size = 0;
    return RegGetValueW(HKEY_CURRENT_USER, runKey, L"MikuPulse", RRF_RT_REG_SZ,
                        nullptr, nullptr, &size) == ERROR_SUCCESS;
}

void toggleStartup() {
    LSTATUS result;
    if (startsAtLogin()) {
        result = RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, L"MikuPulse");
    } else {
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        wstring command = L"\"" + wstring(path) + L"\"";
        result = RegSetKeyValueW(HKEY_CURRENT_USER, runKey, L"MikuPulse", REG_SZ,
                                 command.c_str(), (DWORD)((command.size() + 1) * sizeof(wchar_t)));
    }
    if (result != ERROR_SUCCESS)
        MessageBoxW(window, L"无法更改登录自启设置。", L"MikuPulse", MB_ICONWARNING);
}

void openEditor() {
    if (HWND editor = FindWindowW(nullptr, L"MikuPulse")) {
        if (IsIconic(editor)) ShowWindow(editor, SW_RESTORE);
        SetForegroundWindow(editor);
        return;
    }
    ifstream path("editor.txt");
    string line;
    getline(path, line);
    auto exe = wide(line);
    if (exe.empty() || (INT_PTR)ShellExecuteW(window, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32)
        MessageBoxW(window, L"请重新运行下载的 MikuPulse 程序，以更新设置窗口的路径。", L"MikuPulse", MB_ICONINFORMATION);
}

void selectPreset(string settings) {
    auto marker = settings.find(" tray ");
    if (marker == string::npos) return;
    settings.replace(marker + 1, 4, "tray" + to_string(GetTickCount64()));
    ofstream file("tray-active.tmp");
    file << settings;
    file.close();
    if (!file || !MoveFileExW(L"tray-active.tmp", L"active.txt", MOVEFILE_REPLACE_EXISTING))
        MessageBoxW(window, L"预设切换失败。", L"MikuPulse", MB_ICONWARNING);
}

void execute(UINT action) {
    if (action >= Desktop::Toggle && action <= Desktop::Size125) {
        Desktop::execute(action);
        return;
    }
    switch (action) {
    case Open: openEditor(); break;
    case Reconnect: reconnect = true; break;
    case ResetPanel:
        if (state == Online) resetRequested = true;
        break;
    case Startup: toggleStartup(); break;
    case Quit: DestroyWindow(window); break;
    default:
        if (action >= FirstPreset && action - FirstPreset < choices.size())
            selectPreset(choices[action - FirstPreset].settings);
    }
}

void showMenu() {
    readChoices();
    HMENU menu = CreatePopupMenu(), presets = CreatePopupMenu();
    for (UINT i = 0; i < choices.size(); ++i) {
        auto& name = choices[i].name;
        wstring label;
        for (auto c : name) {
            if (c == L'&') label += L'&';
            label += c;
        }
        AppendMenuW(presets, name == current ? MF_CHECKED : MF_STRING, FirstPreset + i, label.c_str());
    }
    AppendMenuW(menu, MF_STRING, Open, L"打开 MikuPulse");
    SetMenuDefaultItem(menu, Open, FALSE);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)presets, L"切换预设");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, Desktop::visible ? MF_CHECKED : MF_STRING, Desktop::Toggle, L"桌面看板");
    AppendMenuW(menu, MF_STRING, Reconnect, L"重新连接设备");
    AppendMenuW(menu, state == Online ? MF_STRING : MF_GRAYED, ResetPanel, L"重置长屏（恢复出厂）");
    AppendMenuW(menu, startsAtLogin() ? MF_CHECKED : MF_STRING, Startup, L"登录时自动启动");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, Quit, L"退出后台");
    POINT pt;
    GetCursorPos(&pt);
    // 将隐藏的菜单所属窗口移到鼠标所在显示器，匹配该屏的 DPI。
    SetWindowPos(window, nullptr, pt.x, pt.y, 1, 1, SWP_NOZORDER | SWP_NOACTIVATE);
    SetForegroundWindow(window);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, window, nullptr);
    PostMessageW(window, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT CALLBACK handle(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    static UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (msg == taskbarCreated) {
        updateIcon(NIM_ADD);
        return 0;
    }
    switch (msg) {
    case callback:
        if (l == WM_LBUTTONDBLCLK) openEditor();
        if (l == WM_RBUTTONUP || l == WM_CONTEXTMENU) showMenu();
        return 0;
    case WM_APP + 5:
        Desktop::configure(UINT(w), ULONGLONG(l));
        return 0;
    case WM_APP + 4:
        editingStorage = w != 0;
        return 0;
    case WM_APP + 3:
        readChoices();
        updateIcon();
        return 0;
    case refresh:
        state = (State)w;
        readChoices();
        updateIcon();
        return 0;
    case WM_COMMAND:
        execute(LOWORD(w));
        return 0;
    case WM_DESTROY:
        stopping = true;
        Shell_NotifyIconW(NIM_DELETE, &icon);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

int run(void (*display)()) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = handle;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = windowClass;
    RegisterClassW(&wc);
    window = CreateWindowW(windowClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);
    if (!window) return 11;
    icon.cbSize = sizeof(icon);
    icon.hWnd = window;
    icon.uID = 1;
    icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    icon.uCallbackMessage = callback;
    icon.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    readChoices();
    updateIcon(NIM_ADD);
    Desktop::start(wc.hInstance);
    thread worker(display);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    Desktop::stop();
    worker.join();
    return 0;
}
} // namespace Tray
