#pragma once
#include <fstream>

// 设置窗口把当前预设写成一行。预览读取 draft.txt，实屏只读取 active.txt。
// 图片只用本地编号引用。切换预设时无需复制图片，也不会依赖导入前的原文件。
struct Display {
    int layout = 0, mask = 255, crop = 50, shade = 74, right = 0, accent = 0;
    int zoom = 100;
    string image = "default", revision = "default";

    enum Block {
        Cpu = 1,
        Gpu = 2,
        Vram = 4,
        Ram = 8,
        Region = 16,
        Clock = 32,
        Sites = 64,
        Traffic = 128
    };

    bool show(int block) const {
        return layout != 2 && (mask & block);
    }

    bool read(const char* path) {
        ifstream in(path);
        if (!(in >> layout >> mask >> crop >> shade >> right >> accent >> image >> revision)) {
            return false;
        }
        // 最后两列是预设 ID 和缩放百分比，旧配置没有缩放列。
        string id;
        if (!(in >> id >> zoom)) {
            zoom = 100;
        }
        return zoom >= 70 && zoom <= 145 && layout >= 0 && layout <= 2 && mask >= 0 &&
               mask <= 255 && crop >= 0 && crop <= 100 && shade >= 0 && shade <= 100 &&
               (right == 0 || right == 1) && accent >= 0 && accent < 5 &&
               (image == "default" ||
                (image.size() == 32 &&
                 image.find_first_not_of("0123456789abcdef") == string::npos));
    }

    wstring wallpaper() const {
        return image == "default" ? L"Default.png"
                                  : L"Wallpapers\\" + wstring(image.begin(), image.end()) + L".png";
    }
};
