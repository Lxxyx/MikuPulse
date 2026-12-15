using Microsoft.Win32;
using System;
using System.IO;
using System.Linq;
using System.Diagnostics;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MikuPulse;

public partial class Extensions : UserControl
{
    readonly BitmapImage mascot = new(new Uri("pack://application:,,,/AppIcon.png"));
    BitmapSource image;
    int mode, count = 2;
    readonly int[] readings = { 7, 8, 5, 6 };
    string Selection => string.Join(" ", readings.Take(count));
    BitmapSource? customSample;
    internal static readonly string[] names = {
        "不显示", "处理器占用", "显卡占用", "显存占用", "内存占用", "处理器频率", "显卡频率",
        "显卡温度", "显卡功耗", "显存已用", "显存剩余", "内存已用", "下载速度", "上传速度",
        "累计下载", "累计上传", "时间", "处理器温度", "处理器功耗", "最热核心", "内存可用"
    };
    readonly BitmapSource[] samples;
    public bool Active => EnabledSwitch.IsChecked == true;

    readonly Window owner;
    public event Action? Applied;
    public event Action? ResetRequested;
    public bool Dirty => Revert.IsEnabled;
    void Undo(object sender, RoutedEventArgs e) => ResetRequested?.Invoke();

    public Extensions(Window owner, Panel sidebar)
    {
        InitializeComponent();
        this.owner = owner;
        // 用本机中文字体生成预览，避免构建机缺少中文字形。
        GenerateSamples("/dials");
        samples = new[] { Preset.Load("dial1.png"), Preset.Load("dial2.png"), Preset.Load("dial3.png"),
            Preset.Load("dial5.png"), Preset.Load("dial6.png"), Preset.Load("dial7.png") };
        // 表盘列表与长屏预设共用导航栏，切换设备时保留各自的草稿。
        LayoutRoot.Children.Remove(Modes);
        sidebar.Children.Add(Modes);
        image = mascot;
        Zoom.Value = 82;
        Angle.Value = 0;
        if (File.Exists("atmos.txt"))
        {
            var fields = File.ReadAllText("atmos.txt").Trim().Split(' ');
            EnabledSwitch.IsChecked = fields[0] == "1";
            if (fields.Length >= 5)
            {
                if (fields.Length > 5) mode = int.Parse(fields[5]);
                if (fields.Length >= 7)
                {
                    var saved = fields.Skip(6).Select(int.Parse).Take(4).TakeWhile(i => i > 0 && i < names.Length).ToArray();
                    count = saved.Length;
                    saved.CopyTo(readings, 0);
                }
                Zoom.Value = int.Parse(fields[2]);
                Angle.Value = int.Parse(fields[3]);
                var background = fields[4].Split('+');
                if (background.Length == 2) Backdrop.Value = int.Parse(background[1]);
                if (background[0] == "custom" && File.Exists("atmos.png"))
                    image = Preset.Load("atmos.png");
            }
        }
        new[] { Wallpaper, Thermal, Clocks, Time, Custom, Cores, CpuTop, RamTop }[mode].IsChecked = true;
        (count == 1 ? One : count == 4 ? Four : Two).IsChecked = true;
        UpdateButtons();
        Zoom.ValueChanged += (_, _) => Render();
        Backdrop.ValueChanged += (_, _) => Render();
        Angle.ValueChanged += (_, _) => Render();
        Render();
        EnabledSwitch.Click += (_, _) => UpdateHint();
        UpdateHint(false);
    }

    void Choose(object sender, RoutedEventArgs e)
    {
        mode = Thermal.IsChecked == true ? 1 : Clocks.IsChecked == true ? 2 : Time.IsChecked == true ? 3 :
               Custom.IsChecked == true ? 4 : Cores.IsChecked == true ? 5 : CpuTop.IsChecked == true ? 6 : RamTop.IsChecked == true ? 7 : 0;
        EnabledSwitch.IsChecked = true;
        Render();
    }

    void ResizeGrid(object sender, RoutedEventArgs e)
    {
        count = int.Parse((string)((RadioButton)sender).Tag);
        UpdateButtons();
        EnabledSwitch.IsChecked = true;
        Render();
    }

    void UpdateButtons()
    {
        customSample = null;
        CpuHint.Visibility = readings.Take(count).Any(id => id is 17 or 18 or 19)
            ? Visibility.Visible : Visibility.Collapsed;
        Metrics.Children.Clear();
        Metrics.Columns = count == 1 ? 1 : 2;
        for (int i = 0; i < count; ++i)
        {
            var button = new Button
            {
                Content = $"{i + 1}   {names[readings[i]]}",
                Tag = i, Margin = new Thickness(3), Padding = new Thickness(4)
            };
            button.Click += Pick;
            Metrics.Children.Add(button);
        }
    }

