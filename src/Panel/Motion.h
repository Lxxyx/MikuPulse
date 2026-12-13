#pragma once

// 只保留两次采样的显示值，不复制 PDH、NVML 或网络任务等资源。
struct Readings {
    int usage[4]{}, latency[serviceCount]{}, unit[2]{};
    wstring detail[4], clock, rate[2], total[2];
    double speed[2]{}, history[2][36]{};
};

struct Motion {
    Readings from, to;
    int duration = 0, elapsed = 600;
    bool ready = false;

    // 一次采样确定全部目标值。动画帧只使用这两个快照，时钟不会在中途跳秒。
    void begin(const Display& cfg, const Network& net, const Metrics& m, bool animate) {
        from = to;
        duration = 0;
        bool smooth = ready && cfg.smooth && animate;
        ready = true;
        auto track = [&](bool changed, int ms) {
            if (smooth && changed) duration = max(duration, ms);
        };

        for (int i = 0; i < 4; ++i) {
            if (!cfg.show(1 << i)) continue;
            to.usage[i] = m.value[i];
            wchar_t text[64] = L"--";
            if (i == 0 && m.cpuGHz > 0) swprintf_s(text, L"%.2f GHz", m.cpuGHz);
            if (i == 1 && m.gpuMHz) swprintf_s(text, L"%u MHz", m.gpuMHz);
            if (i == 2 && m.value[i] >= 0)
                swprintf_s(text, L"%.1f / %.1f GB", m.usedGB, m.freeGB);
            if (i == 3) swprintf_s(text, L"%.1f GB", m.ramGB);
            to.detail[i] = text;
            track(from.usage[i] != to.usage[i], 450);
            track(from.detail[i] != to.detail[i], 200);
        }
        if (cfg.show(Display::Clock)) {
            SYSTEMTIME time;
            GetLocalTime(&time);
            wchar_t text[16];
            swprintf_s(text, cfg.seconds ? L"%02d:%02d:%02d" : L"%02d:%02d",
                       time.wHour, time.wMinute, time.wSecond);
            to.clock = text;
            track(from.clock != to.clock, 350);
        }
        if (cfg.show(Display::Sites)) {
            for (int i = 0; i < serviceCount; ++i) {
                if (!(cfg.services & (1 << i))) continue;
                to.latency[i] = net.result[i + 1].ms;
                track(to.latency[i] != from.latency[i], 200);
            }
        }
        if (cfg.show(Display::Traffic)) {
            for (int j = 0; j < 2; ++j) {
                to.speed[j] = m.speed[j];
                to.rate[j] = formatRate(m.speed[j], to.unit[j]);
                wchar_t text[32];
                swprintf_s(text, L"%.2f", m.prev[j] / 1073741824.);
                to.total[j] = text;
                copy_n(m.history[j], 36, to.history[j]);
                track(to.total[j] != from.total[j], 250);
                track(to.rate[j] != from.rate[j] || to.unit[j] != from.unit[j], 350);
                track(!equal(to.history[j], to.history[j] + 36, from.history[j]), 600);
            }
        }
        if (!smooth) from = to;
    }

    float progress(int ms) const {
        float t = min(1.f, elapsed / float(ms));
        return 1 - (1 - t) * (1 - t);
    }

    // 先判断保留一位小数后是否达到 1024，避免显示 1024.0 MB/s。
    static wstring formatRate(double bytes, int& unit) {
        double v = bytes / 1024.;
        unit = 0;
        while (round(v * 10) >= 10240 && unit < 2) {
            v /= 1024;
            unit++;
        }
        wchar_t num[24];
        swprintf_s(num, L"%.1f", round(v * 10) / 10.);
        return num;
    }
};
