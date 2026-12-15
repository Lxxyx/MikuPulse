#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <iphlpapi.h>
#include <cmath>
#include <mutex>
#include <pdh.h>
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ole32.lib")
using namespace Gdiplus;
#include "Insights.h"

// 四项占用率依次是 CPU、GPU、显存和内存，-1 表示暂无数据。网络下标 0 为下载，1 为上传。
struct Metrics {
    int value[4] = {-1, -1, -1, -1};
    double speed[2] = {}, history[2][36] = {};
    ULONGLONG prev[2] = {};
    double cpuGHz = 0, usedGB = 0, freeGB = 0, ramGB = 0;
    unsigned gpuMHz = 0;
    int temperature = -1, watts = -1;
    int processor[3] = {-1, -1, -1};
    double availableGB = 0;
};

// 两个 USB 输出线程共用一套计数器。每次只取数值副本，绘制和传图互不等待。
struct Sampler : Metrics {
    ULONGLONG time = 0, total = 0, idle = 0;

    // 以下结构体与 NVIDIA NVML 接口约定一致，字段顺序和类型影响驱动返回值的读取。
    using U = unsigned;

    struct Usage {
        U gpu, mem;
    };

    struct Memory {
        U version;
        ULONGLONG total, reserved, free, used;
    };

    void* gpu = nullptr;
    HMODULE nv = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

    template <class T> T api(const char* name) {
        return nv ? (T)GetProcAddress(nv, name) : nullptr;
    }

    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER freq = nullptr, perf = nullptr;

    // 初始化 Windows 性能计数器，选择第一张 NVIDIA 显卡。
    Sampler() {
        if (!PdhOpenQueryW(nullptr, 0, &query)) {
            PdhAddEnglishCounterW(query, LR"(\Processor Information(_Total)\Processor Frequency)",
                                  0, &freq);
            PdhAddEnglishCounterW(
                query, LR"(\Processor Information(_Total)\% Processor Performance)", 0, &perf);
            PdhCollectQueryData(query);
        }
        auto init = api<int (*)()>("nvmlInit_v2");
        auto get = api<int (*)(U, void**)>("nvmlDeviceGetHandleByIndex_v2");
        if (init && get && !init()) {
            get(0, &gpu);
        }
    }

    ~Sampler() {
        if (query) {
            PdhCloseQuery(query);
        }
        auto end = api<int (*)()>("nvmlShutdown");
        if (end && gpu) {
            end();
        }
        if (nv) {
            FreeLibrary(nv);
        }
    }

