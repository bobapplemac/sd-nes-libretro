using System.Diagnostics;

namespace SDNES.Runner;

internal static class Program
{
    public const string ProductName = "SD-NES-Libretro";

    [STAThread]
    private static void Main(string[] args)
    {
        long entry = Stopwatch.GetTimestamp();
        ApplicationConfiguration.Initialize();
        if (args.Length > 1)
        {
            MessageBox.Show("Usage: SDNES.exe [ROM path]", ProductName);
            return;
        }
        string root = Environment.GetEnvironmentVariable("SDNES_RUNNER_DATA") ??
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "SDNES-Libretro");
        string? reportPath = Environment.GetEnvironmentVariable("SDNES_PLAYBACK_REPORT");
        _ = int.TryParse(Environment.GetEnvironmentVariable("SDNES_PLAYBACK_SECONDS"), out int stopAfterSeconds);
        var report = string.IsNullOrWhiteSpace(reportPath) ? null :
            new PlaybackReport(reportPath, entry, Math.Clamp(stopAfterSeconds, 0, 3600));
        try
        {
            using var window = new GameForm(new Storage(root), args.FirstOrDefault(), report);
            Application.Run(window);
        }
        catch (Exception error) when (error is DllNotFoundException or BadImageFormatException or EntryPointNotFoundException
                                      or IOException or InvalidOperationException)
        {
            MessageBox.Show(error.Message, ProductName, MessageBoxButtons.OK, MessageBoxIcon.Error);
        }
    }
}
