#pragma once
#include <sstream>

namespace Atmos {
// 映射前 12 字节依次为封装温度、封装功耗、最热核心，最后 4 字节为采样时间。
class ProcessorSensors {
    HANDLE mapping = nullptr;
    const volatile int* values = nullptr;
    string attempted;

public:
    ~ProcessorSensors() { close(); }

    void close() {
        if (values) UnmapViewOfFile(const_cast<const int*>(values));
        if (mapping) CloseHandle(mapping);
        values = nullptr;
        mapping = nullptr;
        attempted.clear();
    }

    void request(const string& revision) {
        if (!mapping) {
            auto name = L"Local\\MikuPulse.Cpu." + to_wstring(GetCurrentProcessId());
            mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 16, name.c_str());
            if (!mapping) return;
            values = static_cast<const int*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 16));
        }
        // 取消授权后只在用户重新应用设置或后台重启时再询问。
        if (attempted == revision || fresh()) return;
        attempted = revision;
        ifstream path("editor.txt");
        string line;
        getline(path, line);
        auto exe = Tray::wide(line);
        auto args = L"/cpu " + to_wstring(GetCurrentProcessId());
        if (!exe.empty()) ShellExecuteW(nullptr, L"runas", exe.c_str(), args.c_str(), nullptr, SW_HIDE);
    }

    bool fresh() const {
        return values && values[3] && GetTickCount() - DWORD(values[3]) < 4000;
    }

    void read(Metrics& data) const {
        if (fresh()) {
            for (int i = 0; i < 3; ++i) data.processor[i] = values[i];
        }
    }
};


// 下方圆屏与上方长屏共用监控数据，按选中的位置绘制。
struct Dial {
    Bitmap image{480, 480, PixelFormat32bppARGB};
    Graphics g{&image};
    unique_ptr<Bitmap> wallpaper;

    // 只在应用配置时读取一次，复制像素后释放文件，允许设置窗口替换壁纸。
    void loadWallpaper(bool enabled) {
        wallpaper.reset();
        if (!enabled) return;
        Bitmap source(L"atmos.jpg");
        if (source.GetLastStatus() != Ok) return;

        // GDI+ 的 Clone 仍会持有源文件，导致第二次应用时无法替换 atmos.jpg。
        // 绘制到独立的内存位图，函数返回后源文件即可被替换。
        auto pixels = make_unique<Bitmap>(480, 480, PixelFormat32bppARGB);
        Graphics target(pixels.get());
        if (target.DrawImage(&source, 0, 0, 480, 480) == Ok)
            wallpaper = move(pixels);
    }

    Color accent{103, 244, 217}, white{243, 252, 255}, dim{164, 193, 204};
    Color blue{125, 193, 255}, track{30, 51, 61};
    Metrics data;
    FontFamily preferred{L"Sarasa Gothic SC"};
    const wchar_t* fontName = preferred.IsAvailable() ? L"Sarasa Gothic SC" : L"Microsoft YaHei UI";

    void text(const wstring& value, float x, float y, float size, Color color) {
        Font font(fontName, size, FontStyleBold, UnitPixel);
        StringFormat format(StringFormat::GenericTypographic());
        format.SetAlignment(StringAlignmentCenter);
        format.SetLineAlignment(StringAlignmentCenter);
        SolidBrush brush(color);
        g.DrawString(value.c_str(), -1, &font, PointF(x, y), &format, &brush);
    }

    void ring(float start, float span, float fraction, Color color) {
        Pen pen(track, 12);
        pen.SetStartCap(LineCapRound);
        pen.SetEndCap(LineCapRound);
        g.DrawArc(&pen, 26, 26, 428, 428, start, span);
        if (fraction <= 0) return;
        pen.SetColor(color);
        g.DrawArc(&pen, 26, 26, 428, 428, start, span * min(1.f, fraction));
    }

    struct Reading {
        wstring label, number, unit;
        float fraction;
    };

