using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Collections.Generic;
using System.Windows.Controls.Primitives;
using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MikuPulse;

public partial class MainWindow
{
    const string BoardFile = "desktop.txt";
    bool loadingBoard;
    string? boardState;
    string? previewId;
    long boardMask = 6144;
    static readonly string[] boardNames = Extensions.names.Concat(new[] { "出口地区" })
        .Concat(Services.names).Concat(new[] { "逐核负载", "处理器排行", "内存排行" }).ToArray();

    // 托盘负责保存位置和右键菜单的更改，设置页只在内容改变时同步控件。
    void SyncBoard()
    {
        bool active = IsWindowVisible(FindWindow("MikuPulse.Desktop", null));
        DesktopLight.Fill = (Brush)FindResource(active ? "Accent" : "Neutral");
        DesktopStatus.Text = active ? "显示中" : "已隐藏";
        if (BoardPage.Visibility != Visibility.Visible || BoardScale.IsMouseCaptureWithin) return;
        string data;
        try { data = File.Exists(BoardFile) ? File.ReadAllText(BoardFile) : "0 0 3 1"; }
        catch (IOException) { return; }
        if (data == boardState && DesktopBoard.IsChecked == active) return;
        var fields = data.Split(' ');
        if (fields.Length < 4) return;
        boardState = data;
        loadingBoard = true;
        DesktopBoard.IsChecked = active;
        (fields[1] == "1" ? DoubleMode : BarMode).IsChecked = true;
        BoardLogo.IsChecked = fields.Length < 8 || fields[7] == "1";
        BoardCurve.IsChecked = fields.Length < 9 ? fields[1] == "1" : fields[8] == "1";
        boardMask = fields.Length >= 10 ? long.Parse(fields[9]) : long.Parse(fields[2]) << 11;
        PinBoard.IsChecked = fields[3] == "1";
        BoardScale.Value = fields.Length > 6 && int.TryParse(fields[6], out int size) ? size : 70;
        loadingBoard = false;
        RenderBoard();
    }

    int BoardFlags => (DesktopBoard.IsChecked == true ? 1 : 0) |
        (DoubleMode.IsChecked == true ? 2 : 0) | (PinBoard.IsChecked == true ? 4 : 0) |
        (BoardLogo.IsChecked == true ? 8 : 0) | (BoardCurve.IsChecked == true ? 16 : 0);

    void RenderBoard()
    {
        string key = $"{BoardFlags & 26} {boardMask}";
        if (previewId != key)
        {
            using var job = Process.Start(new ProcessStartInfo(Engine, "/desktop " + key)
            {
                UseShellExecute = false, CreateNoWindow = true
            })!;
            job.WaitForExit();
            if (job.ExitCode != 0) throw new IOException("无法生成看板预览");
            BoardSample.Background = new ImageBrush(Preset.Load("desktop-preview.png"));
            previewId = key;
        }
        int count = BitOperations.PopCount((ulong)boardMask);
        BoardCount.Text = $"显示内容   ·   {count} 项";
        BoardSummary.Text = string.Join("   /   ", boardNames.Where((_, i) => i > 0 && (boardMask & (1L << (i - 1))) != 0));
        BoardSummary.ToolTip = BoardSummary.Text;
        BoardCurve.IsEnabled = (boardMask & 6144) != 0;
        BoardLegend.Text = count == 1 && DoubleMode.IsChecked == true ? "选择两项或更多指标后使用双排" :
            BoardCurve.IsEnabled ? "↓  下载      ↑  上传" : "数据每秒刷新，服务延迟每分钟更新";
        var image = (BitmapSource)((ImageBrush)BoardSample.Background).ImageSource;
        double zoom = Math.Min(BoardScale.Value / 100, Math.Min(180.0 / image.PixelHeight, 830.0 / image.PixelWidth));
        BoardSample.Width = image.PixelWidth * zoom;
        BoardSample.Height = image.PixelHeight * zoom;
        BoardSample.CornerRadius = new CornerRadius(15 * zoom);
        SizeLabel.Text = $"{BoardScale.Value:F0}%";
    }

