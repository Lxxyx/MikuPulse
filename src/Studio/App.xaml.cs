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