    void sample() {
        // 内核时间包含空闲时间。比较两次采样的增量，计算这段时间内 CPU 有多忙。
        auto ticks = [](FILETIME t) {
            return ((ULONGLONG)t.dwHighDateTime << 32) + t.dwLowDateTime;
        };
        FILETIME idleTime, kernelTime, userTime;
        if (GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
            auto totalTicks = ticks(kernelTime) + ticks(userTime), idleTicks = ticks(idleTime);
            if (total && totalTicks > total) {
                value[0] = clamp(
                    (int)round(100. - 100. * (idleTicks - idle) / (totalTicks - total)), 0, 100);
            }
            total = totalTicks;
            idle = idleTicks;
        }

        // 物理内存已用量按总量减去可用量计算。
        MEMORYSTATUSEX ram = {sizeof(ram)};
        if (GlobalMemoryStatusEx(&ram)) {
            value[3] = (int)round(100. - 100. * ram.ullAvailPhys / ram.ullTotalPhys);
        }

        // GPU 核心忙碌率由驱动直接提供，显存占比则用已用容量除以总容量。
        auto usage = api<int (*)(void*, Usage*)>("nvmlDeviceGetUtilizationRates");
        auto mem = api<int (*)(void*, Memory*)>("nvmlDeviceGetMemoryInfo_v2");
        Usage utilization;
        Memory vram = {sizeof(Memory) | (2u << 24)};
        value[1] = gpu && usage && !usage(gpu, &utilization) ? (int)utilization.gpu : -1;
        value[2] = gpu && mem && !mem(gpu, &vram) && vram.total
                       ? (int)round(100. * vram.used / vram.total)
                       : -1;

        // 用性能百分比修正基础频率，再从 MHz 换算到 GHz。睿频时百分比允许超过 100。
        if (query && !PdhCollectQueryData(query)) {
            PDH_FMT_COUNTERVALUE base = {}, pct = {};
            if (!PdhGetFormattedCounterValue(freq, PDH_FMT_DOUBLE, nullptr, &base) &&
                !PdhGetFormattedCounterValue(perf, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, nullptr,
                                             &pct)) {
                cpuGHz = base.doubleValue * pct.doubleValue / 100000.;
            }
        }
        auto clock = api<int (*)(void*, int, U*)>("nvmlDeviceGetClockInfo");
        if (!gpu || !clock || clock(gpu, 0, &gpuMHz)) {
            gpuMHz = 0;
        }
        if (value[2] >= 0) {
            usedGB = vram.used / 1073741824.;
            freeGB = vram.free / 1073741824.;
        }
        auto getTemp = api<int (*)(void*, int, U*)>("nvmlDeviceGetTemperature");
        auto getPower = api<int (*)(void*, U*)>("nvmlDeviceGetPowerUsage");
        U raw;
        temperature = gpu && getTemp && !getTemp(gpu, 0, &raw) ? int(raw) : -1;
        watts = gpu && getPower && !getPower(gpu, &raw) ? int((raw + 500) / 1000) : -1;
        availableGB = ram.ullAvailPhys / 1073741824.;
        ramGB = (ram.ullTotalPhys - ram.ullAvailPhys) / 1073741824.;

        // 只汇总在线物理网卡，避免把虚拟网卡上的同一份流量再算一次。
        MIB_IF_TABLE2* table = nullptr;
        if (!GetIfTable2(&table)) {
            ULONGLONG bytes[2] = {}, now = GetTickCount64();
            for (U j = 0; j < table->NumEntries; j++) {
                auto& r = table->Table[j];
                if (r.OperStatus != IfOperStatusUp ||
                    !r.InterfaceAndOperStatusFlags.HardwareInterface) {
                    continue;
                }
                bytes[0] += r.InOctets;
                bytes[1] += r.OutOctets;
            }
            FreeMibTable(table);
            for (int j = 0; j < 2; j++) {
                // prev 保存累计字节数。两次读数之差除以实际间隔得到每秒字节数，最近 36 个点用于绘图。
                speed[j] = time && now > time && bytes[j] >= prev[j]
                               ? (bytes[j] - prev[j]) * 1000. / (now - time)
                               : 0;
                prev[j] = bytes[j];
                memmove(history[j], history[j] + 1, 35 * sizeof(double));
                history[j][35] = speed[j];
            }
            time = now;
        }
    }
};

Metrics readMetrics() {
    static Sampler sampler;
    static mutex sampling;
    static ULONGLONG next = 0;
    lock_guard<mutex> lock(sampling);
    if (GetTickCount64() >= next) {
        sampler.sample();
        next = GetTickCount64() + 900;
    }
    return sampler;
}

#include "Network.h"
#include "Display.h"
#include "Motion.h"

// 画布尺寸为 1920 × 462。base 缓存静态背景，img 叠加数据及过渡帧。
struct Canvas {
    Motion motion;
    Network net;
    Display cfg;
    unique_ptr<Bitmap> icons[serviceCount];
    Bitmap base{1920, 462, PixelFormat24bppRGB}, img{1920, 462, PixelFormat24bppRGB};
    Graphics g{&img};
    Color mint{110, 255, 218}, white{243, 255, 255}, pink{255, 79, 140}, soft{177, 209, 216},
        line{33, 66, 74};

    const wchar_t* displayFont = L"Sarasa Gothic SC";

    Canvas() {
        FontFamily preferred(displayFont);
        if (!preferred.IsAvailable()) {
            displayFont = L"Microsoft YaHei UI";
        }
        for (int i = 0; i < serviceCount; i++) {
            auto path = wstring(L"icons\\") + endpoints[i + 1].icon + L".png";
            icons[i] = make_unique<Bitmap>(path.c_str());
        }
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
    }

