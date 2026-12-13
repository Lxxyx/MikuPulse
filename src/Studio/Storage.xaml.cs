using Microsoft.Win32;
using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Media.Imaging;

namespace MikuPulse;

public partial class Storage : Window
{
    readonly byte[] picture;
    readonly int engine;
    AtmosStorage? lcd;
    bool[] slots = Array.Empty<bool>();
    bool working;

    public Storage(Window owner, byte[] jpeg, int engineId)
    {
        InitializeComponent();
        Owner = owner;
        engine = engineId;
        picture = jpeg;
        Picture.ImageSource = BitmapFrame.Create(new MemoryStream(jpeg),
            BitmapCreateOptions.None, BitmapCacheOption.OnLoad);
        Loaded += (_, _) => Reload(this, new RoutedEventArgs());
        Closing += (_, e) => e.Cancel = working;
        Closed += (_, _) => lcd?.Dispose();
    }

    async Task ReadState()
    {
        var state = await lcd!.Query();
        slots = state.Slots;
        Sleep.IsChecked = state.Sleep;
        Count.Text = $"已存储 {slots.Count(s => s)} / {slots.Length} 个位置";
    }

    async Task Perform(Func<Task> action)
    {
        working = true;
        Back.IsEnabled = Retry.IsEnabled = Sleep.IsEnabled = false;
        Play.IsEnabled = Movie.IsEnabled = Fill.IsEnabled = false;
        try
        {
            await action();
            await ReadState();
        }
        catch (Exception ex)
        {
            Status.Text = ex is OperationCanceledException ? "设备响应超时，请重新读取。" : ex.Message;
            lcd?.Dispose();
            lcd = null;
        }
        finally
        {
            working = false;
            Back.IsEnabled = Retry.IsEnabled = true;
            Sleep.IsEnabled = Fill.IsEnabled = Movie.IsEnabled = lcd != null;
            Play.IsEnabled = lcd != null && slots.Any(s => s);
        }
    }

    async void Reload(object sender, RoutedEventArgs e) => await Perform(async () =>
    {
        Status.Text = "正在读取冷头…";
        lcd?.Dispose();
        lcd = null;
        if (new[] { "CMAgent", "MasterCTRL", "AtmosCanvas" }.Any(n => Process.GetProcessesByName(n).Length > 0))
            throw new IOException("请先关闭 MasterCTRL 或独立版 Atmos Canvas。");
        for (int i = 0; engine != 0; ++i)
        {
            if (File.Exists("atmos.status"))
            {
                string status = File.ReadAllText("atmos.status");
                if (status.StartsWith("off ") && status.EndsWith($" {engine}")) break;
            }
            if (i >= 30) throw new IOException("圆屏仍在使用中，请重新读取。");
            await Task.Delay(150);
        }
        lcd = new AtmosStorage();
        Status.Text = "写入时请保持冷头连接。";
    });

    async void ChangeSleep(object sender, RoutedEventArgs e) => await Perform(async () =>
    {
        await lcd!.SetSleep(Sleep.IsChecked == true);
        Status.Text = "已更新待机显示设置。";
    });

    async void FillSlots(object sender, RoutedEventArgs e)
    {
        if (!new Prompt(this, "统一板载画面", $"将用当前图片替换全部 {slots.Length} 个位置，原有图片和视频无法恢复。", "全部写入").ShowModal())
            return;
        await Perform(async () =>
        {
            // 先写空位置，最后处理已有媒体。每个位置写完都重新查询设备。
            var order = Enumerable.Range(0, slots.Length).OrderBy(i => slots[i]).ToArray();
            foreach (int i in order)
            {
                Status.Text = $"正在写入位置 {i + 1}，请勿断电…";
                if (slots[i]) await lcd!.Clear(i);
                await lcd!.Store(i, picture, false);
                await ReadState();
            }
            await lcd!.Restore();
            Status.Text = "已写入所有位置。点击「使用板载播放」保持离线显示。";
        });
    }

    async void AddMovie(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFileDialog { Filter = "视频|*.mp4;*.mov;*.mkv;*.webm;*.gif" };
        if (dialog.ShowDialog(this) != true) return;
        int empty = Array.IndexOf(slots, false);
        int index = empty < 0 ? slots.Length - 1 : empty;
        string action = empty < 0 ? "会替换该位置的原内容，无法恢复。" : "此位置为空。";
        if (!new Prompt(this, "保存视频", $"写入位置 {index + 1}。{action}", "写入").ShowModal()) return;
        await Perform(async () =>
        {
            Status.Text = "正在将视频转换为 480 × 480…";
            var bytes = await ConvertMovie(dialog.FileName);
            Status.Text = "正在保存视频，请勿断电…";
            if (slots[index]) await lcd!.Clear(index);
            await lcd!.Store(index, bytes, true);
            Status.Text = $"视频已写入位置 {index + 1}。";
        });
    }

    // 仅导入视频依赖 FFmpeg。转换完成后才替换用户确认的位置。
    static async Task<byte[]> ConvertMovie(string path)
    {
        string file = Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString("N") + ".mp4");
        try
        {
            var info = new ProcessStartInfo("ffmpeg") { UseShellExecute = false, CreateNoWindow = true };
            foreach (var arg in new[] { "-nostdin", "-loglevel", "error", "-i", path, "-an", "-vf",
                "scale=480:480:force_original_aspect_ratio=increase,crop=480:480,fps=25,setsar=1",
                "-c:v", "libx264", "-profile:v", "baseline", "-pix_fmt", "yuv420p", "-b:v", "2M", file })
                info.ArgumentList.Add(arg);
            using var process = Process.Start(info)!;
            await process.WaitForExitAsync();
            if (process.ExitCode != 0) throw new IOException("视频转换失败，请检查视频格式。");
            if (new FileInfo(file).Length > 40 * 1024 * 1024)
                throw new IOException("转换后超过本工具的 40 MB 限制，请缩短视频。");
            return await File.ReadAllBytesAsync(file);
        }
        catch (System.ComponentModel.Win32Exception)
        {
            throw new IOException("视频转换需要在 PATH 中安装 FFmpeg。");
        }
        finally { File.Delete(file); }
    }

    void UseBoard(object sender, RoutedEventArgs e) => DialogResult = true;
}
