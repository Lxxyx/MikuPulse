using Microsoft.Win32;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Shape = System.Windows.Shapes;

namespace MikuPulse;

public partial class MainWindow : Window
{
    const string RunKey = @"Software\Microsoft\Windows\CurrentVersion\Run";
    const string Catalog = "presets.json";
    readonly List<Preset> items = new();
    readonly List<RadioButton> layouts = new(), colors = new();
    readonly List<CheckBox> blocks = new();
    readonly DispatcherTimer refresh = new() { Interval = TimeSpan.FromMilliseconds(125) };
    readonly DispatcherTimer monitor = new() { Interval = TimeSpan.FromSeconds(1) };

    Preset saved = new();
    Preset edit = new();
    bool loading, rendering;
    string revision = "default";
    static string Engine => Path.GetFullPath("Panel.exe");

    // 侧栏始终贴左。宽屏多出的宽度分给预览和设置卡片，保持长屏原始比例。
    void FitWorkspace()
    {
        double width = Shell.ActualWidth;
        double height = Shell.ActualHeight - Surface.Margin.Top;
        if (width <= 0 || height <= 0) return;
        const double aspect = 462.0 / 1920;
        const double baseWidth = 1206;
        double scale = Math.Min(width / baseWidth,
            Math.Max(height / 874, (height - width * aspect) / (778 - baseWidth * aspect)));
        PageScale.ScaleX = PageScale.ScaleY = scale;
        Rail.Width = Surface.ColumnDefinitions[0].Width.Value * scale;
        double extra = Math.Clamp(width / scale - baseWidth, 0, 386);
        PreviewRow.Height = new GridLength(266 + extra * aspect);
    }