    void Pick(object sender, RoutedEventArgs e)
    {
        int slot = (int)((Button)sender).Tag;
        var choices = new StackPanel { Margin = new Thickness(24, 14, 24, 20) };
        var picker = new Window
        {
            Owner = owner, Title = $"选择第 {slot + 1} 项指标",
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            SizeToContent = SizeToContent.WidthAndHeight, ResizeMode = ResizeMode.NoResize,
            Background = (Brush)FindResource("Canvas"), Foreground = (Brush)FindResource("Text"),
            ShowInTaskbar = false, Content = choices
        };
        Theme.Attach(picker);

        // 编号与旧版配置一致，分组只影响选择器里的排列。
        void Group(string title, params int[] ids)
        {
            choices.Children.Add(new TextBlock
            {
                Text = title, FontWeight = FontWeights.SemiBold, FontSize = 14,
                Margin = new Thickness(4, 10, 0, 5)
            });
            var row = new UniformGrid { Columns = 5, Rows = 1 };
            foreach (int id in ids)
            {
                var option = new Button
                {
                    Content = names[id].Replace(title, ""), Width = 105,
                    Margin = new Thickness(4, 2, 4, 2), Padding = new Thickness(6)
                };
                if (id == readings[slot]) option.Style = (Style)FindResource("Primary");
                option.Click += (_, _) =>
                {
                    readings[slot] = id;
                    picker.DialogResult = true;
                };
                row.Children.Add(option);
            }
            choices.Children.Add(row);
        }

        Group("处理器", 1, 5, 17, 18, 19);
        Group("显卡", 2, 6, 7, 8);
        Group("显存", 3, 9, 10);
        Group("内存", 4, 11, 20);
        Group("网络", 12, 13, 14, 15);
        Group("系统", 16);
        choices.Children.Add(new TextBlock
        {
            Text = "处理器温度、功耗和最热核心需要管理员授权与 PawnIO 驱动。",
            Margin = new Thickness(4, 16, 4, 0), Foreground = (Brush)FindResource("Subtle")
        });
        if (picker.ShowDialog() != true) return;
        UpdateButtons();
        EnabledSwitch.IsChecked = true;
        Render();
    }

    // 预览和 USB 使用同一个绘制器。示例数据不读取本机的传感器或网络。
    BitmapSource CustomSample()
    {
        if (customSample != null) return customSample;
        GenerateSamples($"/dial {Selection}");
        return customSample = Preset.Load("dial-preview.png");
    }

    static void GenerateSamples(string arguments)
    {
        using var job = Process.Start(new ProcessStartInfo(Path.GetFullPath("Panel.exe"), arguments)
        {
            UseShellExecute = false, CreateNoWindow = true
        })!;
        job.WaitForExit();
        if (job.ExitCode != 0) throw new IOException("无法生成圆屏预览");
    }

    // 旋转与缩放只作用于输出图片，设备自身的旋转参数保持不变。
    void Render()
    {
        ZoomLabel.Text = $"{Zoom.Value:F0}%";
        AngleLabel.Text = $"{Angle.Value:F0}°";
        bool wallpaper = mode == 0;
        BackgroundOptions.Visibility = wallpaper ? Visibility.Collapsed : Visibility.Visible;
        OpacityLabel.Text = $"{Backdrop.Value:F0}%";
        ImageHint.Text = wallpaper ? "可直接拖入图片" : "选择或拖入图片，0% 为纯色背景";
        RefreshHint.Text = mode == 3 ? "每分钟更新" : "实际读数约每秒更新";
        DialInfo.Visibility = wallpaper ? Visibility.Collapsed : Visibility.Visible;
        DialTitle.Text = new[] { "", "显卡温度与功耗", "处理器与显卡频率", "时钟日期", "自由组合", "逐核负载", "处理器排行", "内存排行" }[mode];
        Combinations.Visibility = mode == 4 ? Visibility.Visible : Visibility.Collapsed;
        Description.Visibility = mode == 4 ? Visibility.Collapsed : Visibility.Visible;
        Description.Text = mode switch
        {
            1 => "中心显示 显卡核心温度，下方为显卡功耗。与机箱屏上的占用率互补。需要 NVIDIA 显卡。",
            2 => "上方为 处理器频率，下方为 显卡频率。两条弧线分别表示对应的占用率。",
            5 => "每格代表一个物理核心，按系统顺序排列。数字为占用百分比，达到 85% 时显示粉色。",
            6 => "按整机处理器占用率显示前五个进程。同名进程分别统计。",
            7 => "显示工作集最大的五个进程。共享内存可能计入多个进程。",
            _ => "显示本地时间、星期和日期，外圈保持静止。"
        };
        BitmapSource? overlay = wallpaper ? null : mode == 4 ? CustomSample() : samples[mode > 4 ? mode - 2 : mode - 1];
        Preview.ImageSource = Compose(image, Zoom.Value, wallpaper ? 1 : Backdrop.Value / 100, overlay);
        PreviewHint.Text = wallpaper ? "壁纸预览    ·    480 × 480" : "示例数据    ·    480 × 480";
        UpdateHint();
    }