    void BoardChanged(object sender, RoutedEventArgs e) => Safe(() =>
    {
        RenderBoard();
        int flags = BoardFlags | ((int)BoardScale.Value << 8);
        var tray = FindWindow("MikuPulse.Tray", null);
        if (tray != IntPtr.Zero && PostMessage(tray, 0x8005, flags, (IntPtr)boardMask)) return;
        var fields = boardState?.Split(' ');
        string position = fields?.Length >= 6 ? $"{fields[4]} {fields[5]}" : "-2147483648 0";
        string anchor = fields?.Length >= 11 ? fields[10] : "-1";
        Preset.Write(BoardFile, $"{flags & 1} {(flags >> 1) & 1} 3 {(flags >> 2) & 1} {position} {flags >> 8} {(flags >> 3) & 1} {(flags >> 4) & 1} {boardMask} {anchor}");
        if ((flags & 1) != 0) Process.Start(Engine);
    });

    void ScaleBoard(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (IsLoaded && !loadingBoard) BoardChanged(sender, e);
    }

    void SetBoardScale(object sender, RoutedEventArgs e) =>
        BoardScale.Value = int.Parse((string)((Button)sender).Tag);

    void QuickBoard(object sender, RoutedEventArgs e)
    {
        boardMask = long.Parse((string)((Button)sender).Tag);
        BoardChanged(sender, e);
    }

    void PickBoardMetrics(object sender, RoutedEventArgs e)
    {
        var content = new StackPanel { Margin = new Thickness(22, 12, 22, 20) };
        var dialog = new Window
        {
            Owner = this, Title = "桌面看板 · 选择指标", WindowStartupLocation = WindowStartupLocation.CenterOwner,
            SizeToContent = SizeToContent.WidthAndHeight, ResizeMode = ResizeMode.NoResize,
            ShowInTaskbar = false, Background = (Brush)FindResource("Canvas"),
            Foreground = (Brush)FindResource("Text"), FontSize = 14, Content = content
        };
        Theme.Attach(dialog);
        var buttons = new List<CheckBox>();
        var apply = new Button { Style = (Style)FindResource("Primary"), Width = 132, IsDefault = true };
        long mask = boardMask;
        void Update()
        {
            mask = buttons.Where(b => b.IsChecked == true).Aggregate(0L, (bits, b) => bits | (long)b.Tag);
            apply.IsEnabled = mask != 0;
            apply.Content = $"确定  ·  {BitOperations.PopCount((ulong)mask)} 项";
        }
        void Group(string title, params int[] ids)
        {
            content.Children.Add(new TextBlock { Text = title, FontWeight = FontWeights.SemiBold,
                Foreground = (Brush)FindResource("Accent"), Margin = new Thickness(6, 10, 0, 4) });
            var grid = new UniformGrid { Columns = 5, Width = 780 };
            foreach (int id in ids)
            {
                long bit = 1L << (id - 1);
                var toggle = new CheckBox { Content = boardNames[id], Tag = bit,
                    Margin = new Thickness(6, 6, 14, 6), IsChecked = (mask & bit) != 0 };
                toggle.Click += (_, _) => Update();
                buttons.Add(toggle);
                grid.Children.Add(toggle);
            }
            content.Children.Add(grid);
        }
        Group("处理器", 1, 5, 17, 18, 19);
        Group("显卡与显存", 2, 6, 7, 8, 3, 9, 10);
        Group("内存与系统", 4, 11, 20, 16);
        Group("实时监控", 33, 34, 35);
        Group("网络", 12, 13, 14, 15, 21);
        Group("服务延迟", Enumerable.Range(22, 11).ToArray());
        var footer = new DockPanel { Margin = new Thickness(6, 18, 6, 0) };
        DockPanel.SetDock(apply, Dock.Right);
        footer.Children.Add(apply);
        footer.Children.Add(new TextBlock { Text = "处理器温度与功耗需要管理员授权。选中的网站将定期检测。", VerticalAlignment = VerticalAlignment.Center });
        content.Children.Add(footer);
        Update();
        apply.Click += (_, _) => dialog.DialogResult = true;
        if (dialog.ShowDialog() != true) return;
        boardMask = mask;
        BoardChanged(sender, e);
    }
}