    // 默认图片完整显示，导入的图片按比例铺满。按原图比例选择裁掉上下或左右，crop 决定保留哪一部分。
    bool background() {
        Bitmap bg(cfg.wallpaper().c_str());
        if (bg.GetLastStatus() != Ok) {
            return false;
        }
        int w = bg.GetWidth(), h = bg.GetHeight();
        // 先计算原图适配比例，再按预设缩放。缩小时让主体靠近数据的另一侧。
        double fit = (cfg.image == "default" || cfg.image == "chibi") ? min(1920. / w, 462. / h)
                                                                      : max(1920. / w, 462. / h);
        double scale = fit * cfg.zoom / 100.;
        int dw = int(round(w * scale)), dh = int(round(h * scale));
        int dx = dw < 1920 ? (cfg.right ? 0 : 1920 - dw)
                           : (1920 - dw) * (w * 462. > h * 1920. ? cfg.crop : 50) / 100;
        int dy = (462 - dh) * (w * 462. > h * 1920. ? 50 : cfg.crop) / 100;
        Graphics gb(&base);
        gb.Clear(Color(0, 0, 0));
        gb.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        if (gb.DrawImage(&bg, Rect(dx, dy, dw, dh), 0, 0, w, h, UnitPixel) != Ok) {
            return false;
        }
        const Color colors[] = {Color(110, 255, 218), Color(110, 198, 255), Color(197, 168, 255),
                                Color(255, 192, 100), Color(249, 251, 255)};
        mint = colors[cfg.accent];
        // 在缩略蒙版里计算连续的透明度曲线，随壁纸一起缓存，不占用每帧采样时间。
        // 原图窄于屏幕时只柔化接缝，人物一侧保留原色。
        auto smooth = [](double t) {
            t = clamp(t, 0., 1.);
            return t * t * (3. - 2. * t);
        };
        double depth = cfg.layout != 2 && cfg.mask ? cfg.shade / 100. : 0.;
        if (depth == 0 && dw >= 1920 && dh >= 462) {
            return true;
        }
        constexpr int width = 480, height = 116;
        vector<ARGB> alpha(width * height);
        for (int row = 0; row < height; row++) {
            double y = (row + .5) * 462 / height;
            double vertical = (y - 231) / 231.;
            for (int col = 0; col < width; col++) {
                double x = 4 * col + 2;
                double u = cfg.right ? 1920 - x : x;
                double horizontal = (u - 580) / 760.;
                // 文字周围最深，远离文字后向四边自然散开，人物和发丝上不留矩形边界。
                double density = exp(-.25 * horizontal * horizontal - .43 * pow(vertical, 4));
                double soft = 1. - smooth((u - 940 + 65 * vertical * vertical) / 630.);
                double light = 1. - depth * density * soft;
                if (dw < 1920) {
                    light *= smooth((u - (1920 - dw)) / 145.);
                }
                if (dh < 462) {
                    light *= smooth(min(y - dy, dy + dh - y) / 60.);
                }
                alpha[row * width + col] = ARGB(round(255 * (1. - light))) << 24;
            }
        }
        Bitmap veil(width, height, width * 4, PixelFormat32bppPARGB, (BYTE*)alpha.data());
        ImageAttributes edges;
        edges.SetWrapMode(WrapModeTileFlipXY);
        gb.DrawImage(&veil, Rect(0, 0, 1920, 462), 0, 0, width, height, UnitPixel, &edges);
        return true;
    }

    void box(int x, int y, int w, int h, Color c) {
        SolidBrush brush(c);
        g.FillRectangle(&brush, x, y, w, h);
    }

    // 返回实际文字宽度，让百分号和单位随数字长度移动。
    float label(wstring s, int x, int y, int size, Color c) {
        Font f(displayFont, (REAL)size, FontStyleBold, UnitPixel);
        SolidBrush brush(c);
        RectF bounds;
        PointF pos((REAL)x, (REAL)y);
        g.DrawString(s.c_str(), -1, &f, pos, StringFormat::GenericTypographic(), &brush);
        g.MeasureString(s.c_str(), -1, &f, pos, StringFormat::GenericTypographic(), &bounds);
        return bounds.Width;
    }

    Color muted{163, 190, 197}, rule{59, 94, 101}, track{53, 78, 85};

    // 数字只在本行内滚动。按个位对齐，位数变化时平移已有数字和单位。
    static Color opacity(Color color, float amount) {
        return Color((BYTE)round(255 * amount), color.GetR(), color.GetG(), color.GetB());
    }

