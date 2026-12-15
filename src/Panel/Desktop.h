#pragma once
#include <dwmapi.h>
#include <sstream>
#pragma comment(lib, "dwmapi.lib")

// 与托盘共用消息循环。桌面看板不依赖设置窗口或 USB 连接。
namespace Desktop {
constexpr wchar_t windowClass[] = L"MikuPulse.Desktop";
enum Command { Toggle = 10, Line, DoubleRow, Logo, Curve, Speeds, Pin, Reset, Size60, Size70, Size85, Size100, Size125 };
HWND widget;
HICON portrait;
bool visible = false, twoRows = false, pinned = true, logo = true, curve = false;
int scale = 70;
constexpr UINT speeds = 3u << 11;
ULONGLONG metrics = speeds;
// 记录靠近工作区边缘的那个角。临时缩放或限制窗口范围不改写用户的定位。
POINT position{CW_USEDEFAULT, CW_USEDEFAULT};
int anchor = -1; // 旧配置只有左上角。位 0 表示靠右，位 1 表示靠下。
bool dragging = false;

void rememberCorner(RECT rect, RECT area) {
    bool right = area.right - rect.right < rect.left - area.left;
    bool bottom = area.bottom - rect.bottom < rect.top - area.top;
    anchor = (right ? 1 : 0) | (bottom ? 2 : 0);
    position = {right ? rect.right - 1 : rect.left, bottom ? rect.bottom - 1 : rect.top};
}
Metrics sample;
atomic<UINT> requested{0};
atomic<int> processor[3] = {-1, -1, -1};
mutex networkLock;
Probe results[serviceCount + 1];
bool demo = false;

void publishNetwork(const Network& net) {
    lock_guard<mutex> lock(networkLock);
    copy(net.result, net.result + serviceCount + 1, results);
}

void save() {
    ofstream out("desktop.txt");
    out << visible << ' ' << twoRows << ' ' << 3 << ' ' << pinned << ' '
        << position.x << ' ' << position.y << ' ' << scale << ' ' << logo << ' ' << curve << ' ' << metrics << ' ' << anchor;
}

struct Cell { int id, x, y, width; };
vector<Cell> cells;

// 按行排布，单独计算每列所需宽度。只有上下行速度需要曲线宽度。
SIZE layout() {
    vector<int> ids;
    for (int id = 1; id <= 35; ++id)
        if (metrics & (1ULL << (id - 1))) ids.push_back(id);
    int rows = twoRows && ids.size() > 1 ? 2 : 1;
    int cols = (int(ids.size()) + rows - 1) / rows;
    int x = logo ? (rows == 2 ? 58 : 42) : 4;
    cells.clear();
    for (int col = 0; col < cols; ++col) {
        int width = 0;
        for (int i = col; i < int(ids.size()); i += cols) {
            int id = ids[i];
            int space = id > 32 ? 222 : (id == 12 || id == 13) ? (curve ? 204 : 136) :
                        (id >= 22 ? 144 : id == 16 || id == 21 ? 122 : 187);
            width = max(width, space);
        }
        for (int i = col; i < int(ids.size()); i += cols)
            cells.push_back({ids[i], x, rows == 1 ? 21 : 23 + i / cols * 36, width});
        x += width;
    }
    return {x + 3, rows == 2 ? 82L : 42L};
}

// 保存屏幕坐标，尺寸按当前显示器的缩放比例计算。
void place() {
    bool reset = position.x == CW_USEDEFAULT;
    MONITORINFO info{sizeof(info)};
    HMONITOR monitor = reset ? MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY)
                             : MonitorFromPoint(position, MONITOR_DEFAULTTONEAREST);
    GetMonitorInfoW(monitor, &info);
    auto area = info.rcWork;
    int dpi = GetDpiForWindow(widget);
    SIZE size = layout();
    int width = MulDiv(size.cx, dpi * scale, 9600), height = MulDiv(size.cy, dpi * scale, 9600);
    if (width > area.right - area.left) {
        width = area.right - area.left;
        height = MulDiv(width, size.cy, size.cx);
    }
    if (reset) {
        int gap = MulDiv(18, dpi, 96);
        anchor = 3;
        position = {area.right - gap - 1, area.bottom - gap - 1};
    } else if (anchor < 0) {
        rememberCorner({position.x, position.y, position.x + width, position.y + height}, area);
    }
    LONG x = position.x - ((anchor & 1) ? width - 1 : 0);
    LONG y = position.y - ((anchor & 2) ? height - 1 : 0);
    x = max(area.left, min(x, area.right - width));
    y = max(area.top, min(y, area.bottom - height));
    SetWindowPos(widget, pinned ? HWND_TOPMOST : HWND_NOTOPMOST, x, y,
                 width, height, SWP_NOACTIVATE);
    InvalidateRect(widget, nullptr, FALSE);
}