    void UpdateHint(bool dirty = true)
    {
        Revert.IsEnabled = dirty;
        Status.Text = Active ? (dirty ? "有未应用的修改" : "实时显示已启用") :
            (dirty ? "应用后将切换到板载播放" : "实时显示已关闭，当前预览仅供编辑");
    }

    BitmapSource Compose(BitmapSource image, double zoom, double opacity = 1, BitmapSource? overlay = null)
    {
        var canvas = new DrawingVisual();
        double scale = 480 * zoom / 100 / Math.Min(image.PixelWidth, image.PixelHeight);
        double width = scale * image.PixelWidth, height = scale * image.PixelHeight;
        using (var g = canvas.RenderOpen())
        {
            g.DrawRectangle(new SolidColorBrush(Color.FromRgb(5, 11, 17)), null, new Rect(0, 0, 480, 480));
            g.PushTransform(new RotateTransform(Angle.Value, 240, 240));
            g.PushOpacity(opacity);
            g.DrawImage(image, new Rect(240 - width / 2, 240 - height / 2, width, height));
            g.Pop();
            if (overlay != null) g.DrawImage(overlay, new Rect(0, 0, 480, 480));
            g.Pop();
        }
        var bitmap = new RenderTargetBitmap(480, 480, 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(canvas);
        return bitmap;
    }

    void Import(string file)
    {
        try
        {
            using var stream = File.OpenRead(file);
            var bitmap = new BitmapImage();
            bitmap.BeginInit();
            bitmap.StreamSource = stream;
            bitmap.CacheOption = BitmapCacheOption.OnLoad;
            bitmap.EndInit();
            image = bitmap;
            if (mode != 0 && Backdrop.Value == 0) Backdrop.Value = 30;
            EnabledSwitch.IsChecked = true;
            Zoom.Value = 100;
            Render();
        }
        catch (Exception) { Status.Text = "无法读取图片，请选择其他文件"; }
    }

    void Browse(object sender, RoutedEventArgs e)
    {
        var picker = new OpenFileDialog { Filter = "图片|*.png;*.jpg;*.jpeg;*.bmp" };
        if (picker.ShowDialog(owner) == true) Import(picker.FileName);
    }

    void OnDrop(object sender, DragEventArgs e)
    {
        if (e.Data.GetData(DataFormats.FileDrop) is string[] files && files.Length > 0)
            Import(files[0]);
    }

    void DefaultImage(object sender, RoutedEventArgs e)
    {
        image = mascot;
        if (mode != 0 && Backdrop.Value == 0) Backdrop.Value = 30;
        Zoom.Value = 82;
        Render();
    }

    byte[] Encode(double opacity = 1)
    {
        var encoder = new JpegBitmapEncoder { QualityLevel = 90 };
        encoder.Frames.Add(BitmapFrame.Create(Compose(image, Zoom.Value, opacity)));
        using var output = new MemoryStream();
        encoder.Save(output);
        return output.ToArray();
    }

    // 编辑板载内容时，后台暂时释放圆屏。机箱屏继续独立刷新。
    void OpenStorage(object sender, RoutedEventArgs e)
    {
        // 板载只保存媒体文件，禁止将表盘示例数字写成静态图片。
        using var engine = MainWindow.FindEngine();
        bool takeOver = engine != null && MainWindow.NotifyTray(0x8004, 1);
        try
        {
            var storage = new Storage(owner, Encode(), takeOver ? engine!.Id : 0);
            if (storage.ShowDialog() == true)
            {
                EnabledSwitch.IsChecked = false;
                Apply(sender, e);
            }
        }
        finally
        {
            if (takeOver) MainWindow.NotifyTray(0x8004, 0);
        }
    }

    // 保留原图以便重新构图，后台只读取已经缩放好的单帧 JPEG。
    void Apply(object sender, RoutedEventArgs e)
    {
        try
        {
            bool custom = image != mascot;
            if (custom)
            {
                var source = new PngBitmapEncoder();
                source.Frames.Add(BitmapFrame.Create(new WriteableBitmap(image)));
                using var file = File.Create("atmos.png");
                source.Save(file);
            }
            File.WriteAllBytes("atmos.jpg.new", Encode(mode == 0 ? 1 : Backdrop.Value / 100));
            File.Move("atmos.jpg.new", "atmos.jpg", true);
            string kind = custom ? "custom" : "miku";
            if (Backdrop.Value > 0) kind += $"+{(int)Backdrop.Value}";
            Preset.Write("atmos.txt", $"{(Active ? 1 : 0)} {Guid.NewGuid():N} {(int)Zoom.Value} {(int)Angle.Value} {kind} {mode} {Selection}");
            UpdateHint(false);
            Applied?.Invoke();
        }
        catch (UnauthorizedAccessException)
        {
            new Prompt(owner, "无法保存圆屏设置",
                "文件正被占用或没有写入权限。修改已保留在窗口中，请稍后重新应用。").ShowModal();
        }
        catch (Exception ex)
        {
            new Prompt(owner, "无法保存圆屏设置", ex.Message).ShowModal();
        }
    }
}
