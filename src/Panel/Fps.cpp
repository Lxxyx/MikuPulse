// 仅在启用 FPS 时运行。订阅 Windows DXGI Present 事件，按前台进程和交换链计数。
// 不注入前台应用，不记录进程名称、窗口标题或跟踪文件。
#define NOMINMAX
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#include <algorithm>
#include <map>
#include <deque>
#include <mutex>
#include <thread>
#include <cmath>
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")

using namespace std;
static const GUID dxgi = {
    0xca11c036, 0x0102, 0x4a2d, {0xa6, 0xad, 0xf0, 0x3c, 0xfe, 0xd5, 0xd3, 0xc9}};
static mutex gate;
static DWORD foreground;
static map<UINT64, deque<LONGLONG>> samples;
static LONGLONG frequency;

void WINAPI present(EVENT_RECORD* record) {
    const auto& h = record->EventHeader;
    if (h.EventDescriptor.Id != 42) {
        return;
    }
    // DXGI Present_Start 包含交换链指针和标志。忽略 DXGI_PRESENT_TEST 探测。
    int bytes = (h.Flags & EVENT_HEADER_FLAG_32_BIT_HEADER) ? 4 : 8;
    if (record->UserDataLength < bytes + 4) {
        return;
    }
    UINT64 swap = 0;
    DWORD flags;
    memcpy(&swap, record->UserData, bytes);
    memcpy(&flags, (BYTE*)record->UserData + bytes, 4);
    if (flags & 1) {
        return;
    }
    lock_guard<mutex> guard(gate);
    if (h.ProcessId != foreground) {
        return;
    }
    auto& q = samples[swap];
    auto now = h.TimeStamp.QuadPart;
    q.push_back(now);
    while (q.size() > 1 && now - q.front() > frequency) {
        q.pop_front();
    }
}

int estimate() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    lock_guard<mutex> guard(gate);
    if (pid != foreground) {
        samples.clear();
        foreground = pid;
    }
    // 多窗口进程取活动最频繁的交换链，避免相加导致帧数翻倍。
    int best = -1;
    for (auto& item : samples) {
        const auto& q = item.second;
        if (q.size() < 2 || now.QuadPart - q.back() > frequency * 2) {
            continue;
        }
        auto span = q.back() - q.front();
        if (span >= frequency / 4) {
            best = max(best, int(round(double(q.size() - 1) * frequency / span)));
        }
    }
    return best;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR args, int) {
    DWORD pid = wcstoul(args, nullptr, 10);
    wchar_t name[80];
    swprintf_s(name, L"DalanStudioFps_%lu", pid);
    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, pid);
    HANDLE shared = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name);
    if (!parent || !shared) {
        return 1;
    }
    auto values = (LONG*)MapViewOfFile(shared, FILE_MAP_WRITE, 0, 0, 8);
    if (!values) {
        return 2;
    }

    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    frequency = freq.QuadPart;

    struct {
        EVENT_TRACE_PROPERTIES p;
        wchar_t session[80];
    } settings = {};

    auto& p = settings.p;
    p.Wnode.BufferSize = sizeof(settings);
    p.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    p.Wnode.ClientContext = 1; // QPC 时钟
    p.LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    p.LoggerNameOffset = sizeof(p);
    p.FlushTimer = 1;
    TRACEHANDLE trace = 0;
    ULONG error = StartTraceW(&trace, name, &p);
    if (error) {
        return error;
    }
    EVENT_FILTER_EVENT_ID filter = {};
    filter.FilterIn = TRUE;
    filter.Count = 1;
    filter.Events[0] = 42;
    EVENT_FILTER_DESCRIPTOR descriptor = {ULONGLONG(&filter), sizeof(filter),
                                          EVENT_FILTER_TYPE_EVENT_ID};
    ENABLE_TRACE_PARAMETERS params = {};
    params.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
    params.EnableFilterDesc = &descriptor;
    params.FilterDescCount = 1;
    error = EnableTraceEx2(trace, &dxgi, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_VERBOSE, 2,
                           0, 0, &params);
    if (!error) {
        EVENT_TRACE_LOGFILEW log = {};
        log.LoggerName = name;
        log.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD |
                               PROCESS_TRACE_MODE_RAW_TIMESTAMP;
        log.EventRecordCallback = present;
        TRACEHANDLE reader = OpenTraceW(&log);
        if (reader == INVALID_PROCESSTRACE_HANDLE) {
            error = GetLastError();
        } else {
            thread consume([&]() {
                ProcessTrace(&reader, 1, nullptr, nullptr);
            });
            while (WaitForSingleObject(parent, 200) == WAIT_TIMEOUT &&
                   InterlockedCompareExchange(values, 1, 1) == 1) {
                InterlockedExchange(values + 1, estimate());
            }
            ControlTraceW(trace, name, &p, EVENT_TRACE_CONTROL_STOP);
            consume.join();
            CloseTrace(reader);
            return 0;
        }
    }
    ControlTraceW(trace, name, &p, EVENT_TRACE_CONTROL_STOP);
    return error;
}
