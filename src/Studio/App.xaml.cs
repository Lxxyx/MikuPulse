using System;
using System.IO;
using System.Threading;
using System.Runtime.InteropServices;
using System.Diagnostics;
using System.Windows;

namespace MikuPulse;

public partial class App : Application
{
    private Mutex? instance;

    [DllImport("user32.dll")]
    static extern bool SetForegroundWindow(IntPtr window);

    [DllImport("user32.dll")]
    static extern bool ShowWindow(IntPtr window, int command);

    protected override void OnStartup(StartupEventArgs e)
    {
        // 传感器进程不打开设置窗口，也不解压资源或修改用户设置。
        if (e.Args.Length == 2 && e.Args[0] == "/cpu" && int.TryParse(e.Args[1], out int id))
        {
            ProcessorSensors.Run(id);
            Shutdown();
            return;
        }
        Directory.SetCurrentDirectory(AppContext.BaseDirectory);
        instance = new Mutex(true, @"Local\MikuPulse.Editor", out bool first);
        if (!first)
        {
            foreach (var other in Process.GetProcessesByName(Process.GetCurrentProcess().ProcessName))
            {
                if (other.Id == Environment.ProcessId || other.MainWindowHandle == IntPtr.Zero) continue;
                ShowWindow(other.MainWindowHandle, 9);
                SetForegroundWindow(other.MainWindowHandle);
                break;
            }
            Shutdown();
            return;
        }
        Package.Prepare();
        base.OnStartup(e);
        new MainWindow().Show();
    }
}
