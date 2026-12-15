#pragma once
#include <psapi.h>
#include <unordered_map>
#pragma comment(lib, "psapi.lib")

// 仅在某个页面需要时取样。共享快照不写日志，不保留进程路径或命令行。
namespace Insights {
struct Rank {
    wstring name;
    double value;
};
struct Snapshot {
    vector<int> cores;
    vector<Rank> cpu, memory;
};

class CoreMeter {
    PDH_HQUERY query = nullptr;
    vector<vector<PDH_HCOUNTER>> counters;

public:
    CoreMeter() {
        DWORD bytes = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &bytes);
        vector<BYTE> buffer(bytes);
        if (!GetLogicalProcessorInformationEx(RelationProcessorCore,
            reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()), &bytes)) return;
        if (PdhOpenQueryW(nullptr, 0, &query)) return;
        // 物理核心内的超线程取平均，避免把一个核心重复画成两个。
        for (DWORD offset = 0; offset < bytes;) {
            auto info = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data() + offset);
            offset += info->Size;
            counters.emplace_back();
            auto& core = info->Processor;
            for (WORD g = 0; g < core.GroupCount; ++g) {
                auto group = core.GroupMask[g];
                for (int bit = 0; bit < 64; ++bit) {
                    if (!(group.Mask & (1ULL << bit))) continue;
                    wstring path = L"\\Processor Information(" + to_wstring(group.Group) + L"," +
                                   to_wstring(bit) + L")\\% Processor Time";
                    PDH_HCOUNTER c;
                    if (!PdhAddEnglishCounterW(query, path.c_str(), 0, &c))
                        counters.back().push_back(c);
                }
            }
        }
        PdhCollectQueryData(query);
    }

    ~CoreMeter() { if (query) PdhCloseQuery(query); }

    vector<int> read() {
        vector<int> result;
        if (query) PdhCollectQueryData(query);
        for (auto& group : counters) {
            double sum = 0;
            int n = 0;
            for (auto counter : group) {
                PDH_FMT_COUNTERVALUE v{};
                if (!PdhGetFormattedCounterValue(counter, PDH_FMT_DOUBLE, nullptr, &v) && v.CStatus <= 1) {
                    sum += v.doubleValue;
                    ++n;
                }
            }
            result.push_back(n ? clamp(int(round(sum / n)), 0, 100) : -1);
        }
        return result;
    }
};

ULONGLONG ticks(FILETIME t) {
    return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}

// 同名进程各自排名。处理器按整机逻辑处理器数归一化，内存为当前工作集。
void processes(Snapshot& data) {
    static unordered_map<ULONGLONG, ULONGLONG> previous;
    static ULONGLONG last = 0;
    unordered_map<ULONGLONG, ULONGLONG> current;
    auto now = GetTickCount64();
    double elapsed = (now - last) * 10000. * GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    data.cpu.clear();
    data.memory.clear();
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (list == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W p{sizeof(p)};
    for (BOOL ok = Process32FirstW(list, &p); ok; ok = Process32NextW(list, &p)) {
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.th32ProcessID);
        if (!process) continue;
        wstring name = p.szExeFile;
        if (name.size() > 4 && !_wcsicmp(name.c_str() + name.size() - 4, L".exe")) name.resize(name.size() - 4);
        FILETIME created, exited, kernel, user;
        if (GetProcessTimes(process, &created, &exited, &kernel, &user)) {
            auto key = ticks(created) ^ (ULONGLONG(p.th32ProcessID) << 32);
            auto used = ticks(kernel) + ticks(user);
            current[key] = used;
            auto old = previous.find(key);
            if (old != previous.end() && used > old->second && elapsed > 0)
                data.cpu.push_back({name, 100. * (used - old->second) / elapsed});
        }
        PROCESS_MEMORY_COUNTERS mem{sizeof(mem)};
        if (GetProcessMemoryInfo(process, &mem, sizeof(mem)))
            data.memory.push_back({name, mem.WorkingSetSize / 1048576.});
        CloseHandle(process);
    }
    CloseHandle(list);
    previous.swap(current);
    last = now;
    for (auto* rows : {&data.cpu, &data.memory}) {
        sort(rows->begin(), rows->end(), [](auto& a, auto& b) { return a.value > b.value; });
        if (rows->size() > 5) rows->resize(5);
    }
}

Snapshot read(bool cores, bool ranks, bool demo) {
    if (demo) {
        Snapshot example;
        for (int i = 0; i < 24; ++i) example.cores.push_back((i * 37 + 12) % 97);
        example.cpu = {{L"Studio", 25.6}, {L"Browser", 13.2}, {L"Player", 7.5}, {L"Explorer", 3.1}, {L"Music", 1.7}};
        example.memory = {{L"Browser", 3174}, {L"Studio", 2110}, {L"Player", 764}, {L"Music", 314}, {L"Explorer", 153}};
        return example;
    }
    static mutex gate;
    static Snapshot cache;
    static ULONGLONG nextCores = 0, nextRanks = 0;
    lock_guard<mutex> lock(gate);
    auto now = GetTickCount64();
    if (cores && now >= nextCores) {
        static CoreMeter meter;
        cache.cores = meter.read();
        nextCores = now + 900;
    }
    if (ranks && now >= nextRanks) {
        processes(cache);
        nextRanks = now + 900;
    }
    return cache;
}

