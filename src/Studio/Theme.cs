using Microsoft.Win32;
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;

namespace MikuPulse;

// 外观由设置窗口管理，与发送到 USB 屏的预设完全分开。
static class Theme
{
    public static int Mode { get; set; }
    static bool dark;

    static readonly (string Key, string Light, string Dark)[] Colors =
    {
        ("Canvas", "#EEF3F8", "#191C21"),
        ("Text", "#192533", "#F1F4F8"),
        ("Subtle", "#596775", "#B1BCCA"),
        ("Accent", "#006F80", "#68DBD4"),
        ("OnAccent", "#FFFFFF", "#07272C"),
        ("CardFill", "#F9FFFFFF", "#252931"),
        ("BorderLine", "#DCE3E9", "#363C45"),
        ("ButtonFill", "#FCFFFFFF", "#343943"),
        ("ControlLine", "#D3DAE1", "#4C5360"),
        ("ChoiceText", "#435363", "#D0D8E1"),
        ("HoverFill", "#F1F6F9", "#353E48"),
        ("SelectedFill", "#E6F6F7", "#193E44"),
        ("SidebarTop", "#CDE1F7F7", "#CB14383E"),
        ("NavFill", "#F4FFFFFF", "#2B3CDCCC"),
        ("SidebarBottom", "#C8E5EBF6", "#D71B222F"),
        ("RowHover", "#77FFFFFF", "#15FFFFFF"),
        ("RowSelected", "#EAFFFFFF", "#22FFFFFF"),
        ("LayoutIcon", "#49788B", "#9AC9D8"),
        ("Neutral", "#68737E", "#ABB9C6"),
        ("Track", "#CFD7DD", "#65717E"),
        ("Reaction", "#10036888", "#19FFFFFF"),
    };

    public static void Read()
    {
        if (File.Exists("appearance.txt") && int.TryParse(File.ReadAllText("appearance.txt"), out int mode))
            Mode = mode;
        Apply();
    }

    public static void Apply()
    {
        const string key = @"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize";
        dark = Mode == 2 || (Mode == 0 && Registry.GetValue(key, "AppsUseLightTheme", 1) is 0);
        foreach (var (name, light, night) in Colors)
        {
            Color color = (Color)ColorConverter.ConvertFromString(dark ? night : light);
            Application.Current.Resources[name] = name.StartsWith("Sidebar") ? (object)color : new SolidColorBrush(color);
        }
    }

    [DllImport("dwmapi.dll")]
    static extern int DwmSetWindowAttribute(IntPtr hwnd, int attribute, ref int value, int size);

    public static void Attach(Window window) => window.SourceInitialized += (_, _) => Title(window);

    public static void Title(Window window)
    {
        // Windows 11 的标题栏由桌面窗口管理器单独绘制。
        int enabled = dark ? 1 : 0;
        var handle = new WindowInteropHelper(window).Handle;
        DwmSetWindowAttribute(handle, 20, ref enabled, sizeof(int));
        if (window is MainWindow)
        {
            // DWMWA_SYSTEMBACKDROP_TYPE = DWMSBT_MAINWINDOW。旧版系统保留实色背景。
            int mica = 2;
            bool supported = DwmSetWindowAttribute(handle, 38, ref mica, sizeof(int)) == 0;
            window.Background = supported ? Brushes.Transparent : (Brush)window.FindResource("Canvas");
        }
    }
}
