#pragma once

struct Reading {
    wstring label, number, unit;
    float fraction;
};

// 与 Extensions 中的指标列表顺序一致。没有可靠量程的读数使用普通分隔线。
inline Reading formatReading(const Metrics& data, int id, bool demo) {
    const wchar_t* names[] = {L"处理器占用", L"显卡占用", L"显存占用", L"内存占用"};
    if (id >= 1 && id <= 4) {
        int v = data.value[id - 1];
        return {names[id - 1], v < 0 ? L"--" : to_wstring(v), L"%", v / 100.f};
    }
    wchar_t number[32];
    if (id == 5 || id == 6) {
        double v = id == 5 ? data.cpuGHz : data.gpuMHz / 1000.;
        swprintf_s(number, L"%.2f", v);
        return {id == 5 ? L"处理器频率" : L"显卡频率", v > 0 ? number : L"--", L"GHz", -1};
    }
    if (id == 7 || id == 8) {
        int v = id == 7 ? data.temperature : data.watts;
        return {id == 7 ? L"显卡温度" : L"显卡功耗", v < 0 ? L"--" : to_wstring(v),
                id == 7 ? L"°C" : L"W", id == 7 ? v / 100.f : -1.f};
    }
    if (id >= 9 && id <= 11) {
        double v = id == 9 ? data.usedGB : id == 10 ? data.freeGB : data.ramGB;
        swprintf_s(number, L"%.1f", v);
        return {id == 9 ? L"显存已用" : id == 10 ? L"显存剩余" : L"内存已用",
                id != 11 && data.value[2] < 0 ? L"--" : number, L"GB", -1};
    }
    if (id == 12 || id == 13) {
        int unit;
        auto value = Motion::formatRate(data.speed[id - 12], unit);
        return {id == 12 ? L"下载速度" : L"上传速度", value,
                unit == 0 ? L"KB/s" : unit == 1 ? L"MB/s" : L"GB/s", -1};
    }
    if (id == 14 || id == 15) {
        swprintf_s(number, L"%.2f", data.prev[id - 14] / 1073741824.);
        return {id == 14 ? L"累计下载" : L"累计上传", number, L"GB", -1};
    }
    if (id >= 17 && id <= 19) {
        int v = data.processor[id - 17];
        return {id == 17 ? L"处理器温度" : id == 18 ? L"处理器功耗" : L"最热核心",
                v < 0 ? L"—" : to_wstring(v), id == 18 ? L"W" : L"°C",
                id == 18 || v < 0 ? -1.f : v / 100.f};
    }
    if (id == 20) {
        swprintf_s(number, L"%.1f", data.availableGB);
        return {L"内存可用", number, L"GB", -1};
    }
    SYSTEMTIME time;
    GetLocalTime(&time);
    swprintf_s(number, L"%02d:%02d", time.wHour, time.wMinute);
    return {L"时间", demo ? L"10:32" : number, L"", -1};
}
