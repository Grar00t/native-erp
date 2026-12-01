using System;
using System.IO;
using Avalonia;
using Avalonia.Headless;
using Avalonia.Threading;

namespace NativeErp.Ui;

internal static class Program
{
    [STAThread]
    public static int Main(string[] args)
    {
        // --headless-smoke <png>: open the shell over the configured workspace, render one frame, exit.
        // Used to observe the real executable's system calls without a display.
        if (args.Length == 2 && args[0] == "--headless-smoke")
            return Smoke(args[1]);
        return BuildAvaloniaApp().StartWithClassicDesktopLifetime(args);
    }

    public static AppBuilder BuildAvaloniaApp() =>
        AppBuilder.Configure<App>().UsePlatformDetect().WithInterFont().LogToTrace();

    private static int Smoke(string png)
    {
        AppBuilder.Configure<App>().UseSkia().WithInterFont()
            .UseHeadless(new AvaloniaHeadlessPlatformOptions { UseHeadlessDrawing = false })
            .SetupWithoutStarting();
        var window = new MainWindow(Workspace.DefaultPath(), Workspace.Language(), Workspace.User());
        window.Show();
        Dispatcher.UIThread.RunJobs();
        AvaloniaHeadlessPlatform.ForceRenderTimerTick();
        var frame = window.CaptureRenderedFrame();
        frame?.Save(png);
        window.Close();
        return frame != null && File.Exists(png) ? 0 : 1;
    }
}
