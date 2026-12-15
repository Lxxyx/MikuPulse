using System;
using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MikuPulse;

// ID 负责识别预设，名称只用于显示。副本可以引用同一张只读图片。
public record Preset
{
    public string Id { get; init; } = Guid.NewGuid().ToString("N");
    public string Name { get; init; } = "横排概览";
    public string Image { get; init; } = "default";
    public int Layout { get; init; }
    public int Mask { get; init; } = 255;
    public int Crop { get; init; } = 50;
    public int Scale { get; init; } = 100;
    public int Shade { get; init; } = 74;
    public int Side { get; init; }
    public int Services { get; init; } = 15;
    public int Interval { get; init; } = 1;
    public bool Seconds { get; init; }
    public bool Smooth { get; init; } = true;
    public int RegionPages { get; init; } = 1;
    public int Rotation { get; init; } = 5;
    public int Accent { get; init; }

    // 顺序与 Display.h 相同，最后两项用于判断哪一版设置已经生效。
    public string Encode(string revision) =>
        $"{Layout} {Mask} {Crop} {Shade} {Side} {Accent} {Image} {revision} {Id} {Scale} {Services} {Interval} {(Seconds ? 1 : 0)} {(Smooth ? "smooth" : "still")}" +
        (RegionPages == 1 ? "" : $" {RegionPages} {Rotation}");

    public static string[] LayoutNames = { "四项横排", "双列", "纯壁纸" };
    public static string ActiveId = "";
    public static string ActiveLine = "";
    [JsonIgnore] public string PathName => Image switch
    {
        "default" => "Default.png",
        "chibi" => "Chibi.png",
        _ => $"Wallpapers/{Image}.png"
    };
    [JsonIgnore] public bool Current => Id == ActiveId;
    [JsonIgnore]
    public bool Matches => Current && (ActiveLine == "" ?
        this == new Preset { Id = Id, Name = Name } : ActiveLine == Encode(ActiveLine.Split(' ')[7]));
    [JsonIgnore] public string Detail => Matches ? "当前应用" : Current ? "有新修改" : LayoutNames[Layout];
    [JsonIgnore] public Brush StatusColor => (Brush)System.Windows.Application.Current.FindResource(Matches ? "Accent" : "Subtle");
    [JsonIgnore] public Brush Thumbnail => Picture(PathName, 180, Stretch.UniformToFill);

    // 完成解码后释放文件，用户可以移动原图，渲染器也能立即覆盖预览。
    public static BitmapImage Load(string path, int width = 0)
    {
        using var stream = File.OpenRead(path);
        var image = new BitmapImage();
        image.BeginInit();
        image.CacheOption = BitmapCacheOption.OnLoad;
        image.DecodePixelWidth = width;
        image.StreamSource = stream;
        image.EndInit();
        image.Freeze();
        return image;
    }

    public static ImageBrush Picture(string path, int width, Stretch stretch) =>
        new(Load(path, width)) { Stretch = stretch, AlignmentX = AlignmentX.Right };

    public static void Write(string file, string text)
    {
        File.WriteAllText(file + ".new", text);
        File.Move(file + ".new", file, true);
    }
}
