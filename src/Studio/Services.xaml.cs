using System.Numerics;
using System.Windows;
using System.Windows.Controls;

namespace MikuPulse;

public partial class Services : Window
{
    // 顺序固定，位标记与 Network.h 的 endpoints 表对应。
    internal static readonly string[] names = { "Google", "YouTube", "GitHub", "ChatGPT", "Claude", "Gemini",
                                "Cloudflare", "Microsoft", "X", "Telegram", "Discord" };
    public int Mask { get; private set; }

    public Services(Window owner, int selected)
    {
        InitializeComponent();
        Owner = owner;
        for (int i = 0; i < names.Length; i++)
        {
            string key = names[i].ToLowerInvariant();
            var row = new StackPanel { Orientation = Orientation.Horizontal };
            row.Children.Add(new Image { Source = Preset.Load($"icons/{key}.png", 60), Width = 26, Height = 26 });
            row.Children.Add(new TextBlock { Text = names[i], Margin = new Thickness(10, 0, 0, 0), VerticalAlignment = VerticalAlignment.Center });
            var toggle = new CheckBox { Content = row, Margin = new Thickness(10, 9, 10, 9), IsChecked = (selected & (1 << i)) != 0 };
            Options.Children.Add(toggle);
            toggle.Click += (_, _) => Update();
        }
        Update();
    }

    void Update()
    {
        Mask = 0;
        for (int i = 0; i < names.Length; i++)
            if (((CheckBox)Options.Children[i]).IsChecked == true) Mask |= 1 << i;
        int n = BitOperations.PopCount((uint)Mask);
        Count.Text = $"已选 {n} / 8";
        Accept.IsEnabled = n > 0 && n <= 8;
        foreach (CheckBox toggle in Options.Children)
        {
            toggle.IsEnabled = toggle.IsChecked == true || n < 8;
            toggle.Opacity = toggle.IsEnabled ? 1 : .42;
        }
    }

    void Reset(object sender, RoutedEventArgs e)
    {
        for (int i = 0; i < names.Length; i++)
            ((CheckBox)Options.Children[i]).IsChecked = i < 4;
        Update();
    }

    void Submit(object sender, RoutedEventArgs e) => DialogResult = true;
}
