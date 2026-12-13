using System;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Security.Cryptography;

namespace MikuPulse;

// 发布版只需要一个入口 EXE。后台程序与资源首次运行时释放到当前用户目录。
// 配置、用户图片和日志均不在内置资源包里，升级时保留。
static class Package
{
    public static void Prepare()
    {
        using var data = Assembly.GetExecutingAssembly().GetManifestResourceStream("Panel.zip")!;
        // 升级时沿用现有数据目录，保留预设、导入的壁纸和后台程序路径。
        string root = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        string legacy = Path.Combine(root, "DalanPanel");
        string folder = Directory.Exists(legacy) ? legacy : Path.Combine(root, "MikuPulse");
        Directory.CreateDirectory(folder);
        Directory.SetCurrentDirectory(folder);
        Preset.Write("editor.txt", Environment.ProcessPath!);

        string hash = Convert.ToHexString(SHA256.HashData(data));
        data.Position = 0;
        using var zip = new ZipArchive(data, ZipArchiveMode.Read);
        if (File.Exists("package.id") && File.ReadAllText("package.id") == hash &&
            System.Linq.Enumerable.All(zip.Entries, e => File.Exists(e.FullName)))
            return;

        bool resume = false;
        foreach (var process in Process.GetProcessesByName("Panel"))
        {
            using (process)
            {
                string? path;
                try { path = process.MainModule?.FileName; }
                catch { continue; }
                if (!string.Equals(path, Path.GetFullPath("Panel.exe"), StringComparison.OrdinalIgnoreCase))
                    continue;
                process.Kill();
                process.WaitForExit();
                resume = true;
            }
        }

        zip.ExtractToDirectory(folder, true);
        File.WriteAllText("package.id", hash);
        if (resume) Process.Start(Path.GetFullPath("Panel.exe"));
    }
}
