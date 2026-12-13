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

// 下标 0 用 Cloudflare 查询出口地区，1 到 4 的顺序与画面上的四个站点图标一致。
Probe probe(int i) {
    const wchar_t* host[] = {L"www.cloudflare.com", L"www.google.com", L"www.youtube.com",
                             L"github.com", L"chatgpt.com"};
    const wchar_t* path[] = {L"/cdn-cgi/trace", L"/generate_204", L"/generate_204", L"/", L"/"};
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
    HttpHandle con{WinHttpConnect(session.h, host[i], 443, 0)};
    if (!con.h) {
        return out;
    }
    HttpHandle req{WinHttpOpenRequest(con.h, (i == 0 || i == 4) ? L"GET" : L"HEAD", path[i],
                                      nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE)};
    if (!req.h) {
        return out;
    }
    DWORD flags = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS;
    WinHttpSetOption(req.h, WINHTTP_OPTION_DISABLE_FEATURE, &flags, sizeof(flags));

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
        if (out.code == 403 || out.code == 429) {
            out.ms = -3;
        }
        return out;
    }

    // 只有地区查询和 ChatGPT 检测需要读取正文。地区只保留 loc，网页标题匹配也只表示首页可达。
    if (i == 0 || i == 4) {
        string body;
        char buf[4096];
        DWORD n;
        while (body.size() < 65536 && WinHttpReadData(req.h, buf, sizeof(buf), &n) && n) {
            body.append(buf, n);
            if (i == 4 && body.find("<title>ChatGPT") != string::npos) {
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
        } else if (body.find("<title>ChatGPT") == string::npos) {
            out.ms = -3;
            return out;
        }
    }
    out.ms = elapsed;
    return out;
}

struct Network {
    Probe result[5];
    future<Probe> jobs[5];
    ULONGLONG next = 0;
    unique_ptr<Bitmap> flag;
    wstring name;

    // 每分钟并发发起一轮请求。只取已完成的结果，避免阻塞绘图。
    void update(bool region = true, bool sites = true) {
        auto now = GetTickCount64();
        if (now >= next) {
            for (int i = 0; i < 5; i++) {
                if ((i == 0 ? region : sites) && !jobs[i].valid()) {
                    jobs[i] = async(launch::async, probe, i);
                }
            }
            next = now + 60000;
        }
        for (int i = 0; i < 5; i++) {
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