    public MainWindow()
    {
        Theme.Read();
        InitializeComponent();
        (Theme.Mode == 2 ? Night : Theme.Mode == 1 ? Day : Follow).IsChecked = true;
        Theme.Attach(this);
        Shell.SizeChanged += (_, _) => FitWorkspace();
        SystemEvents.UserPreferenceChanged += SystemThemeChanged;
        Closed += (_, _) => SystemEvents.UserPreferenceChanged -= SystemThemeChanged;
        Width = Math.Min(Width, SystemParameters.WorkArea.Width * .96);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height * .96);
        BuildChoices();
        refresh.Tick += async (_, _) => await Render();
        monitor.Tick += (_, _) => UpdateStatus();
        using var run = Registry.CurrentUser.CreateSubKey(RunKey);
        if (run.GetValue("DalanPanel") is string command)
        {
            run.SetValue("MikuPulse", command);
            run.DeleteValue("DalanPanel");
        }
        Startup.IsChecked = run.GetValue("MikuPulse") != null;
        Loaded += (_, _) => Safe(() =>
        {
            StartupReset.IsChecked = !File.Exists("startup-reset.txt") ||
                File.ReadAllText("startup-reset.txt").Trim() != "0";
            if (File.Exists(Catalog))
                items.AddRange(JsonSerializer.Deserialize<List<Preset>>(File.ReadAllText(Catalog))!);
            if (items.Count == 0)
                items.Add(new Preset { Name = "初音 · 横排" });
            Preset.ActiveId = items[0].Id;
            if (File.Exists("active.txt"))
            {
                var line = File.ReadAllText("active.txt").Trim();
                string[] fields = line.Split(' ');
                if (fields.Length >= 9)
                {
                    revision = fields[7];
                    // 补齐早期版本的默认设置，忽略旧版末尾已停用的选项。
                    Preset.ActiveLine = fields.Length switch
                    {
                        10 => line + " 15 1 0 smooth",
                        13 => line + " smooth",
                        14 when fields[13] is "0" or "1" => string.Join(" ", fields, 0, 13) + " smooth",
                        _ => line
                    };
                    Preset.ActiveId = fields[8];
                }
            }
            UpgradeTemplates();
            ExportTray();
            Switch(items.FirstOrDefault(p => p.Current) ?? items[0]);
            UpdateStatus();
            monitor.Start();
        });
        Closing += (_, e) => e.Cancel = !Discard() ||
            (round?.Dirty == true && !new Prompt(this, "放弃圆屏修改？",
                "尚未应用的圆屏设置将丢失。", "放弃修改").ShowModal());
    }

    const string Chibi = "chibi";

    // 仅首次升级时替换未改动的出厂样例。已编辑、正在使用或用户新建的预设原样保留。
    void UpgradeTemplates()
    {
        const string marker = "templates-v2";
        if (File.Exists(marker) && File.Exists(Catalog)) return;
        items.RemoveAll(p =>
        {
            if (p.Current || (p.Mask != 175 && p.Mask != 255)) return false;
            var original = new Preset { Id = p.Id, Mask = p.Mask };
            return p == (original with { Name = "暮山 · 双列", Layout = 1, Accent = 3, Image = new string('a', 32) })
                || p == (original with { Name = "星轨 · 纯壁纸", Layout = 2, Accent = 2, Image = new string('b', 32) })
                || p == (original with { Name = "碧海 · 横排", Accent = 1, Image = new string('c', 32) });
        });
        if (!items.Any(p => p.Image == Chibi))
            items.Insert(1, new Preset { Name = "初音 · Q 版", Image = Chibi, Shade = 85 });
        Store();
        Preset.Write(marker, "2");
    }

    void SystemThemeChanged(object sender, UserPreferenceChangedEventArgs e)
    {
        Dispatcher.BeginInvoke(() =>
        {
            if (Theme.Mode == 0) RefreshTheme();
        });
    }

    void ThemeClick(object sender, RoutedEventArgs e) => Safe(() =>
    {
        Theme.Mode = sender == Night ? 2 : sender == Day ? 1 : 0;
        Preset.Write("appearance.txt", Theme.Mode.ToString());
        RefreshTheme();
    });

    void RefreshTheme()
    {
        Theme.Apply();
        Theme.Title(this);
        Presets.Items.Refresh();
    }

    void Safe(Action action)
    {
        try { action(); }
        catch (Exception error) { new Prompt(this, "未完成操作", error.Message).ShowModal(); }
    }

    // 版式缩略图与开关在这里集中定义。开关序号与 C++ 的 Block 位标记一一对应。
    void BuildChoices()
    {
        string[] paths = {
            "M0,0h8v9h-8z M11,0h8v9h-8z M22,0h8v9h-8z M33,0h8v9h-8z M0,12h19v10h-19z M22,12h19v10h-19z",
            "M0,0h9v10h-9z M12,0h9v10h-9z M0,13h9v9h-9z M12,13h9v9h-9z M24,0h17v22h-17z",
            "M0,0h41v22h-41z M3,3v14l10,-9 7,6 5,-4 13,9v-16z"
        };
        for (int i = 0; i < 3; i++)
        {
            var stack = new StackPanel();
            var diagram = new Shape.Path { Data = Geometry.Parse(paths[i]), HorizontalAlignment = HorizontalAlignment.Center };
            diagram.SetResourceReference(Shape.Shape.FillProperty, "LayoutIcon");
            stack.Children.Add(diagram);
            stack.Children.Add(new TextBlock { Text = Preset.LayoutNames[i], FontSize = 12, Margin = new Thickness(0, 7, 0, 0), HorizontalAlignment = HorizontalAlignment.Center });
            AddChoice(Layouts, layouts, stack, "layout", Preset.LayoutNames[i]);
        }
        string[] tones = { "#6EFFDA", "#6EC6FF", "#C5A8FF", "#FFC064", "#F9FBFF" };
        string[] titles = { "薄荷绿", "天空蓝", "淡紫", "琥珀", "白色" };
        for (int i = 0; i < tones.Length; i++)
        {
            var dot = new Shape.Ellipse { Width = 21, Height = 21, Stroke = new SolidColorBrush(Color.FromArgb(60, 60, 80, 100)), Fill = (Brush)new BrushConverter().ConvertFromString(tones[i])! };
            AddChoice(Palette, colors, dot, "color", titles[i]);
        }
        foreach (var title in new[] { "处理器", "显卡", "显存", "内存", "出口地区", "时钟", "服务延迟", "网速流量" })
        {
            var toggle = new CheckBox { Content = title, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(9, 0, 9, 0), FontSize = 13 };
            (blocks.Count < 4 ? Hardware : Network).Children.Add(toggle);
            blocks.Add(toggle);
            toggle.Click += Changed;
        }
        LeftSide.Click += Changed;
        RightSide.Click += Changed;
        ScaleSlider.ValueChanged += Changed;
        Crop.ValueChanged += Changed;
        Shade.ValueChanged += Changed;
    }

    void AddChoice(Panel panel, List<RadioButton> group, object content, string name, string tip)
    {
        var button = new RadioButton { GroupName = name, Style = (Style)FindResource("Choice"), Content = content, ToolTip = tip };
        panel.Children.Add(button);
        group.Add(button);
        button.Checked += Changed;
    }

    void Switch(Preset choice)
    {
        loading = true;
        Presets.ItemsSource = null;
        Presets.ItemsSource = items;
        Presets.SelectedItem = choice;
        Presets.ScrollIntoView(choice);
        saved = choice;
        LoadEditor(choice);
    }

    void LoadEditor(Preset p)
    {
        loading = true;
        edit = p;
        layouts[p.Layout].IsChecked = true;
        colors[p.Accent].IsChecked = true;
        (p.Side == 0 ? LeftSide : RightSide).IsChecked = true;
        ScaleSlider.Value = p.Scale;
        Crop.Value = p.Crop;
        Shade.Value = 100 - p.Shade;
        Smooth.IsChecked = p.Smooth;
        ShowSeconds.IsChecked = p.Seconds;
        (p.Interval == 5 ? EveryFive : p.Interval == 3 ? EveryThree : EveryOne).IsChecked = true;
        for (int i = 0; i < blocks.Count; i++)
            blocks[i].IsChecked = (p.Mask & (1 << i)) != 0;

        var image = Preset.Load(p.PathName, 650);
        Wallpaper.Background = new ImageBrush(image) { Stretch = Stretch.UniformToFill };
        CropLabel.Text = image.PixelWidth * 462 > image.PixelHeight * 1920 ? "水平位置" : "垂直位置";
        loading = false;
        Schedule();
    }

    void Changed(object sender, RoutedEventArgs e)
    {
        if (loading) return;
        int mask = 0;
        for (int i = 0; i < blocks.Count; i++)
            if (blocks[i].IsChecked == true) mask |= 1 << i;
        edit = edit with
        {
            Layout = layouts.FindIndex(b => b.IsChecked == true),
            Accent = colors.FindIndex(b => b.IsChecked == true),
            Scale = (int)ScaleSlider.Value,
            Crop = (int)Crop.Value,
            Shade = 100 - (int)Shade.Value,
            Smooth = Smooth.IsChecked == true,
            Seconds = ShowSeconds.IsChecked == true,
            Interval = EveryFive.IsChecked == true ? 5 : EveryThree.IsChecked == true ? 3 : 1,
            Side = RightSide.IsChecked == true ? 1 : 0,
            Mask = mask
        };
        Schedule();
    }

    void SetRotation(object sender, RoutedEventArgs e)
    {
        var panel = new StackPanel { Margin = new Thickness(24), Width = 365 };
        var dialog = new Window
        {
            Owner = this, Title = "出口区内容", Content = panel, ShowInTaskbar = false,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, ResizeMode = ResizeMode.NoResize,
            SizeToContent = SizeToContent.WidthAndHeight, Background = (Brush)FindResource("Canvas"),
            Foreground = (Brush)FindResource("Text"), FontSize = 14
        };
        Theme.Attach(dialog);
        panel.Children.Add(new TextBlock { Text = "选一项固定显示，选多项按顺序轮换。", Margin = new Thickness(0, 0, 0, 12) });
        string[] names = { "出口、时钟与服务", "逐核负载", "处理器排行", "内存排行" };
        var pages = names.Select((n, i) => new CheckBox { Content = n, IsChecked = (edit.RegionPages & (1 << i)) != 0,
            Margin = new Thickness(0, 8, 0, 8) }).ToArray();
        var label = new TextBlock { Margin = new Thickness(0, 18, 0, 8) };
        var slider = new Slider { Minimum = 5, Maximum = 10, Value = edit.Rotation,
            TickFrequency = 1, IsSnapToTickEnabled = true };
        var confirm = new Button { Content = "确定", Style = (Style)FindResource("Primary"),
            Margin = new Thickness(0, 20, 0, 0), IsDefault = true };
        void Update()
        {
            int n = pages.Count(c => c.IsChecked == true);
            confirm.IsEnabled = n > 0;
            slider.IsEnabled = n > 1;
            label.Text = n > 1 ? $"每 {slider.Value:F0} 秒切换" : "选择多项后可调整轮换时间";
        }
        foreach (var page in pages) { panel.Children.Add(page); page.Click += (_, _) => Update(); }
        panel.Children.Add(label);
        panel.Children.Add(slider);
        panel.Children.Add(confirm);
        slider.ValueChanged += (_, _) => Update();
        confirm.Click += (_, _) => dialog.DialogResult = true;
        Update();
        if (dialog.ShowDialog() != true) return;
        int bits = 0;
        for (int i = 0; i < pages.Length; i++) if (pages[i].IsChecked == true) bits |= 1 << i;
        if ((bits & 1) != 0 && (edit.Mask & 112) == 0)
        {
            blocks[4].IsChecked = true;
            edit = edit with { Mask = edit.Mask | 16 };
        }
        edit = edit with { RegionPages = bits, Rotation = (int)slider.Value };
        Schedule();
    }

    void ChooseServices(object sender, RoutedEventArgs e)
    {
        var dialog = new Services(this, edit.Services);
        if (dialog.ShowDialog() != true) return;
        blocks[6].IsChecked = true;
        edit = edit with { Services = dialog.Mask, Mask = edit.Mask | 64 };
        Schedule();
    }

    void Schedule()
    {
        Heading.Text = edit.Name + (edit == saved ? "" : "  ·  未保存");
        UndoButton.IsEnabled = SaveButton.IsEnabled = edit != saved;
        ScaleValue.Text = $"{edit.Scale}%";
        CropValue.Text = $"{edit.Crop}%";
        ShadeValue.Text = $"{100 - edit.Shade}%";
        ServiceButton.Content = $"检测服务 · {System.Numerics.BitOperations.PopCount((uint)edit.Services)}  ›";
        ServiceButton.IsEnabled = edit.Layout != 2;
        RotationButton.Content = edit.RegionPages switch
        {
            1 => "出口轮换 ›", 2 => "逐核负载 ›", 4 => "处理器排行 ›", 8 => "内存排行 ›",
            _ => $"轮换 · {edit.Rotation} 秒 ›"
        };
        ShowSeconds.IsEnabled = blocks[5].IsChecked == true;
        ShowSeconds.Opacity = ShowSeconds.IsEnabled ? 1 : .4;
        foreach (var group in new[] { StyleGroup, ShadeGroup, BlockGroup })
        {
            group.IsEnabled = edit.Layout != 2;
            group.Opacity = group.IsEnabled ? 1 : .42;
        }
        refresh.Stop();
        refresh.Start();
    }

    // 快速拖动时合并预览请求，等待上一张完成后再渲染最后一次调整。
    async Task Render()
    {
        if (rendering) return;
        refresh.Stop();
        rendering = true;
        var snapshot = edit;
        try
        {
            Preset.Write("draft.txt", snapshot.Encode("draft"));
            using var job = Process.Start(new ProcessStartInfo(Engine, "/draft") { UseShellExecute = false, CreateNoWindow = true })!;
            await job.WaitForExitAsync();
            if (snapshot != edit) return;
            if (job.ExitCode != 0) throw new IOException("无法生成预览，请检查壁纸文件。");
            Preview.Background = Preset.Picture("draft.jpg", 0, Stretch.Uniform);
            ApplyButton.IsEnabled = true;
        }
        catch (Exception ex)
        {
            ApplyButton.IsEnabled = false;
            new Prompt(this, "预览失败", ex.Message).ShowModal();
        }
        finally { rendering = false; }
    }

    void Zoom(object sender, RoutedEventArgs e)
    {
        if (Preview.Background is not ImageBrush brush) return;
        double width = Math.Min(1920, SystemParameters.WorkArea.Width * .93);
        var zoom = new Window
        {
            Owner = this,
            Title = "小屏预览 · 示例数据",
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = width,
            Height = width * 462 / 1920 + 46,
            Background = Brushes.Black,
            Content = new Image { Source = brush.ImageSource, Stretch = Stretch.Uniform }
        };
        Theme.Attach(zoom);
        zoom.ShowDialog();
    }

    void BrowseImage(object sender, System.Windows.Input.MouseButtonEventArgs e) => Browse(sender, e);
    void Browse(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFileDialog { Filter = "壁纸图片|*.png;*.jpg;*.jpeg;*.bmp", Title = "导入壁纸" };
        if (dialog.ShowDialog(this) == true) Import(dialog.FileName);
    }
    void DropFile(object sender, DragEventArgs e)
    {
        if (e.Data.GetData(DataFormats.FileDrop) is string[] files && files.Length > 0) Import(files[0]);
    }

    // 解码后另存纯像素副本。预设里只记录本地随机编号，不保存源路径或照片元数据。
    void Import(string path) => Safe(() =>
    {
        Directory.CreateDirectory("Wallpapers");
        var source = Preset.Load(path);
        var pixels = new WriteableBitmap(source);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(pixels));
        string id = Guid.NewGuid().ToString("N");
        using (var output = File.Create($"Wallpapers/{id}.png")) encoder.Save(output);
        LoadEditor(edit with { Image = id, Scale = 100, Crop = 50 });
    });

    void DefaultImage(object sender, RoutedEventArgs e) => LoadEditor(edit with { Image = edit.Image == "default" ? Chibi : "default", Crop = 50, Scale = 100 });
    void Undo(object sender, RoutedEventArgs e) => LoadEditor(saved);
    void Reset(object sender, RoutedEventArgs e) => LoadEditor(new Preset { Id = edit.Id, Name = edit.Name });

    bool Discard() => edit == saved || new Prompt(this, "放弃未保存的修改？",
        "上次保存的预设和正在显示的画面都会保留。", "放弃修改").ShowModal();

    void SelectPreset(object sender, SelectionChangedEventArgs e)
    {
        if (loading || Presets.SelectedItem is not Preset p) return;
        if (Discard()) Switch(p);
        else { loading = true; Presets.SelectedItem = saved; loading = false; }
    }

    // 单击预览，双击已保存的项目可以直接切换实屏。
    void QuickApply(object sender, System.Windows.Input.MouseButtonEventArgs e)
    {
        if (e.ClickCount == 2 && sender is FrameworkElement row && row.DataContext is Preset p &&
            p.Id == saved.Id && edit == saved)
        {
            e.Handled = true;
            Apply(sender, e);
        }
    }

    // 托盘直接使用已保存的显示参数，无需在后台加载 .NET 编辑器。
    void ExportTray()
    {
        Preset.Write("tray.txt", string.Join("\n", items.Select(p =>
            p.Name.Replace('\t', ' ') + "\t" + p.Encode("tray"))));
        NotifyTray(0x8003, 0);
    }

    void Store()
    {
        Preset.Write(Catalog, JsonSerializer.Serialize(items, new JsonSerializerOptions { WriteIndented = true }));
        ExportTray();
    }

    string? AskName(string title, string initial, string? except = null)
    {
        var prompt = new Prompt(this, title, "预设名称", "保存", initial,
            name => name.Length > 0 && !items.Any(p => p.Id != except &&
                string.Equals(p.Name, name, StringComparison.OrdinalIgnoreCase)));
        return prompt.ShowModal() ? prompt.Input.Text.Trim() : null;
    }

    void Add(Preset p)
    {
        items.Add(p);
        Store();
        Switch(p);
    }

    void NewPreset(object sender, RoutedEventArgs e) => Safe(() =>
    {
        if (Discard() && AskName("新建预设", "新预设") is string name) Add(new Preset { Name = name });
    });
    void Duplicate(object sender, RoutedEventArgs e) => Safe(() =>
    {
        if (AskName("另存为", edit.Name + " 副本") is string name)
            Add(edit with { Name = name, Id = Guid.NewGuid().ToString("N") });
    });
    void Rename(object sender, RoutedEventArgs e) => Safe(() =>
    {
        if (AskName("重命名", edit.Name, edit.Id) is not string name) return;
        var pending = edit with { Name = name };
        items[items.IndexOf(saved)] = saved with { Name = name };
        Store();
        Switch(items.First(p => p.Id == pending.Id));
        LoadEditor(pending);
    });
    void Delete(object sender, RoutedEventArgs e) => Safe(() =>
    {
        if (saved.Current || items.Count == 1)
        {
            new Prompt(this, "正在使用此预设", "请先应用另一套预设，再删除这套预设。").ShowModal();
            return;
        }
        if (!new Prompt(this, $"删除「{saved.Name}」？", "将删除这套预设和未保存的修改，原始图片会保留。", "删除").ShowModal())
            return;
        items.Remove(saved);
        Store();
        Switch(items.FirstOrDefault(p => p.Current) ?? items[0]);
    });

    void Commit()
    {
        items[items.IndexOf(saved)] = edit;
        Store();
        Switch(edit);
    }
    void Save(object sender, RoutedEventArgs e) => Safe(Commit);
    void Apply(object sender, RoutedEventArgs e) => Safe(() =>
    {
        Commit();
        revision = Guid.NewGuid().ToString("N");
        Preset.Write("active.txt", edit.Encode(revision));
        Preset.ActiveId = edit.Id;
        Preset.ActiveLine = edit.Encode(revision);
        Switch(edit);
        using var engine = FindEngine();
        if (engine == null) Process.Start(Engine);
        UpdateStatus();
    });

    // 开机启动始终指向已安装的后台程序，不让设置窗口随系统弹出。
    void SetStartup(object sender, RoutedEventArgs e) => Safe(() =>
    {
        using var key = Registry.CurrentUser.CreateSubKey(RunKey);
        if (Startup.IsChecked == true) key.SetValue("MikuPulse", "\"" + Engine + "\"");
        else key.DeleteValue("MikuPulse", false);
        Startup.IsChecked = key.GetValue("MikuPulse") != null;
    });

    internal static Process? FindEngine() => Process.GetProcessesByName("Panel").FirstOrDefault(p =>
    {
        try { return string.Equals(p.MainModule?.FileName, Engine, StringComparison.OrdinalIgnoreCase) && !p.HasExited; }
        catch { return false; }
    });

    [System.Runtime.InteropServices.DllImport("user32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    static extern IntPtr FindWindow(string className, string? title);

    [System.Runtime.InteropServices.DllImport("user32.dll")]
    static extern bool PostMessage(IntPtr window, int message, IntPtr action, IntPtr data);

    internal static bool NotifyTray(int message, int action)
    {
        var window = FindWindow("MikuPulse.Tray", null);
        return window != IntPtr.Zero && PostMessage(window, message, action, IntPtr.Zero);
    }

    [System.Runtime.InteropServices.DllImport("user32.dll")]
    static extern bool IsWindowVisible(IntPtr window);

    void SetStartupReset(object sender, RoutedEventArgs e) => Safe(() =>
        Preset.Write("startup-reset.txt", StartupReset.IsChecked == true ? "1" : "0"));

    void ResetScreen(object sender, RoutedEventArgs e) => Safe(() =>
    {
        if (NotifyTray(0x0111, 5))
        {
            ResetScreenButton.IsEnabled = false;
            Status.Text = "正在重置长屏…";
        }
        else UpdateStatus();
    });

    void Reconnect(object sender, RoutedEventArgs e) => Safe(() =>
    {
        if (!NotifyTray(0x0111, 2) && FindEngine() == null) Process.Start(Engine);
        UpdateStatus();
    });

    // 托盘切换预设时同步当前标记，保留窗口内未保存的修改。
    void SyncTray()
    {
        using var key = Registry.CurrentUser.OpenSubKey(RunKey);
        Startup.IsChecked = key?.GetValue("MikuPulse") != null;
        if (!File.Exists("active.txt")) return;
        string line = File.ReadAllText("active.txt").Trim();
        string[] fields = line.Split(' ');
        if (fields.Length < 9 || fields[7] == revision) return;
        revision = fields[7];
        Preset.ActiveLine = line;
        Preset.ActiveId = fields[8];
        if (edit == saved && items.FirstOrDefault(p => p.Current) is Preset current)
            Switch(current);
        else
            Presets.Items.Refresh();
    }

    // 扩展屏与主屏共用一个后台和自启项，设备设置单独保存。
    Extensions? round;

    void SelectDevice(object sender, RoutedEventArgs e)
    {
        if (!IsLoaded) return;
        bool cooler = sender == ExtensionsButton;
        if (cooler && round == null) LoadRoundPage();
        RoundList.Visibility = RoundPage.Visibility = cooler ? Visibility.Visible : Visibility.Collapsed;
        BoardList.Visibility = BoardPage.Visibility = sender == DesktopButton ? Visibility.Visible : Visibility.Collapsed;
        CaseList.Visibility = CasePage.Visibility = sender == CaseButton ? Visibility.Visible : Visibility.Collapsed;
        if (sender == DesktopButton) SyncBoard();
    }

    void LoadRoundPage() => Safe(() =>
    {
        if (round != null) RoundList.Children.Remove(round.Modes);
        var page = new Extensions(this, RoundList);
        page.ResetRequested += LoadRoundPage;
        page.Applied += () =>
        {
            using var engine = FindEngine();
            if (page.Active && engine == null) Process.Start(Engine);
            UpdateStatus();
        };
        RoundPage.Content = round = page;
    });

    static string ReadCoolerStatus(Process? engine)
    {
        const string prefix = "";
        if (!File.Exists("atmos.txt")) return prefix + "未启用";
        var config = File.ReadAllText("atmos.txt").Split(' ');
        if (config[0] != "1") return prefix + "板载播放";
        if (engine == null) return prefix + "后台未运行";
        if (!File.Exists("atmos.status")) return prefix + "连接中";
        var state = File.ReadAllText("atmos.status").Split(' ');
        if (state.Length != 3 || state[2] != engine.Id.ToString() || state[1] != config[1])
            return prefix + "连接中";
        return prefix + (state[0] switch
        {
            "online" => "已连接",
            "busy" => "已被占用",
            _ => "未连接"
        });
    }

    void UpdateStatus()
    {
        using var engine = FindEngine();
        SyncBoard();
        string applied = "";
        try
        {
            CoolerStatus.Text = ReadCoolerStatus(engine);
            CoolerLight.Fill = (Brush)FindResource(CoolerStatus.Text == "已连接" ? "Accent" : "Neutral");
            SyncTray();
            applied = File.ReadAllText("applied.txt").Trim();
        }
        catch (IOException) { }
        bool online = engine != null && applied == $"{engine.Id} {revision}";
        ResetScreenButton.IsEnabled = online;
        CaseStatus.Text = engine == null ? "后台未运行" : online ? "已连接" :
            applied == "resetting" ? "正在重置" : "等待连接";
        CaseLight.Fill = (Brush)FindResource(online ? "Accent" : "Neutral");
        Dot.Fill = online ? Brushes.SeaGreen : Brushes.DarkGoldenrod;
        string name = items.FirstOrDefault(p => p.Current)?.Name ?? "MikuPulse";
        Status.Text = engine == null ? "后台未运行，点击右侧重新连接" :
            online ? $"已连接  ·  {name}" :
            applied == "busy" ? "请先退出 AIGO" :
            applied == "resetting" ? "正在重置长屏，稍后恢复预设…" :
            applied == "offline" ? "设备未连接，正在重试…" : "正在连接或同步画面…";
        Status.ToolTip = Status.Text;
    }
}