    int fade(const wstring& a, const wstring& b, int x, int y, int size, Color color, float t) {
        if (a == b || t >= 1) return int(label(b, x, y, size, color));
        // 先淡出再淡入，避免两个不同宽度的数字重叠。相同单位保持稳定。
        bool leaving = t < .5f;
        Color tint = opacity(color, .24f + .76f * abs(2 * t - 1));
        const auto& text = leaving ? a : b;
        if (a.size() != b.size()) return int(label(text, x, y, size, tint));
        Font font(displayFont, (REAL)size, FontStyleBold, UnitPixel);
        RectF bounds{};
        for (int i = 0; i < int(text.size());) {
            int start = i;
            bool fixed = a[i] == b[i];
            while (i < int(text.size()) && (a[i] == b[i]) == fixed) ++i;
            label(text.substr(start, i - start), x + int(round(bounds.Width)), y, size, fixed ? color : tint);
            g.MeasureString(text.c_str(), i, &font, PointF(), StringFormat::GenericTypographic(), &bounds);
        }
        return int(bounds.Width);
    }

    int roll(const wstring& a, const wstring& b, int x, int y, int size, float t, bool up) {
        if (a == b || t >= 1) return int(label(b, x, y, size, white));
        if (t <= 0) return int(label(a, x, y, size, white));
        if (a == L"--" || b == L"--") return fade(a, b, x, y, size, white, t);

        Font font(displayFont, (REAL)size, FontStyleBold, UnitPixel);
        auto width = [&](const wstring& s, int length) {
            if (length <= 0) return 0.f;
            RectF bounds;
            g.MeasureString(s.c_str(), length, &font, PointF(), StringFormat::GenericTypographic(), &bounds);
            return bounds.Width;
        };
        auto state = g.Save();
        g.SetClip(Rect(x - 3, y + size / 12, size * 10, size), CombineModeIntersect);
        int n = int(a.size()), m = int(b.size());
        int shift = int(size * .86f) * (up ? -1 : 1);
        float oldWidth = width(a, n), newWidth = width(b, m);
        float end = oldWidth + (newWidth - oldWidth) * t;
        for (int i = max(n, m); i > 0; --i) {
            wchar_t oldDigit = i <= n ? a[n - i] : 0, digit = i <= m ? b[m - i] : 0;
            float offset = i <= m ? newWidth - width(b, m - i) : oldWidth - width(a, n - i);
            int left = x + int(round(end - offset));
            if (oldDigit == digit) {
                label(wstring(1, digit), left, y, size, white);
                continue;
            }
            if (oldDigit)
                label(wstring(1, oldDigit), left, y + int(shift * t), size, opacity(white, 1 - t));
            if (digit)
                label(wstring(1, digit), left, y - int(shift * (1 - t)), size, opacity(white, t));
        }
        g.Restore(state);
        return int(end);
    }

    void icon(int k, int x, int y, int size = 34) {
        int r = size / 2;
        // 构建时已统一生成 256 像素的圆底图标。这里按同一尺寸高质量缩小。
        auto mode = g.GetInterpolationMode();
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.DrawImage(icons[k].get(), x - r, y - r, size, size);
        g.SetInterpolationMode(mode);
        if (k >= 3 && k <= 5 && net.result[k + 1].ms >= 0) {
            SolidBrush br(mint);
            g.FillEllipse(&br, x + r - 3, y - r - 2, 9, 9);
        }
    }

    void arrow(int x, int y, int j, int r) {
        Pen p(j ? pink : mint, 4);
        int d = j ? -1 : 1;
        g.DrawLine(&p, x, y - d * r, x, y + d * r);
        g.DrawLine(&p, x - r, y, x, y + d * r);
        g.DrawLine(&p, x + r, y, x, y + d * r);
    }

