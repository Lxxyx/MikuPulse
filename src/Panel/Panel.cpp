// 大岚机箱屏入口。先看 run() 了解整体流程，再看下方各个 USB 函数。
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <tlhelp32.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cstdio>
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "hid.lib")
#include <objidl.h>
#include <gdiplus.h>

using namespace std;
using B = unsigned char;

HANDLE dev = INVALID_HANDLE_VALUE;
FILE* logfile;

void logmsg(string s) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(logfile, "%02u:%02u:%02u %s\n", t.wHour, t.wMinute, t.wSecond, s.c_str());
    fflush(logfile);
}

// 若原厂程序正在运行，就把屏幕交给它，避免两个程序轮流覆盖画面。
bool running(const wchar_t* name, const wchar_t* other = nullptr) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W p = {sizeof(p)};
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &p); ok; ok = Process32NextW(snap, &p)) {
        if (!wcsicmp(p.szExeFile, name) || (other && !wcsicmp(p.szExeFile, other))) {
            found = true;
        }
    }
    CloseHandle(snap);
    return found;
}

// 枚举 Windows HID 接口。先查设备编号，再核对产品名、用途和报告长度，只打开机箱屏。
bool connectLCD() {
    GUID g;
    HidD_GetHidGuid(&g);
    auto list = SetupDiGetClassDevsW(&g, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    SP_DEVICE_INTERFACE_DATA i = {sizeof(i)};
    for (int k = 0; SetupDiEnumDeviceInterfaces(list, nullptr, &g, k, &i); k++) {
        alignas(8) B buf[4096] = {};
        auto d = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)buf;
        d->cbSize = sizeof(*d);
        if (!SetupDiGetDeviceInterfaceDetailW(list, &i, d, sizeof(buf), nullptr, nullptr)) {
            continue;
        }
        if (!wcsstr(d->DevicePath, L"vid_1d6b&pid_0103")) {
            continue;
        }
        HANDLE h = CreateFileW(d->DevicePath, GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            continue;
        }
        wchar_t product[128] = {};
        PHIDP_PREPARSED_DATA pp;
        HIDP_CAPS c = {};
        if (HidD_GetPreparsedData(h, &pp)) {
            HidP_GetCaps(pp, &c);
            HidD_FreePreparsedData(pp);
        }
        if (HidD_GetProductString(h, product, sizeof(product)) &&
            !wcscmp(product, L"Aigo USB Device") && c.UsagePage == 0xff00 && c.Usage == 1 &&
            c.OutputReportByteLength == 1025 && c.InputReportByteLength == 1025) {
            dev = h;
            break;
        }
        CloseHandle(h);
    }
    SetupDiDestroyDeviceInfoList(list);
    return dev != INVALID_HANDLE_VALUE;
}

// 两种设备的报告长度不同。每次传输单独等待，避免阻塞另一块屏。
bool transferHid(HANDLE device, B* b, DWORD size, bool read = false) {
    OVERLAPPED ov = {};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD n = 0;
    BOOL ok = read ? ReadFile(device, b, size, &n, &ov) : WriteFile(device, b, size, &n, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, 1800) != WAIT_OBJECT_0) {
            CancelIoEx(device, &ov);
        }
        ok = GetOverlappedResult(device, &ov, &n, TRUE);
    }
    CloseHandle(ov.hEvent);
    return ok && n == size;
}

bool transfer(B* b, bool read = false) {
    return transferHid(dev, b, 1025, read);
}

int seq = 0;

