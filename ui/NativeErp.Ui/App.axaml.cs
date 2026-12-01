using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Controls.Primitives;
using Avalonia.Markup.Xaml;

namespace NativeErp.Ui;

public partial class App : Application
{
    public override void Initialize()
    {
        AvaloniaXamlLoader.Load(this);
        // Fluent draws placeholders at 50 % opacity, which cannot reach 4.5:1 on white.
        // Draw them opaque in the TextSecondary token colour instead.
        TemplatedControl.TemplateAppliedEvent.AddClassHandler<TextBox>((_, e) =>
        {
            if (e.NameScope.Find<TextBlock>("PART_Watermark") is { } hint) hint.Opacity = 1;
        });
    }

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
            desktop.MainWindow = new MainWindow(Workspace.DefaultPath(), Workspace.Language(), Workspace.User());
        base.OnFrameworkInitializationCompleted();
    }
}