    // 图标使用局部像素坐标绘制，移动整组指标只需修改起点 x、y。
    void hardware(int i, int x, int y) {
        Pen p(mint, 2.6f);
        p.SetLineJoin(LineJoinRound);
        auto drawLine = [&](int a, int b, int c, int d) {
            g.DrawLine(&p, x + a, y + b, x + c, y + d);
        };
        auto rect = [&](int a, int b, int c, int d) {
            g.DrawRectangle(&p, x + a, y + b, c, d);
        };
        if (i == 0) {
            rect(6, 6, 23, 23);
            rect(12, 12, 11, 11);
            for (int t : {11, 18, 25}) {
                drawLine(t, 1, t, 6);
                drawLine(t, 29, t, 34);
                drawLine(1, t, 6, t);
                drawLine(29, t, 34, t);
            }
        } else if (i == 1) {
            rect(2, 7, 39, 21);
            drawLine(0, 3, 2, 3);
            drawLine(2, 3, 2, 32);
            drawLine(9, 32, 27, 32);
            for (int cx : {13, 30}) {
                g.DrawEllipse(&p, x + cx - 6, y + 11, 12, 12);
                drawLine(cx, 17, cx + 1, 17);
            }
        } else if (i == 2) {
            rect(3, 8, 31, 20);
            for (int t = 7; t <= 31; t += 6) {
                drawLine(t, 4, t, 8);
                drawLine(t, 28, t, 32);
            }
            drawLine(13, 14, 18, 22);
            drawLine(18, 22, 23, 14);
        } else {
            rect(1, 9, 40, 17);
            for (int t : {6, 15, 24, 33}) {
                drawLine(t, 14, t, 21);
            }
            for (int t = 3; t < 40; t += 5) {
                if (t != 18) {
                    drawLine(t, 26, t, 30);
                }
            }
        }
    }

    // 隐藏硬件后只给可见项分配位置，避免在中间留下空格。
    void drawHardware(const Metrics& m, bool columns, bool network) {
        const wchar_t* names[] = {L"处理器", L"显卡", L"显存", L"内存"};
        int count = 0, slot = 0;
        for (int i = 0; i < 4; ++i) {
            if (cfg.show(1 << i)) {
                ++count;
            }
        }
        int cols = columns ? min(2, count) : count;
        for (int i = 0; i < 4; ++i) {
            if (!cfg.show(1 << i)) {
                continue;
            }
            int span = columns ? 534 : 1162;
            int width = (span + 38) / cols - 38;
            int x = 82 + slot % cols * (width + 38);
            int y = columns ? (count > 2 ? 55 + slot / 2 * 193 : 151) : (network ? 55 : 151);
            int v = m.value[i];
            ++slot;
            hardware(i, x, y);
            label(names[i], x + 55, y, 31, mint);
            int old = motion.from.usage[i];
            int w = roll(old < 0 ? L"--" : to_wstring(old), v < 0 ? L"--" : to_wstring(v),
                         x - 2, y + 31, 68, motion.progress(300), v > old);
            label(L"%", x + w + 4, y + 66, 32, muted);
            box(x, y + 107, width, 6, track);
            float bar = max(0, old) + (max(0, v) - max(0, old)) * motion.progress(450);
            if (bar > 0)
                box(x, y + 107, max(2, int(width * bar / 100)), 6, bar >= 90 ? pink : mint);
            fade(motion.from.detail[i], motion.to.detail[i], x, y + 122, 30, white, motion.progress(200));
        }
    }

    // 子区块内部使用相同的局部坐标，两种版式只移动原点。
    bool preview = false;
    int currentPage = 0;
    ULONGLONG nextPage = 0;

    bool rotate(ULONGLONG now, bool reset) {
        if (!reset && now < nextPage) return false;
        int before = currentPage;
        if (reset) currentPage = -1;
        do { currentPage = (currentPage + 1) % 4; }
        while (!(cfg.pages & (1 << currentPage)));
        nextPage = now + 1000 * cfg.rotation;
        return before != currentPage;
    }