// 控制命令使用文本头。Date 是 Unix 毫秒时间戳，设备回执中的 AckNumber 是发送序号加一。
bool command(string op, string body = "") {
    FILETIME fileTime;
    GetSystemTimeAsFileTime(&fileTime);
    ULARGE_INTEGER timestamp;
    timestamp.LowPart = fileTime.dwLowDateTime;
    timestamp.HighPart = fileTime.dwHighDateTime;
    string message = op + " 1\r\nSeqNumber=" + to_string(seq++) +
                     "\r\nDate=" + to_string(timestamp.QuadPart / 10000 - 11644473600000ULL) +
                     "\r\n";
    if (body.size()) {
        message += "ContentType=json\r\nContentLength=" + to_string(body.size()) + "\r\n";
    }
    message += "\r\n" + body;
    B packet[1025] = {0, 90};
    int offset = 2;
    B checksum = 0;

    // 90 是帧边界，91 是转义符。校验和按转义前的字节累加，只保留低 8 位。
    auto writeEscaped = [&](B x) {
        checksum += x;
        if (x == 90 || x == 91) {
            packet[offset++] = 91;
            packet[offset++] = x - 89;
        } else {
            packet[offset++] = x;
        }
    };
    writeEscaped((message.size() + 5) >> 8);
    writeEscaped(message.size() + 5);
    for (B x : message) {
        writeEscaped(x);
    }
    writeEscaped(checksum);
    packet[offset] = 90;
    if (!transfer(packet)) {
        return false;
    }

    // 最多读四份回执，只接受序号匹配、长度和校验和都正确的响应。
    for (int k = 0; k < 4; k++) {
        B report[1025] = {};
        if (!transfer(report, true)) {
            return false;
        }
        string reply;
        for (int p = 2; p < 1025 && report[p] != 90; p++) {
            if (report[p] == 91 && p < 1024) {
                reply += char(89 + report[++p]);
            } else {
                reply += char(report[p]);
            }
        }
        if (reply.size() < 5 ||
            reply.find("AckNumber=" + to_string(seq) + "\r\n") == string::npos) {
            continue;
        }
        B replyChecksum = 0;
        for (size_t p = 0; p < reply.size() - 1; p++) {
            replyChecksum += reply[p];
        }
        if (replyChecksum != B(reply.back()) ||
            B(reply[0]) * 256 + B(reply[1]) != reply.size() + 2) {
            return false;
        }
        if (op != "STATE all" || seq % 12 == 0 || seq == 3) {
            logmsg(op + " " + reply.substr(2, 5) + " seq=" + to_string(seq));
        }
        return reply.substr(2, 5) == "1 200";
    }
    logmsg(op + " missing ack");
    return false;
}

// 图片单独走二进制通道。每包前 25 字节是报告 ID 和协议头，后面最多放 1000 字节 JPEG 数据。
bool frame(vector<B>& jpg) {
    int packetCount = (int(jpg.size()) + 999) / 1000;
    for (int packetIndex = 0; packetIndex < packetCount; packetIndex++) {
        int payloadSize = min(1000, int(jpg.size()) - packetIndex * 1000);
        B packet[1025] = {0,
                          92,
                          B((payloadSize + 21) >> 8),
                          B(payloadSize + 21),
                          52,
                          B(packetCount >> 8),
                          B(packetCount),
                          B(packetIndex >> 8),
                          B(packetIndex),
                          1};
        memcpy(packet + 25, jpg.data() + 1000 * packetIndex, payloadSize);
        if (!transfer(packet)) {
            return false;
        }
    }
    return true;
}

#include "Monitor.h"
#include "Reading.h"
#include "Tray.h"
#include "Atmos.h"
#include <chrono>

// 设置页预览使用固定样例，避免拖动滑块时反复联网或占用实屏。
int renderDraft() {
    Canvas screen;
    if (!screen.cfg.read("draft.txt") || !screen.background()) {
        return 4;
    }
    Metrics m;
    int sample[] = {16, 38, 28, 49};
    copy(sample, sample + 4, m.value);
    m.cpuGHz = 4.46;
    m.gpuMHz = 1815;
    m.usedGB = 6.7;
    m.freeGB = 16.8;
    m.ramGB = 30.8;
    m.speed[0] = 28.4 * 1048576;
    m.speed[1] = 1.8 * 1048576;
    m.prev[0] = ULONGLONG(46.28 * 1073741824.);
    m.prev[1] = ULONGLONG(3.72 * 1073741824.);
    for (int j = 0; j < 2; j++) {
        for (int k = 0; k < 36; k++) {
            m.history[j][k] = m.speed[j] * (0.2 + 0.34 * abs(sin(k * .6 + j)) +
                                            (k % 9 == 3 + j ? 0.48 : 0) + k * .007);
        }
    }
    screen.net.result[0].country = L"JP";
    for (int k = 1; k <= serviceCount; k++) {
        screen.net.result[k].ms = 105 + k * 32;
    }
    vector<B> jpg;
    screen.preview = true;
    screen.rotate(0, true);
    screen.motion.begin(screen.cfg, screen.net, m, false);
    if (!screen.draw(m, jpg)) {
        return 5;
    }
    ofstream file("draft.jpg", ios::binary);
    file.write((char*)jpg.data(), jpg.size());
    return file.good() ? 0 : 5;
}

