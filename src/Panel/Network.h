#include <winhttp.h>
#include <future>
#include <memory>
#pragma comment(lib, "winhttp.lib")

// ms 非负时表示毫秒数。-1 等待首次结果，-2 请求失败，-3 需要进一步验证。
struct Probe {
    int ms = -1;
    DWORD code = 0;
    wstring country;
};

// 离开作用域时自动关闭 WinHTTP 句柄，包括请求中途失败的情况。
struct HttpHandle {
    HINTERNET h;

    ~HttpHandle() {
        if (h) {
            WinHttpCloseHandle(h);
        }
    }
};

// 第 0 项只取出口地区，其他项的顺序与预设位标记及选择窗口一致。
struct Endpoint {
    const wchar_t* host;
    const wchar_t* path;
    const char* title;
    const wchar_t* icon;
};

constexpr Endpoint endpoints[] = {{L"www.cloudflare.com", L"/cdn-cgi/trace", nullptr, L""},
                                  {L"www.google.com", L"/generate_204", nullptr, L"google"},
                                  {L"www.youtube.com", L"/generate_204", nullptr, L"youtube"},
                                  {L"github.com", L"/", nullptr, L"github"},
                                  {L"chatgpt.com", L"/", "ChatGPT", L"chatgpt"},
                                  {L"claude.ai", L"/login", "Claude", L"claude"},
                                  {L"gemini.google.com", L"/", "Gemini", L"gemini"},
                                  {L"www.cloudflare.com", L"/", "Cloudflare", L"cloudflare"},
                                  {L"www.microsoft.com", L"/en-us/", "Microsoft", L"microsoft"},
                                  {L"x.com", L"/", "X", L"x"},
                                  {L"telegram.org", L"/", "Telegram", L"telegram"},
                                  {L"discord.com", L"/", "Discord", L"discord"}};
constexpr int serviceCount = sizeof(endpoints) / sizeof(endpoints[0]) - 1;

Probe probe(int i) {
    const auto& site = endpoints[i];
    Probe out;
    out.ms = -2;
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG cfg = {};
    WinHttpGetIEProxyConfigForCurrentUser(&cfg);
    HttpHandle session{WinHttpOpen(L"DalanPanel/1.0",
                                   cfg.lpszProxy ? WINHTTP_ACCESS_TYPE_NAMED_PROXY
                                                 : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                   cfg.lpszProxy, cfg.lpszProxyBypass, 0)};
    GlobalFree(cfg.lpszProxy);
    GlobalFree(cfg.lpszProxyBypass);
    GlobalFree(cfg.lpszAutoConfigUrl);
    if (!session.h) {
        return out;
    }
    WinHttpSetTimeouts(session.h, 3500, 3500, 3500, 4500);
    HttpHandle con{WinHttpConnect(session.h, site.host, 443, 0)};
    if (!con.h) {
        return out;
    }
    HttpHandle req{WinHttpOpenRequest(con.h, (i == 0 || site.title) ? L"GET" : L"HEAD", site.path,
                                      nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE)};
    if (!req.h) {
        return out;
    }
    DWORD flags = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS;
    WinHttpSetOption(req.h, WINHTTP_OPTION_DISABLE_FEATURE, &flags, sizeof(flags));

    // Gemini 的标题位于页面较后的位置。协商压缩传输，读到标题即停止。
    DWORD compression = WINHTTP_DECOMPRESSION_FLAG_GZIP | WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
    WinHttpSetOption(req.h, WINHTTP_OPTION_DECOMPRESSION, &compression, sizeof(compression));

    // 计时从发送请求开始，收到响应头就停止。因此这里展示的是 HTTPS 请求耗时。
    auto start = chrono::steady_clock::now();
    if (!WinHttpSendRequest(req.h, nullptr, 0, nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(req.h, nullptr)) {
        return out;
    }
    int elapsed =
        (int)chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - start)
            .count();
    DWORD len = sizeof(out.code);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                        &out.code, &len, nullptr);
    if (out.code != ((i == 1 || i == 2) ? 204 : 200)) {
        if ((out.code >= 300 && out.code < 400) || out.code == 401 || out.code == 403 ||
            out.code == 429) {
            out.ms = -3;
        }
        return out;
    }

    // 只对需要校验标题的站点和地区查询读取正文。地区只保留 loc，网页标题匹配也只表示首页可达。
    if (i == 0 || site.title) {
        string body;
        char buf[4096];
        DWORD n;
        while (body.size() < (i == 6 ? 1572864 : 65536) &&
               WinHttpReadData(req.h, buf, sizeof(buf), &n) && n) {
            body.append(buf, n);
            if (site.title && body.find("</title>", body.size() > n + 8 ? body.size() - n - 8
                                                                        : 0) != string::npos) {
                break;
            }
        }
        if (!i) {
            auto field = [&](string key) {
                auto p = body.find(key);
                if (p == string::npos) {
                    return wstring();
                }
                p += key.size();
                auto s = body.substr(p, body.find_first_of("\r\n", p) - p);
                return wstring(s.begin(), s.end());
            };
            out.country = field("loc=");
            if (out.country.size() != 2) {
                return Probe{-2};
            }
        } else {
            auto begin = body.find("<title");
            auto end = body.find("</title>", begin);
            if (begin == string::npos || end == string::npos ||
                body.substr(begin, end - begin).find(site.title) == string::npos) {
                out.ms = -3;
                return out;
            }
        }
    }
    out.ms = elapsed;
    return out;
}

struct Network {
    Probe result[serviceCount + 1];
    future<Probe> jobs[serviceCount + 1];
    ULONGLONG next = 0;
    unique_ptr<Bitmap> flag;
    wstring name;

    // 每分钟并发发起一轮请求。只取已完成的结果，避免阻塞绘图。
    void update(bool region, int services) {
        auto now = GetTickCount64();
        if (now >= next) {
            for (int i = 0; i <= serviceCount; i++) {
                if ((i == 0 ? region : (services & (1 << (i - 1)))) && !jobs[i].valid()) {
                    jobs[i] = async(launch::async, probe, i);
                }
            }
            next = now + 60000;
        }
        for (int i = 0; i <= serviceCount; i++) {
            if (!jobs[i].valid() ||
                (jobs[i].wait_for(chrono::seconds(0)) != future_status::ready)) {
                continue;
            }
            result[i] = jobs[i].get();
            auto& p = result[i];
            logmsg("Probe " + to_string(i) + " HTTP " + to_string(p.code) + " ms " +
                   to_string(p.ms));
            if (i == 0) {
                flag.reset();
                name = p.country;
                if (p.ms >= 0) {
                    // 名称超过五个字符时沿用地区代码，给右侧时钟留出空间。
                    const wchar_t* names[][2] = {
#include "Regions.inc"
                    };
                    for (auto& r : names) {
                        if (p.country == r[0] && wcslen(r[1]) <= 5) {
                            name = r[1];
                            break;
                        }
                    }
                    flag = make_unique<Bitmap>((L"flags\\" + p.country + L".png").c_str());
                    if (flag->GetLastStatus() != Ok) {
                        flag.reset();
                    }
                }
            }
        }
    }
};