    void drawRegion(int extra = 0) {
        if (currentPage != 0) {
            Insights::draw(g, currentPage, false, preview, mint);
            return;
        }
        bool sites = cfg.show(Display::Sites), region = cfg.show(Display::Region);
        bool clockOn = cfg.show(Display::Clock);
        int top = sites ? 246 : 300;
        if (clockOn) {
            int clockX = (region ? 402 + extra : 242 + extra / 2) + (cfg.seconds ? 0 : (region ? 56 : 28));
            roll(motion.from.clock, motion.to.clock, clockX, top, 37, motion.progress(350), true);
        }
        if (region) {
            int fx = clockOn ? 82 : 228, fy = top;
            if (net.result[0].country == L"JP") {
                label(L"出口 JP", fx, fy + 1, 34, white);
            } else {
                if (net.flag) {
                    g.DrawImage(net.flag.get(), fx, fy, 64, 48);
                }
                if (!net.flag) {
                    label(L"出口 " + (net.result[0].country.empty() ? wstring(L"--")
                                                                    : net.result[0].country),
                          fx, fy + 1, 34, white);
                } else {
                    label(net.name.empty() ? L"--" : net.name, fx + 82, fy + 1,
                          net.name.size() > 3 ? 26 : 34, white);
                }
            }
        }
        if (!sites) {
            return;
        }
        if (!region && !clockOn) {
            g.TranslateTransform(0, -39);
        }
        vector<int> visible;
        for (int k = 0; k < serviceCount && visible.size() < 8; k++) {
            if (cfg.services & (1 << k)) {
                visible.push_back(k);
            }
        }
        int count = (int)visible.size();
        for (int i = 0; i < count; i++) {
            int k = visible[i], ms = motion.to.latency[k];
            int previous = motion.from.latency[k];
            float t = motion.progress(200);
            auto delay = [](int value) -> wstring {
                if (value >= 0) return to_wstring(value);
                return value == -1 ? L"..." : (value == -3 ? L"待验证" : L"不可达");
            };
            // 依据淡入淡出时实际显示的读数排版，避免换位数时单位挤进下一列。
            int shown = t < .5f ? previous : ms;
            Color tint = shown < 0 ? Color(255, 162, 128) : white;
            if (count > 4) {
                int cols = (count + 1) / 2;
                int row = i / cols, cells = row ? count - cols : cols;
                int x = 82 + (520 + extra) * (i % cols) / cells, y = 320 + row * 59;
                bool compact = (520 + extra) / cells < 155;
                icon(k, x + 18, y, 35);
                int left = x + (compact ? 46 : 51);
                int size = shown < 0 ? 22 : (shown >= 1000 ? 26 : compact ? 29 : 32);
                int end = left + fade(delay(previous), delay(ms), left, y - size * 2 / 3,
                                      size, tint, t);
                if (shown >= 0 && (shown < 1000 || (!compact && shown < 10000)))
                    label(L"ms", end + (compact ? 4 : 6), y - 7, compact ? 15 : 18, muted);
                continue;
            }
            int x = 66 + (2 * i + 1) * 260 / count;
            icon(k, x, 329, 37);
            int y = 357;
            int size = shown < 0 ? 24 : (shown >= 1000 ? 28 : 32);
            int left = shown < 0 ? x - 36 : x - 17 - int(delay(shown).size()) * size * 3 / 10;
            int right = left + fade(delay(previous), delay(ms), left, y, size, tint, t);
            if (shown >= 0) label(L"ms", right + 6, y + size - 21, 20, muted);
        }
    }

    // 下载和上传各自按最近 36 个采样点的峰值缩放。
    void drawTraffic(const Metrics& m, int extra = 0) {
        box(653, 357, 591 - extra, 2, rule);
        label(L"累计", 653, 372, 26, muted);
        for (int j = 0; j < 2; j++) {
            int y = 240 + j * 56, x = 653;
            arrow(x + 14, y + 23, j, 14);
            const auto& a = motion.from;
            const auto& b = motion.to;
            const wchar_t* units[] = {L"KB/s", L"MB/s", L"GB/s"};
            float speedT = motion.progress(350);
            bool sameUnit = a.unit[j] == b.unit[j];
            int end = x + 45 + (sameUnit
                ? roll(a.rate[j], b.rate[j], x + 45, y, 46, speedT, b.speed[j] > a.speed[j])
                : fade(a.rate[j], b.rate[j], x + 45, y, 46, white, speedT));
            fade(units[a.unit[j]], units[b.unit[j]], end + 9, y + 16, 28, muted, speedT);

            // 保留即将离开左边界的点，整条线向左移动一格，同时平滑调整纵轴峰值。
            const auto& old = a.history[j];
            const auto& data = b.history[j];
            float t = motion.progress(600);
            double peak = (1 - t) * max(1024., *max_element(old, old + 36))
                        + t * max(1024., *max_element(data, data + 36));
            Pen trace(j ? pink : mint, 3);
            trace.SetLineJoin(LineJoinRound);
            PointF pts[37];
            float step = (279.f - extra) / 35;
            for (int p = 0; p <= 36; p++) {
                double v = p == 0 ? old[0] : data[p - 1];
                pts[p] = PointF(965 + (p - t) * step, float(y + 40 - 36 * v / peak));
            }
            auto state = g.Save();
            g.SetClip(Rect(965, y - 1, 280 - extra, 45), CombineModeIntersect);
            // 端点落定后，屏幕外的旧折线不能参与抗锯齿。
            if (t >= 1) g.DrawLines(&trace, pts + 1, 36);
            else g.DrawLines(&trace, pts, t == 0 ? 36 : 37);
            g.Restore(state);
            int tx = j ? 1050 - extra * 3 / 4 : 795 - extra / 4, ty = 370;
            arrow(tx - 25, 389, j, 10);
            int fs = b.total[j].size() > 6 ? 26 : 32;
            end = tx + roll(a.total[j], b.total[j], tx, ty + 32 - fs, fs, motion.progress(250),
                            m.prev[j] > 0);
            label(L"GB", end + 8, ty + 8, 23, muted);
        }
    }

