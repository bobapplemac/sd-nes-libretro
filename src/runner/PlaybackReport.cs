using System.Diagnostics;
using System.Text.Json;

namespace SDNES.Runner;

// An opt-in local measurement for the packaged runner. The default UI does
// not create a report or capture PCM, pixels, or individual key events.
internal sealed class PlaybackReport(string path, long entry, int stopAfterSeconds)
{
    private long firstFrame;
    private long lastFrame;
    private int frames;
    private int paints;
    private int keyboardSamples;
    private int gamepadSamples;
    private int lateTicks;
    private double maximumInputDelayMs;
    private double coreSeconds;

    public bool DeadlineReached => stopAfterSeconds > 0 && firstFrame != 0 &&
        Stopwatch.GetElapsedTime(firstFrame, lastFrame).TotalSeconds >= stopAfterSeconds;

    public void RecordFrame(long started, long ended, bool keyboard, bool gamepad, long inputTimestamp)
    {
        if (firstFrame == 0)
            firstFrame = ended;
        lastFrame = ended;
        ++frames;
        coreSeconds += Stopwatch.GetElapsedTime(started, ended).TotalSeconds;
        if (keyboard)
            ++keyboardSamples;
        if (gamepad)
            ++gamepadSamples;
        if (inputTimestamp != 0)
            maximumInputDelayMs = Math.Max(maximumInputDelayMs,
                Stopwatch.GetElapsedTime(inputTimestamp, started).TotalMilliseconds);
    }

    public void RecordPaint() => ++paints;
    public void RecordLateTick() => ++lateTicks;

    public void Save(AudioOutput? audio, Gamepads? pads, double nominalFps)
    {
        double measuredSeconds = firstFrame == 0 ? 0 : Stopwatch.GetElapsedTime(firstFrame, lastFrame).TotalSeconds;
        using Process process = Process.GetCurrentProcess();
        var report = new
        {
            SdlVersion = Sdl.SDL_GetVersion(),
            FirstFrameMsFromManagedEntry = firstFrame == 0 ? 0 : Stopwatch.GetElapsedTime(entry, firstFrame).TotalMilliseconds,
            Frames = frames,
            PaintCalls = paints,
            PlaybackTimespanSeconds = measuredSeconds,
            FramesPerSecond = measuredSeconds > 0 ? (frames - 1) / measuredSeconds : 0,
            NominalFramesPerSecond = nominalFps,
            CoreCallsSeconds = coreSeconds,
            ProcessCpuSeconds = process.TotalProcessorTime.TotalSeconds,
            LateTimerTicks = lateTicks,
            KeyboardSamples = keyboardSamples,
            GamepadSamples = gamepadSamples,
            MaximumInputToCoreMs = maximumInputDelayMs,
            MaximumConnectedGamepads = pads?.MaximumConnected ?? 0,
            AudioSubmittedFrames = audio?.SubmittedFrames ?? 0,
            AudioPeakQueuedFrames = audio?.PeakQueuedFrames ?? 0,
            AudioEmptyQueueObservations = audio?.EmptyQueueObservations ?? 0,
            AudioOverflowResets = audio?.OverflowResets ?? 0
        };
        File.WriteAllText(path, JsonSerializer.Serialize(report, new JsonSerializerOptions { WriteIndented = true }));
    }
}