// 设置窗口与托盘共用 active.txt。新版本传图成功后再通知设置窗口。
bool loadPreset(Canvas& screen) {
    Display next;
    if (!next.read("active.txt") || next.revision == screen.cfg.revision) {
        return false;
    }
    Display previous = screen.cfg;
    screen.cfg = next;
    if (!screen.background()) {
        screen.cfg = previous;
        screen.background();
        logmsg("Cannot load wallpaper");
        return false;
    }

    return true;
}

// 断开后保留托盘，用户可以直接重连，不需要重启程序。
bool wakeScreen() {
    if (!command("POST power", R"({"event":"resume"})")) return false;
    Sleep(300);
    if (!command("STATE all", R"({"heartbeat":1})") ||
        !command("POST realtimeDisplay", R"({"enable":true})")) return false;
    Sleep(1500);
    return true;
}

void disconnect(Tray::State state) {
    if (dev != INVALID_HANDLE_VALUE) CloseHandle(dev);
    dev = INVALID_HANDLE_VALUE;
    ofstream("applied.txt") << (state == Tray::Occupied ? "busy" :
                                state == Tray::Resetting ? "resetting" : "offline");
    PostMessageW(Tray::window, Tray::refresh, state, 0);
}

// 长屏恢复出厂后会从 USB 总线上消失约 9 秒。即使回执丢失也只发一次，
// 等待结束后沿用普通连接流程，重新加载当前预设。水冷屏由独立线程驱动。
void resetPanel() {
    if (command("POST realtimeDisplay", R"({"enable":false})")) {
        Sleep(300);
        if (!command("POST recovery", R"({"enable":true})"))
            logmsg("Recovery not acknowledged; reconnecting without repeating reset");
    } else {
        logmsg("Failed to stop realtime display; skipping recovery");
    }
    disconnect(Tray::Resetting);
    seq = 0;
}

// 按实际经过的时间确定进度。USB 慢时跳过中间帧，不排队补发过时的数据。
bool present(Canvas& screen, Metrics& m, vector<B>& jpg, bool animate) {
    using namespace chrono;
    Motion& motion = screen.motion;
    motion.begin(screen.cfg, screen.net, m, animate);
    const auto start = steady_clock::now();
    int frames = 0;
    do {
        if (motion.duration > 0) {
            constexpr int frameStep = 60;
            int target = frames == 0 ? 40 : min(motion.duration, motion.elapsed + frameStep);
            this_thread::sleep_until(start + milliseconds(target));
            motion.elapsed = int(duration_cast<milliseconds>(steady_clock::now() - start).count());
        } else {
            motion.elapsed = 600;
        }
        if (!screen.draw(m, jpg) || !frame(jpg)) return false;
        ++frames;
    } while (motion.elapsed < motion.duration && !Tray::stopping && !Tray::reconnect);
    static int samples = 0;
    if (samples++ < 5)
        logmsg("Transition frames=" + to_string(frames) + " time_ms=" +
               to_string(duration_cast<milliseconds>(steady_clock::now() - start).count()));
    return true;
}