    void compose(const Metrics& m) {
        bool hw = cfg.show(15),
             region = cfg.show(Display::Region | Display::Clock | Display::Sites) || currentPage != 0;
        bool traffic = cfg.show(Display::Traffic);
        bool columns = cfg.layout == 1;
        int origin = cfg.right ? 594 : 0;
        auto move = [&](int x, int y) {
            g.ResetTransform();
            g.TranslateTransform(REAL(x + origin), REAL(y));
        };
        move(0, 0);
        if (hw) {
            drawHardware(m, columns, region || traffic);
        }

        if (columns && hw) {
            if (region || traffic) {
                box(634, 55, 2, 349, rule);
            }
            if (region && traffic) {
                box(653, 225, 591, 2, rule);
            }
            if (region) {
                move(582, traffic ? -192 : -94);
                drawRegion(54);
            }
            if (traffic) {
                move(0, region ? 0 : -96);
                drawTraffic(m);
            }
        } else {
            if (hw && (region || traffic)) {
                box(82, 225, 1162, 2, rule);
            }
            // 多服务时把曲线宽度让给左栏，保持网速和单位字号不变。
            int count = 0;
            if (cfg.show(Display::Sites)) {
                for (int bits = cfg.services; bits; bits >>= 1) {
                    count += bits & 1;
                }
            }
            int extra = count >= 7 ? 124 : count >= 5 ? 56 : 0;
            int dy = hw ? 0 : -96;
            if (region && traffic) {
                box(610 + extra, 249 + dy, 2, 155, rule);
            }
            if (region) {
                move(traffic ? 0 : 330 - extra / 2, dy);
                drawRegion(extra);
            }
            if (traffic) {
                move(region ? extra : -285, dy);
                drawTraffic(m, extra);
            }
        }
        g.ResetTransform();
    }

    bool draw(Metrics& m, vector<B>& jpg) {
        g.DrawImage(&base, 0, 0, 1920, 462);
        if (cfg.layout != 2 && (cfg.show(255) || currentPage)) {
            compose(m);
        }

        // 将整帧编码到内存中的 JPEG 流，质量设为 90，超过 512 KiB 的帧不发送。
        g.Flush(FlushIntentionSync);
        return encode(img, jpg);
    }

    static bool encode(Bitmap& img, vector<B>& jpg) {
        CLSID id = {0x557cf401, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
        EncoderParameters ep = {};
        ep.Count = 1;
        ULONG quality = 90;
        ep.Parameter[0] = {EncoderQuality, 1, EncoderParameterValueTypeLong, &quality};
        IStream* stream = nullptr;
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) {
            return false;
        }
        bool ok = img.Save(stream, &id, &ep) == Ok;
        STATSTG st = {};
        stream->Stat(&st, STATFLAG_NONAME);
        while (ok && st.cbSize.QuadPart > 524288 && quality > 30) {
            quality -= 15;
            stream->Seek({}, STREAM_SEEK_SET, nullptr);
            stream->SetSize({});
            ok = img.Save(stream, &id, &ep) == Ok;
            stream->Stat(&st, STATFLAG_NONAME);
        }
        if (ok && st.cbSize.QuadPart > 0 && st.cbSize.QuadPart <= 524288) {
            jpg.resize(st.cbSize.LowPart);
            stream->Seek({}, STREAM_SEEK_SET, nullptr);
            ULONG n = 0;
            ok = stream->Read(jpg.data(), (ULONG)jpg.size(), &n) == S_OK && n == jpg.size();
        } else {
            ok = false;
        }
        stream->Release();
        return ok;
    }
};