// 设置页与浮窗复用绘制代码，预览只使用固定示例数据。
void draw(Bitmap& buffer) {
    SIZE size = layout();
    Graphics g(&buffer);
    g.ScaleTransform(float(buffer.GetWidth()) / size.cx, float(buffer.GetHeight()) / size.cy);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    LinearGradientBrush bg(Point(0, 0), Point(int(size.cx), 0), Color(18, 56, 63), Color(14, 22, 32));
    g.FillRectangle(&bg, 0, 0, int(size.cx), int(size.cy));
    if (logo) {
        Bitmap icon(portrait);
        int side = size.cy > 42 ? 46 : 32;
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.DrawImage(&icon, 6, int(size.cy - side) / 2, side, side);
    }

    FontFamily sarasa(L"Sarasa Gothic SC");
    const wchar_t* face = sarasa.IsAvailable() ? L"Sarasa Gothic SC" : L"Microsoft YaHei UI";
    auto text = [&](const wstring& value, float x, float y, float px, Color color, bool right) {
        Font font(face, px, FontStyleBold, UnitPixel);
        StringFormat format(StringFormat::GenericTypographic());
        format.SetAlignment(right ? StringAlignmentFar : StringAlignmentNear);
        format.SetLineAlignment(StringAlignmentCenter);
        SolidBrush ink(color);
        g.DrawString(value.c_str(), -1, &font, PointF(x, y), &format, &ink);
    };
    Pen separator(Color(49, 73, 85), 1);
    Color white(244, 251, 255), muted(172, 198, 211), mint(96, 246, 215);
    if (size.cy > 42) g.DrawLine(&separator, cells.front().x + 6, 41, int(size.cx) - 10, 41);
    Insights::Snapshot detail;
    if (metrics >> 32) detail = Insights::read((metrics >> 32) & 1, (metrics >> 33) != 0, demo);
    for (auto cell : cells) {
        int id = cell.id, x = cell.x + 10, y = cell.y;
        if (cell.x != cells.front().x)
            g.DrawLine(&separator, cell.x - 2, y - 10, cell.x - 2, y + 10);
        if (id == 33) {
            text(L"逐核", x, float(y), 13, mint, false);
            Insights::grid(g, detail.cores, RectF(x + 36.f, y - 12.f, 164, 24),
                           max(1, (int(detail.cores.size()) + 1) / 2), false);
            continue;
        }
        if (id == 34 || id == 35) {
            auto& rows = id == 34 ? detail.cpu : detail.memory;
            text(id == 34 ? L"处理器" : L"内存", x - 3.f, float(y), 12, mint, false);
            Insights::write(g, rows.empty() ? L"采样中" : rows.front().name,
                            RectF(x + 39.f, y - 15.f, 94, 30), 13, white);
            if (!rows.empty()) text(Insights::amount(rows.front().value, id == 35), x + 201.f, float(y), 13, white, true);
            continue;
        }
        if (id >= 21) {
            const wchar_t* labels[] = {L"出口", L"Google", L"YouTube", L"GitHub", L"ChatGPT",
                L"Claude", L"Gemini", L"Cloudflare", L"Microsoft", L"X", L"Telegram", L"Discord"};
            lock_guard<mutex> lock(networkLock);
            auto& p = results[id - 21];
            wstring value = id == 21 ? (demo ? L"JP" : p.country) :
                demo ? L"128 ms" : p.ms >= 0 ? to_wstring(p.ms) + L" ms" :
                p.ms == -3 ? L"待验证" : p.ms == -2 ? L"不可达" : L"…";
            text(labels[id - 21], x - 3.f, float(y), 12, mint, false);
            text(value.empty() ? L"—" : value, cell.x + cell.width - 10.f, float(y), 14, white, true);
            continue;
        }
        auto r = formatReading(sample, id, demo);
        if (id != 12 && id != 13) {
            text(r.label, x - 2.f, float(y), 13, mint, false);
            float end = float(cell.x + cell.width - 12);
            float unit = r.unit.empty() ? 0.f : r.unit == L"%" ? 17.f : r.unit == L"GHz" ? 30.f : 22.f;
            float font = r.number.size() > 7 ? 13.f : 17.f;
            text(r.number, end - unit, float(y), font, white, true);
            text(r.unit, end, y + 1.f, 12, muted, true);
            continue;
        }
        int i = id - 12;
        Color accent = i ? Color(255, 113, 166) : mint;
        Pen pen(accent, 2);
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        int dir = i ? -1 : 1;
        g.DrawLine(&pen, x, y - 6, x, y + 6);
        for (int dx : {-5, 5}) g.DrawLine(&pen, x, y + dir * 6, x + dx, y + dir);
        text(r.number, x + 76.f, float(y), 18, white, true);
        text(r.unit, x + 81.f, y + 1.f, 12, muted, false);
        if (curve) {
            auto& data = sample.history[i];
            double peak = max(1024., *max_element(data, data + 36));
            PointF points[36];
            for (int j = 0; j < 36; ++j)
                points[j] = PointF(x + 125.f + 1.6f * j, float(y + 8 - 16 * data[j] / peak));
            pen.SetLineJoin(LineJoinRound);
            g.DrawLines(&pen, points, 36);
        }
    }
}

