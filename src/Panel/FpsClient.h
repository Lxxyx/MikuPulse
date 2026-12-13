#pragma once
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")

// 两个整数分别为运行开关、最近的 FPS。只有用户开启时才启动独立的采集器。
struct FpsClient {
    HANDLE mapping = nullptr;
    LONG* values = nullptr;
    bool requested = false;
    future<void> start;

    int read(bool enabled) {
        if (!enabled) {
            if (requested && values) {
                InterlockedExchange(values, 0);
            }
            requested = false;
            return -1;
        }
        if (!requested) {
            requested = true;
            DWORD pid = GetCurrentProcessId();
            if (!mapping) {
                wchar_t name[80];
                swprintf_s(name, L"DalanStudioFps_%lu", pid);
                mapping =
                    CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 8, name);
                if (mapping) {
                    values = (LONG*)MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, 8);
                }
            }
            if (!values) {
                return -1;
            }
            InterlockedExchange(values + 1, -1);
            InterlockedExchange(values, 1);
            // UAC 等待期间继续发送设备心跳。拒绝授权时保持 --，下次重新启用再请求。
            start = async(launch::async, [pid]() {
                wchar_t path[MAX_PATH];
                GetFullPathNameW(L"Fps.exe", MAX_PATH, path, nullptr);
                wstring arg = to_wstring(pid);
                SHELLEXECUTEINFOW info = {sizeof(info)};
                info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
                info.lpVerb = L"runas";
                info.lpFile = path;
                info.lpParameters = arg.c_str();
                info.nShow = SW_HIDE;
                ShellExecuteExW(&info);
            });
        }
        return values ? InterlockedCompareExchange(values + 1, 0, 0) : -1;
    }

    ~FpsClient() {
        if (values) {
            InterlockedExchange(values, 0);
            UnmapViewOfFile(values);
        }
        if (mapping) {
            CloseHandle(mapping);
        }
    }
};
