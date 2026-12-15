#pragma once
#include <chrono>
#include "Dial.h"
#include <cfgmgr32.h>
#pragma comment(lib, "cfgmgr32.lib")

// Cooler Master MasterLiquid Atmos II LCD，480 × 480。
// 参考 https://github.com/KastanEr/atmos-lcd/blob/main/PROTOCOL.md
// 只发送实时 JPEG，不写板载存储，不控制风扇和水泵。
namespace Atmos {
class Screen {
    HANDLE handle = INVALID_HANDLE_VALUE;
    int session = 0;

    bool open() {
        GUID guid;
        HidD_GetHidGuid(&guid);
        ULONG count = 0;
        if (CM_Get_Device_Interface_List_SizeW(&count, &guid, nullptr, 0) != CR_SUCCESS) return false;
        vector<wchar_t> paths(count);
        if (CM_Get_Device_Interface_ListW(&guid, nullptr, paths.data(), count, 0) != CR_SUCCESS)
            return false;
        for (auto p = paths.data(); *p; p += wcslen(p) + 1) {
            // MI_01 是鼠标接口。用特征报告再核对屏幕分辨率和分块大小。
            constexpr auto prefix = LR"(\\?\HID#VID_2516&PID_0222&MI_00#)";
            if (_wcsnicmp(p, prefix, wcslen(prefix)) != 0) continue;
            handle = CreateFileW(p, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (handle == INVALID_HANDLE_VALUE) continue;
            B caps[48] = {0x14}, enable[] = {2, 4};
            auto field = [&](int pos) { return caps[pos] + 256 * caps[pos + 1]; };
            if (HidD_GetFeature(handle, caps, sizeof(caps)) && field(10) == 480 && field(14) == 480 &&
                field(36) == 1000 && HidD_SetOutputReport(handle, enable, sizeof(enable))) return true;
            close();
        }
        return false;
    }

    bool request(const string& operation, const string& body, long long ms) {
        string text = operation + " 1\r\nSeqNumber=42\r\nDate=" + to_string(ms / 1000) +
                      "\r\nContentType=json\r\nContentLength=" + to_string(body.size()) + "\r\n\r\n" + body;
        int length = int(text.size()) + 5;
        B report[1024] = {0x1e, 0x5a, B(length >> 8), B(length)};
        memcpy(report + 4, text.data(), text.size());
        for (int i = 2; i < length - 1; i++) report[length - 1] += report[i];
        report[length] = 0x5a;
        return transferHid(handle, report, sizeof(report)) &&
               transferHid(handle, report, sizeof(report), true) &&
               report[0] == 0x20 && report[1] == 0x5a && !memcmp(report + 4, "1 200", 5);
    }

    static long long now() {
        using namespace chrono;
        return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    }

public:
    void close(bool restore = false) {
        if (handle == INVALID_HANDLE_VALUE) return;
        if (restore) request("POST realtimeDisplay", R"({"enable":false})", now());
        CloseHandle(handle);
        handle = INVALID_HANDLE_VALUE;
    }

    bool send(const vector<B>& jpeg) {
        if (handle == INVALID_HANDLE_VALUE && !open()) return false;
        auto ms = now();
        if (!request("STATE timestamp", "{\"timestamp\":" + to_string(ms) + "}", ms) ||
            !request("POST realtimeDisplay", R"({"enable":true})", ms)) return false;
        session = (session + 1) % 60;
        int count = (int(jpeg.size()) + 999) / 1000;
        for (int i = 0; i < count; ++i) {
            int n = min(1000, int(jpeg.size()) - i * 1000);
            B packet[1024] = {0x1f, 0x5c, B((n + 20) >> 8), B(n + 20), B(session),
                              B(count >> 8), B(count), B(i >> 8), B(i), 1};
            memcpy(packet + 24, jpeg.data() + i * 1000, n);
            if (!transferHid(handle, packet, sizeof(packet))) return false;
        }
        return true;
    }
};

// 编辑器只在应用设置时生成 JPEG。冷头 5 秒无保活会回到板载画面。
void run() {
    Screen screen;
    ProcessorSensors sensors;
    unique_ptr<Dial> dial;
    vector<B> jpeg;
    string loaded, previous;
    ULONGLONG due = 0;
    SYSTEMTIME painted{};
    while (!Tray::stopping) {
        string revision, state = "off";
        int enabled = 0, zoom = 0, angle = 0, mode = 0;
        ifstream config("atmos.txt");
        string image;
        config >> enabled >> revision >> zoom >> angle >> image >> mode;
        auto ids = readItems(config);
        config.close();
        bool needCpu = enabled && mode == 4 && any_of(ids.begin(), ids.end(), [](int item) {
            return item >= 17 && item <= 19;
        });
        bool desktopCpu = (Desktop::requested.load() & (7u << 16)) != 0;
        if (needCpu || desktopCpu) sensors.request(needCpu ? revision : "desktop");
        else sensors.close();
        if (desktopCpu) {
            Metrics cpu;
            sensors.read(cpu);
            for (int i = 0; i < 3; ++i) Desktop::processor[i] = cpu.processor[i];
        }
        // 时钟只在本地日期或分钟变化时绘制。其余时间复用同一帧保活。
        SYSTEMTIME now{};
        if (mode == 3) GetLocalTime(&now);
        bool minuteChanged = mode == 3 && (now.wMinute != painted.wMinute ||
            now.wHour != painted.wHour || now.wDay != painted.wDay ||
            now.wMonth != painted.wMonth || now.wYear != painted.wYear);
        if (!enabled || Tray::editingStorage) {
            dial.reset();
            screen.close(true);
            due = 0;
        } else if (revision != loaded || minuteChanged || GetTickCount64() >= due) {
            if (mode > 0) {
                if (!dial || revision != loaded || mode != 3 || minuteChanged || jpeg.empty()) {
                    if (!dial || revision != loaded) {
                        dial = make_unique<Dial>();
                        dial->loadWallpaper(image.find('+') != string::npos);
                    }
                    if (!dial->draw(mode, angle, false, jpeg, ids, &sensors)) jpeg.clear();
                    painted = now;
                    loaded = revision;
                }
            } else if (revision != loaded) {
                dial.reset();
                ifstream file("atmos.jpg", ios::binary);
                jpeg.assign(istreambuf_iterator<char>(file), istreambuf_iterator<char>());
                if (!jpeg.empty()) loaded = revision;
            }
            if (running(L"MasterCTRL.exe", L"CMAgent.exe") || running(L"AtmosCanvas.exe")) {
                screen.close();
                state = "busy";
            } else if (jpeg.empty() || !screen.send(jpeg)) {
                screen.close();
                state = "offline";
            } else {
                state = "online";
            }
            due = GetTickCount64() + (mode && mode != 3 && state == "online" ? 1000 : 3000);
        } else {
            Sleep(250);
            continue;
        }
        string status = state + " " + revision + " " + to_string(GetCurrentProcessId());
        if (previous != status) {
            ofstream("atmos.status") << status;
            previous = status;
            PostMessageW(Tray::window, WM_APP + 3, 0, 0);
        }
        Sleep(enabled ? 250 : 1000);
    }
    screen.close(true);
}
} // namespace Atmos