void decode(UINT flags, ULONGLONG mask) {
    visible = flags & 1;
    twoRows = flags & 2;
    pinned = flags & 4;
    logo = flags & 8;
    curve = flags & 16;
    scale = clamp(int(flags >> 8), 50, 150);
    metrics = mask ? mask : speeds;
}

int preview(const wchar_t* args) {
    UINT flags;
    ULONGLONG mask;
    wistringstream input(args);
    if (!(input >> flags >> mask)) return 1;
    decode(flags, mask);
    demo = true;
    portrait = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 128, 128, 0);
    sample = {{46, 78, 31, 54}, {28.4 * 1048576, 1.8 * 1048576}, {},
              {46ULL << 30, 4ULL << 30}, 4.46, 7.5, 16.5, 34.6, 2220, 56, 168, {45, 32, 49}, 29.4};
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 36; ++j)
            sample.history[i][j] = sample.speed[i] * (.2 + .32 * abs(sin(j * .66 + i)) +
                                                      (j % 9 == i + 3 ? .48 : 0));
    const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
    SIZE size = layout();
    Bitmap image(size.cx * 2, size.cy * 2, PixelFormat32bppRGB);
    draw(image);
    DestroyIcon(portrait);
    return image.Save(L"desktop-preview.png", &png) == Ok ? 0 : 1;
}

void paint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT r;
    GetClientRect(hwnd, &r);
    Bitmap buffer(r.right, r.bottom, PixelFormat32bppRGB);
    draw(buffer);
    {
        Graphics screen(dc);
        screen.DrawImage(&buffer, 0, 0);
    }
    EndPaint(hwnd, &ps);
}

void refresh() {
    sample = readMetrics();
    for (int i = 0; i < 3; ++i) sample.processor[i] = processor[i].load();
}

// 只比较前台窗口的客户区和看板所在的整块屏幕，普通最大化窗口仍保留看板。
bool fullscreenOnBoardMonitor() {
    HWND front = GetForegroundWindow();
    if (!front || front == widget || front == GetShellWindow() || front == GetDesktopWindow())
        return false;
    wchar_t name[64]{};
    GetClassNameW(front, name, 64);
    if (!wcscmp(name, L"WorkerW") || !wcscmp(name, L"Progman")) return false;

    MONITORINFO info{sizeof(info)};
    RECT client{};
    if (!GetMonitorInfoW(MonitorFromWindow(widget, MONITOR_DEFAULTTONEAREST), &info) ||
        !GetClientRect(front, &client)) return false;
    MapWindowPoints(front, nullptr, reinterpret_cast<POINT*>(&client), 2);
    const RECT& screen = info.rcMonitor;
    return client.left <= screen.left && client.top <= screen.top &&
           client.right >= screen.right && client.bottom >= screen.bottom;
}

void updateBoard() {
    // 临时隐藏不改开关和位置，也不重启与圆屏共用的传感器。
    if (!visible || fullscreenOnBoardMonitor()) {
        if (IsWindowVisible(widget)) ShowWindow(widget, SW_HIDE);
        return;
    }
    refresh();
    InvalidateRect(widget, nullptr, FALSE);
    if (!IsWindowVisible(widget)) ShowWindow(widget, SW_SHOWNOACTIVATE);
}