wstring amount(double value, bool memory) {
    wchar_t buf[48];
    if (!memory) swprintf_s(buf, L"%.1f%%", value);
    else if (value < 1024) swprintf_s(buf, L"%.0f MB", value);
    else swprintf_s(buf, L"%.1f GB", value / 1024);
    return buf;
}

void write(Graphics& g, const wstring& text, RectF area, float size, Color color,
           StringAlignment align = StringAlignmentNear) {
    static const bool sarasa = FontFamily(L"Sarasa Gothic SC").IsAvailable();
    Font f(sarasa ? L"Sarasa Gothic SC" : L"Microsoft YaHei UI", size, FontStyleBold, UnitPixel);
    SolidBrush brush(color);
    StringFormat format;
    format.SetFormatFlags(StringFormatFlagsNoWrap);
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    format.SetAlignment(align);
    format.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(text.c_str(), -1, &f, area, &format, &brush);
}

void grid(Graphics& g, const vector<int>& cores, RectF area, int cols, bool numbers) {
    if (cores.empty()) return;
    int rows = (int(cores.size()) + cols - 1) / cols;
    float w = area.Width / cols, h = area.Height / rows;
    float pad = min(w, h) * .06f;
    Pen edge(Color(100, 125, 209, 221), min(1.4f, pad));
    for (int i = 0; i < int(cores.size()); ++i) {
        int pct = cores[i];
        RectF cell(area.X + i % cols * w + pad, area.Y + i / cols * h + pad, w - 2 * pad, h - 2 * pad);
        SolidBrush bg(Color(220, 21, 42, 52));
        g.FillRectangle(&bg, cell);
        Color shade = pct >= 85 ? Color(238, 92, 146) : Color(58, 220, 195);
        SolidBrush fill(Color(numbers ? 146 : 255, shade.GetR(), shade.GetG(), shade.GetB()));
        float bar = cell.Height * max(0, pct) / 100.f;
        g.FillRectangle(&fill, cell.X, cell.GetBottom() - bar, cell.Width, bar);
        g.DrawRectangle(&edge, cell);
        if (numbers && min(w, h) >= 20)
            write(g, pct < 0 ? L"–" : to_wstring(pct), cell, min(22.f, min(h * .55f, w * .41f)),
                  Color(245, 252, 255), StringAlignmentCenter);
    }
}

// 三种详细视图共用布局逻辑。圆屏把文字限制在圆内，长屏沿用出口区宽度。
void draw(Graphics& g, int page, bool circle, bool demo, Color accent) {
    bool cores = page == 1, memory = page == 3;
    auto sample = read(cores, !cores, demo);
    RectF area = circle ? RectF(73, 72, 334, 316) : RectF(82, 244, 500, 162);
    Color white(241, 250, 254);
    auto title = cores ? L"逐核负载  ·  %" : memory ? L"内存占用" : L"处理器占用";
    write(g, title, circle ? RectF(95, 62, 290, 50) : RectF(82, 240, 500, 39),
          circle ? 29.f : 26.f, accent, circle ? StringAlignmentCenter : StringAlignmentNear);
    if (cores) {
        int n = int(sample.cores.size());
        int cols = max(1, int(ceil(sqrt(n * (circle ? 1.4 : 3.7)))));
        if (n == 24) cols = circle ? 6 : 8;
        grid(g, sample.cores, circle ? RectF(82, 128, 316, 238) : RectF(82, 284, 500, 124), cols, true);
        return;
    }
    auto& list = memory ? sample.memory : sample.cpu;
    int limit = circle ? 5 : 3;
    int height = circle ? 51 : 42;
    if (list.empty()) write(g, L"正在采样…", RectF(area.X, 225, area.Width, 78), 22, white, StringAlignmentCenter);
    for (int i = 0; i < min(limit, int(list.size())); ++i) {
        float y = float((circle ? 123 : 279) + i * height);
        float x = area.X + (circle && i == 4 ? 12 : 0);
        float width = area.Width - 2 * (x - area.X);
        float amountWidth = circle ? 110.f : 140.f;
        write(g, list[i].name, RectF(x, y, width - amountWidth, float(height)), circle ? 22.f : 25.f, white);
        write(g, amount(list[i].value, memory), RectF(x + width - amountWidth, y, amountWidth, float(height)),
              circle ? 21.f : 24.f, accent, StringAlignmentFar);
    }
}
} // namespace Insights
