namespace SDNES.Runner;

internal sealed class AudioOutput : IDisposable
{
    private const int Rate = 48_000;
    private const int BytesPerFrame = 4;
    private const int TargetQueuedFrames = Rate * 55 / 1000;
    private const int MaximumQueuedFrames = Rate * 150 / 1000;
    private nint stream;
    private bool playing;

    public AudioOutput()
    {
        Sdl.Check(Sdl.SDL_InitSubSystem(Sdl.Audio));
        Sdl.AudioSpec spec = new() { Format = Sdl.Signed16LittleEndian, Channels = 2, Frequency = Rate };
        stream = Sdl.SDL_OpenAudioDeviceStream(Sdl.DefaultPlayback, in spec, 0, 0);
        if (stream == 0)
        {
            InvalidOperationException error = Sdl.Error();
            Sdl.SDL_QuitSubSystem(Sdl.Audio);
            throw error;
        }
    }

    public long SubmittedFrames { get; private set; }
    public int PeakQueuedFrames { get; private set; }
    public int EmptyQueueObservations { get; private set; }
    public int OverflowResets { get; private set; }

    public void SetGain(float gain) => Sdl.Check(Sdl.SDL_SetAudioStreamGain(stream, gain));

    public void Submit(nint pcm, int frames)
    {
        int bytes = Sdl.SDL_GetAudioStreamQueued(stream);
        if (bytes < 0)
            throw Sdl.Error();
        int queued = bytes / BytesPerFrame;
        if (playing && queued == 0)
            ++EmptyQueueObservations;
        if (queued + frames > MaximumQueuedFrames)
        {
            ++OverflowResets;
            Clear();
            queued = 0;
        }

        // Host-rate correction follows the emulator's deterministic PCM.
        float correction = Math.Clamp((queued + frames - TargetQueuedFrames) / (float)Rate, -0.03f, 0.03f);
        Sdl.Check(Sdl.SDL_SetAudioStreamFrequencyRatio(stream, 1 + correction));
        Sdl.Check(Sdl.SDL_PutAudioStreamData(stream, pcm, checked(frames * BytesPerFrame)));
        SubmittedFrames += frames;
        PeakQueuedFrames = Math.Max(PeakQueuedFrames, queued + frames);
        if (!playing && queued + frames >= TargetQueuedFrames)
        {
            Sdl.Check(Sdl.SDL_ResumeAudioStreamDevice(stream));
            playing = true;
        }
    }

    public void Clear()
    {
        if (playing)
        {
            Sdl.Check(Sdl.SDL_PauseAudioStreamDevice(stream));
            playing = false;
        }
        Sdl.Check(Sdl.SDL_ClearAudioStream(stream));
    }

    public void Dispose()
    {
        if (stream == 0)
            return;
        Sdl.SDL_DestroyAudioStream(stream);
        stream = 0;
        Sdl.SDL_QuitSubSystem(Sdl.Audio);
    }
}
