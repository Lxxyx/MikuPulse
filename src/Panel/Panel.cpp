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
bool busy() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W p = {sizeof(p)};
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &p); ok; ok = Process32NextW(snap, &p)) {
        if (!wcsicmp(p.szExeFile, L"AIGO.exe")) {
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

// 每次读写一份 1025 字节的 HID 报告，首字节为报告 ID。等待超过 1.8 秒就取消本次传输。
bool transfer(B* b, bool read = false) {
    OVERLAPPED ov = {};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD n = 0;
    BOOL ok = read ? ReadFile(dev, b, 1025, &n, &ov) : WriteFile(dev, b, 1025, &n, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, 1800) != WAIT_OBJECT_0) {
            CancelIoEx(dev, &ov);
        }
        ok = GetOverlappedResult(dev, &ov, &n, TRUE);
    }
    CloseHandle(ov.hEvent);
    return ok && n == 1025;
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
#include "FpsClient.h"

// 设置页预览使用固定样例，避免拖动滑块时反复联网或占用实屏。
int renderDraft() {
    Canvas screen;
    if (!screen.cfg.read("draft.txt") || !screen.background()) {
        return 4;
    }
    Metrics m;
    m.fps = 144;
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
    if (!screen.draw(m, jpg)) {
        return 5;
    }
    ofstream file("draft.jpg", ios::binary);
    file.write((char*)jpg.data(), jpg.size());
    return file.good() ? 0 : 5;
}

// 只有点击应用才会改变 active.txt。新版本传图成功后再通知设置窗口。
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
    screen.net.next = 0;
    return true;
}

int run(LPWSTR arg) {
    if (!wcscmp(arg, L"/draft")) {
        return renderDraft();
    }
    logfile = _wfopen(L"screen.log", L"w");
    if (!logfile) {
        return 1;
    }
    if (busy()) {
        logmsg("AIGO running");
        return 2;
    }
    Metrics m;
    m.sample();
    Canvas screen;
    if (!loadPreset(screen) && !screen.background()) {
        logmsg("Missing Default.png");
        return 4;
    }
    vector<B> jpg;

    // 登录时 USB 可能还没就绪。连接后依次唤醒屏幕、发送心跳、开启实时显示。
    for (int i = 0; i < 15 && !connectLCD(); i++) {
        Sleep(1000);
    }
    if (dev == INVALID_HANDLE_VALUE) {
        logmsg("No matching AIGO HID");
        return 3;
    }
    logmsg("AIGO HID 1D6B:0103");
    if (!command("POST conn") || !command("POST power", R"({"event":"resume"})")) {
        return 6;
    }
    Sleep(300);
    if (!command("STATE all", R"({"heartbeat":1})") ||
        !command("POST realtimeDisplay", R"({"enable":true})")) {
        return 7;
    }
    Sleep(1500);

    // 独立于采样间隔，每秒检查设置，每 5 秒发送一次设备心跳。
    ULONGLONG next = GetTickCount64();
    FpsClient fps;
    int due = 0;
    for (int tick = 0;; tick++) {
        if (tick && tick % 5 == 0) {
            if (busy()) {
                logmsg("AIGO started");
                break;
            }
            if (!command("STATE all", R"({"heartbeat":1})")) {
                logmsg("No heartbeat response");
                return 9;
            }
            if (tick == 5) {
                logmsg("Heartbeat acknowledged");
            }
        }
        bool changed = loadPreset(screen);
        screen.net.update(screen.cfg.show(Display::Region),
                          screen.cfg.show(Display::Sites) ? screen.cfg.services : 0);
        if (changed || tick >= due) {
            due = tick + screen.cfg.interval;
            m.fps = fps.read(screen.cfg.layout != 2 && screen.cfg.fps);
            m.sample();
            if (!screen.draw(m, jpg)) {
                logmsg("Render failed");
                return 5;
            }
            if (!frame(jpg)) {
                logmsg("Frame failed");
                return 8;
            }
            if (tick == 0 || changed) {
                ofstream status("applied.txt");
                status << GetCurrentProcessId() << " " << screen.cfg.revision;
            }
            if (tick == 0 || tick == 10 || tick == 60) {
                char info[240];
                sprintf_s(info, "Frame %d bytes=%zu CPU=%d GPU=%d VRAM=%d RAM=%d down=%.0f up=%.0f",
                          tick, jpg.size(), m.value[0], m.value[1], m.value[2], m.value[3],
                          m.speed[0], m.speed[1]);
                logmsg(info);
            }
        }
        // 按预定帧时刻计时，扣除采样、绘制和传输已经花掉的时间。
        next += 1000;
        auto now = GetTickCount64();
        if (next > now) {
            Sleep(DWORD(next - now));
        } else {
            next = now;
        }
    }
    CloseHandle(dev);
    return 0;
}

// 从登录项启动时工作目录可能不同，统一以程序所在目录寻找背景和图标。
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR arg, int) {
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
