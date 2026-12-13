using System;
using System.Windows;

namespace MikuPulse;

// 统一处理信息、确认和命名弹窗。输入无效时在原位置提示。
public partial class Prompt : Window
{
    readonly Func<string, bool>? validate;

    public Prompt(Window owner, string title, string message, string? action = null,
                  string? input = null, Func<string, bool>? validator = null)
    {
        InitializeComponent();
        Owner = owner;
        Title = Heading.Text = title;
        Body.Text = message;
        Accept.Content = action ?? "知道了";
        validate = validator;
        if (action == null) Cancel.Visibility = Visibility.Collapsed;
        if (input == null) Field.Visibility = Visibility.Collapsed;
        else Input.Text = input;
        Accept.IsDefault = input != null || action == null;
        Loaded += (_, _) =>
        {
            if (input != null) { Input.Focus(); Input.SelectAll(); }
            else if (action != null) Cancel.Focus();
            else Accept.Focus();
        };
    }

    public bool ShowModal()
    {
        Owner.Opacity = .88;
        try { return ShowDialog() == true; }
        finally { Owner.Opacity = 1; }
    }

    void Submit(object sender, RoutedEventArgs e)
    {
        if (validate != null && !validate(Input.Text.Trim()))
        {
            Error.Visibility = Visibility.Visible;
            Input.Focus();
            return;
        }
        DialogResult = true;
    }
}