void displayLoop() {
    Metrics m;
    Canvas screen;
    if (!loadPreset(screen)) screen.background();
    vector<B> jpg;
    ULONGLONG retry = 0, heartbeat = 0, due = 0;
    bool first = true;
    bool startup = true;
    ULONGLONG resetUntil = 0;
    while (!Tray::stopping) {
        auto now = GetTickCount64();
        bool manualReset = Tray::resetRequested.exchange(false);
        if (Tray::reconnect.exchange(false) || manualReset) {
            disconnect(Tray::Connecting);
            retry = 0;
        }
        // 合并两个显示设备选择的检测服务，只发一轮请求。桌面可独立于机箱屏运行。
        UINT selected = Desktop::requested.load();
        UINT network = selected >> 20;
        if (dev != INVALID_HANDLE_VALUE) {
            if ((screen.cfg.pages & 1) && screen.cfg.show(Display::Region)) network |= 1;
            if ((screen.cfg.pages & 1) && screen.cfg.show(Display::Sites)) network |= screen.cfg.services << 1;
        }
        if (network) {
            screen.net.update(network & 1, network >> 1);
            if (selected >> 20) Desktop::publishNetwork(screen.net);
        }
        if (dev == INVALID_HANDLE_VALUE) {
            if (now < retry || now < resetUntil) {
                Sleep(200);
                continue;
            }
            retry = now + 5000;
            if (running(L"AIGO.exe", L"AIGO Control Hub.exe")) {
                disconnect(Tray::Occupied);
                continue;
            }
            if (!connectLCD() || !command("POST conn")) {
                disconnect(Tray::Offline);
                continue;
            }
            if (startup || manualReset) {
                startup = false;
                int enabled = 1;
                ifstream("startup-reset.txt") >> enabled;
                if (manualReset || enabled) {
                    resetPanel();
                    resetUntil = GetTickCount64() + 10000;
                    continue;
                }
            }
            if (!wakeScreen()) {
                disconnect(Tray::Offline);
                continue;
            }
            first = true;
            now = GetTickCount64();
            heartbeat = now + 5000;
        }

        // 设备心跳与预设的画面刷新间隔相互独立。
        if (now >= heartbeat) {
            heartbeat = now + 5000;
            if (running(L"AIGO.exe", L"AIGO Control Hub.exe")) {
                disconnect(Tray::Occupied);
                continue;
            }
            if (!command("STATE all", R"({"heartbeat":1})")) {
                disconnect(Tray::Offline);
                continue;
            }
        }
        bool changed = loadPreset(screen);
        // 后台保持轮换页的基准读数，切入时即可计算各进程的占用率。
        if (screen.cfg.layout != 2 && (screen.cfg.pages & 14))
            Insights::read((screen.cfg.pages & 2) != 0, (screen.cfg.pages & 12) != 0, false);
        bool rotated = screen.rotate(now, first || changed);
        if (first || changed || rotated || now >= due) {
            due = now + 1000 * screen.cfg.interval;
            m = readMetrics();
            if (!present(screen, m, jpg, !first && !changed)) {
                logmsg("Frame failed");
                disconnect(Tray::Offline);
                retry = GetTickCount64() + 5000;
                continue;
            }
        }
        if (first || changed) {
            ofstream status("applied.txt");
            status << GetCurrentProcessId() << " " << screen.cfg.revision;
            status.close();
            PostMessageW(Tray::window, Tray::refresh, Tray::Online, 0);
            logmsg("Frame applied");
            first = false;
        }
        // 将渲染用时扣除，保证刷新间隔不会随 USB 写入耗时漂移。
        auto elapsed = GetTickCount64() - now;
        if (elapsed < 1000) Sleep((DWORD)(1000 - elapsed));
    }
    if (dev != INVALID_HANDLE_VALUE) CloseHandle(dev);
}

int run(LPWSTR arg) {
    if (!wcsncmp(arg, L"/dial ", 6)) return Atmos::customPreview(arg + 6);
    if (!wcsncmp(arg, L"/desktop ", 9)) return Desktop::preview(arg + 9);
    if (!wcscmp(arg, L"/dials")) return Atmos::previews();
    if (!wcscmp(arg, L"/draft")) return renderDraft();
    logfile = _wfopen(L"screen.log", L"w");
    if (!logfile) return 1;
    return Tray::run([] {
        thread cooler(Atmos::run);
        displayLoop();
        cooler.join();
    });
}

// 从登录项启动时工作目录可能不同，统一以程序所在目录寻找背景和图标。
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR arg, int) {
    // 后台进程独立于 WPF。创建窗口前启用逐屏缩放，让系统按原生分辨率绘制菜单。
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    *wcsrchr(path, L'\\') = 0;
    SetCurrentDirectoryW(path);
    GdiplusStartupInput input;
    ULONG_PTR token;
    if (GdiplusStartup(&token, &input, nullptr) != Ok) {
        return 10;
    }
    int code = run(arg);
    GdiplusShutdown(token);
    return code;
}