void apply() {
    requested = visible ? UINT(metrics) : 0;
    if (visible) {
        place();
        SetTimer(widget, 1, 1000, nullptr);
    } else {
        KillTimer(widget, 1);
    }
    updateBoard();
}

// 仅更新用户能在设置页调整的字段，保留拖动得到的显示器坐标。
void configure(UINT flags, ULONGLONG mask) {
    decode(flags, mask);
    apply();
    save();
}

void execute(UINT command) {
    switch (command) {
    case Toggle: visible = !visible; break;
    case Line: twoRows = false; break;
    case DoubleRow: twoRows = true; break;
    case Logo: logo = !logo; break;
    case Curve: curve = !curve; break;
    case Speeds: metrics = speeds; break;
    case Pin: pinned = !pinned; break;
    case Reset: position.x = CW_USEDEFAULT; break;
    case Size60: scale = 60; break;
    case Size70: scale = 70; break;
    case Size85: scale = 85; break;
    case Size100: scale = 100; break;
    case Size125: scale = 125; break;
    default: return;
    }
    apply();
    save();
}

void menu() {
    HMENU popup = CreatePopupMenu();
    auto item = [&](int id, const wchar_t* label, bool on = false) {
        AppendMenuW(popup, on ? MF_CHECKED : MF_STRING, id, label);
    };
    item(Line, L"单排", !twoRows);
    item(DoubleRow, L"双排", twoRows);
    item(Logo, L"显示初音图标", logo);
    item(Curve, L"网速曲线", curve);
    AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
    item(Speeds, L"只看网速", metrics == speeds);
    HMENU sizes = CreatePopupMenu();
    int id = Size60;
    for (int percent : {60, 70, 85, 100, 125}) {
        wstring label = to_wstring(percent) + L"%";
        AppendMenuW(sizes, scale == percent ? MF_CHECKED : MF_STRING, id++, label.c_str());
    }
    wstring caption = L"大小    " + to_wstring(scale) + L"%";
    AppendMenuW(popup, MF_POPUP, (UINT_PTR)sizes, caption.c_str());
    item(Pin, L"始终置顶", pinned);
    item(Reset, L"重置位置");
    item(Toggle, visible ? L"隐藏看板" : L"显示看板");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(widget);
    UINT choice = TrackPopupMenu(popup, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, widget, nullptr);
    DestroyMenu(popup);
    execute(choice);
}

LRESULT CALLBACK handle(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_TIMER:
        updateBoard();
        return 0;
    case WM_PAINT: paint(hwnd); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN:
        SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, GetMessagePos());
        return 0;
    case WM_ENTERSIZEMOVE:
        dragging = true;
        return 0;
    case WM_EXITSIZEMOVE: {
        dragging = false;
        RECT rect;
        GetWindowRect(hwnd, &rect);
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info);
        rememberCorner(rect, info.rcWork);
        place();
        save();
        return 0;
    }
    case WM_DPICHANGED:
        if (dragging) {
            const auto* rect = reinterpret_cast<const RECT*>(l);
            SetWindowPos(hwnd, nullptr, rect->left, rect->top, rect->right - rect->left,
                         rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
        } else if (widget && visible) place();
        return 0;
    case WM_SETTINGCHANGE:
    case WM_DISPLAYCHANGE:
        if (visible) place();
        return 0;
    case WM_CONTEXTMENU: menu(); return 0;
    case WM_CLOSE:
        if (visible) execute(Toggle);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

void start(HINSTANCE instance) {
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpszClassName = windowClass;
    wc.lpfnWndProc = handle;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    widget = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, windowClass, L"MikuPulse · 网速",
                             WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    portrait = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, 128, 128, 0);
    int round = 2;
    DwmSetWindowAttribute(widget, 33, &round, sizeof(round));
    COLORREF line = RGB(51, 108, 116);
    DwmSetWindowAttribute(widget, 34, &line, sizeof(line));
    ifstream config("desktop.txt");
    int legacy = 3;
    config >> visible >> twoRows >> legacy >> pinned >> position.x >> position.y >> scale;
    if (!(config >> logo >> curve >> metrics)) {
        curve = twoRows;
        metrics = UINT(legacy) << 11;
    }
    config >> anchor;
    config.close();
    apply();
    save();
}

void stop() {
    DestroyWindow(widget);
    DestroyIcon(portrait);
}
} // namespace Desktop