    // 与 Extensions 中的指标列表顺序一致。没有可靠量程的读数使用普通分隔线。
    Reading reading(int id, bool demo) {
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

    // 用同一字体测量数值与单位，让两者一起居中。
    float measure(const wstring& str, float size) {
        Font font(fontName, size, FontStyleBold, UnitPixel);
        RectF bounds{};
        g.MeasureString(str.c_str(), -1, &font, PointF(), StringFormat::GenericTypographic(), &bounds);
        return bounds.Width;
    }

    void grid(const vector<int>& ids, bool demo) {
        Pen rule(track, 2);
        g.DrawLine(&rule, 240, 62, 240, 418);
        g.DrawLine(&rule, 48, 240, 432, 240);
        for (int i = 0; i < int(ids.size()); ++i) {
            auto r = reading(ids[i], demo);
            bool right = i % 2 != 0;
            int row = i / 2;
            float y = 160.f + 160 * row;
            float x = 240 + (right ? 1 : -1) * 96.f;
            float span = 176.f;
            Color color = right ? blue : accent;
            float number = 62.f;
            float unit = 23.f;
            float a = measure(r.number, number), b = r.unit.empty() ? 0 : measure(r.unit, unit) + 5;
            float scale = min(1.f, span / (a + b));
            text(r.label, x, y - 30, 23.f, color);
            text(r.number, x - b * scale / 2, y + 13, number * scale, white);
            if (b > 0) text(r.unit, x + (a + 5) * scale / 2, y + 19, unit * scale, dim);
        }
    }

    void custom(const vector<int>& ids, bool demo) {
        if (ids.size() == 4) {
            grid(ids, demo);
            return;
        }
        int top = ids.empty() ? 7 : ids[0], bottom = ids.size() > 1 ? ids[1] : 0;
        auto first = reading(top, demo);
        if (!bottom) {
            ring(135, 270, first.fraction < 0 ? 1 : first.fraction, accent);
            text(first.label, 240, 126, 34, accent);
            text(first.number, 240, 230, min(136.f, 530.f / first.number.size()), white);
            text(first.unit, 240, 342, 44, dim);
            return;
        }
        Pen line(track, 2);
        g.DrawLine(&line, 106, 240, 374, 240);
        for (int i = 0; i < 2; ++i) {
            auto r = i ? reading(bottom, demo) : first;
            Color color = i ? blue : accent;
            ring(i ? 175 : 185, i ? -170 : 170, r.fraction < 0 ? 1 : r.fraction, color);
            text(r.label, 240, 98.f + i * 185, 28, color);
            // 数值和单位作为一组居中，网速切换量级时也保持间距。
            float width = measure(r.number, 80);
            float suffix = r.unit.empty() ? 0 : measure(r.unit, 25) + 10;
            float scale = min(1.f, 324.f / (width + suffix));
            text(r.number, 240 - suffix * scale / 2, 162.f + i * 185, 80 * scale, white);
            if (suffix > 0)
                text(r.unit, 240 + (width + 10) * scale / 2, 172.f + i * 185, 25 * scale, dim);
        }
    }

    bool draw(int mode, int angle, bool demo, vector<B>& frame, const vector<int>& ids = {}, const ProcessorSensors* sensors = nullptr) {
        g.ResetTransform();
        g.Clear(demo ? Color(0, 0, 0, 0) : Color(5, 11, 17));
        if (!demo && wallpaper) g.DrawImage(wallpaper.get(), 0, 0, 480, 480);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.TranslateTransform(240, 240);
        g.RotateTransform(float(angle));
        g.TranslateTransform(-240, -240);
        if (demo) {
            data = {{46, 78, 31, 54}, {28.4 * 1048576, 1.8 * 1048576}, {},
                    {46ULL << 30, 4ULL << 30}, 4.46, 7.5, 16.5, 34.6, 2220, 56, 168, {45, 32, 49}, 29.4};
        } else if (mode != 3) {
            data = readMetrics();
            if (sensors) sensors->read(data);
        }
        if (mode == 4) {
            custom(ids, demo);
        } else if (mode == 1) {
            int temp = data.temperature;
            bool hasTemp = temp >= 0;
            ring(135, 270, hasTemp ? temp / 100.f : 0, accent);
            text(L"显卡温度", 240, 120, 35, accent);
            text(hasTemp ? to_wstring(temp) + L"°" : L"--", 246, 224, 152, white);
            text(data.watts >= 0 ? to_wstring(data.watts) + L" W" : L"-- W", 240, 336, 44, dim);
            text(L"显卡功耗", 240, 391, 21, dim);
        } else if (mode == 2) {
            ring(185, 170, data.value[0] / 100.f, accent);
            ring(175, -170, data.value[1] / 100.f, blue);
            Pen separator(track, 2);
            g.DrawLine(&separator, 106, 240, 374, 240);
            for (int n = 0; n < 2; ++n) {
                double ghz = n ? data.gpuMHz / 1000. : data.cpuGHz;
                wchar_t value[32] = L"--";
                if (ghz > 0) swprintf_s(value, L"%.2f", ghz);
                text(n ? L"显卡频率" : L"处理器频率", 240, 100.f + 185 * n, 30, n ? blue : accent);
                text(value, 206, 163.f + 185 * n, 80, white);
                text(L"GHz", 330, 178.f + 185 * n, 25, dim);
            }
        } else {
            SYSTEMTIME t;
            GetLocalTime(&t);
            wchar_t time[16], date[24];
            swprintf_s(time, L"%02d:%02d", t.wHour, t.wMinute);
            swprintf_s(date, L"%04d  /  %02d  /  %02d", t.wYear, t.wMonth, t.wDay);
            ring(-90, 360, 1.f, accent);
            const wchar_t* day[] = {L"星期日", L"星期一", L"星期二", L"星期三", L"星期四", L"星期五", L"星期六"};
            text(demo ? L"星期日" : day[t.wDayOfWeek], 240, 139, 36, accent);
            text(demo ? L"10:32" : time, 240, 230, 116, white);
            text(demo ? L"2026  /  12  /  13" : date, 240, 332, 32, dim);
        }
        g.Flush(FlushIntentionSync);
        if (!demo) return Canvas::encode(image, frame);

        // 透明预览层交给编辑器合成，拖动背景滑块时无需反复启动绘制器。
        const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
        wstring path = mode == 4 ? L"dial-preview.png" : L"dial" + to_wstring(mode) + L".png";
        return image.Save(path.c_str(), &png) == Ok;
    }
};

template<class Stream>
vector<int> readItems(Stream& in) {
    vector<int> ids;
    int id;
    while (ids.size() < 4 && in >> id && id >= 1 && id <= 20) ids.push_back(id);
    return ids;
}

int customPreview(const wchar_t* args) {
    wistringstream in(args);
    auto ids = readItems(in);
    Dial dial;
    vector<B> data;
    return dial.draw(4, 0, true, data, ids) ? 0 : 1;
}

int previews() {
    Dial dial;
    vector<B> data;
    for (int i = 1; i <= 3; ++i) {
        if (!dial.draw(i, 0, true, data)) return 1;
    }
    return 0;
}
} // namespace Atmos
