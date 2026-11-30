using System.Runtime.CompilerServices;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;

namespace SDNES.Runner;

// The Libretro ABI has one active core instance. All calls and callbacks are
// made on the WinForms thread. The core copies the ROM during retro_load_game.
internal sealed unsafe class CoreSession : IDisposable
{
    private const uint SetPixelFormat = 10;
    private const uint SetInputDescriptors = 11;
    private const uint GetVariable = 15;
    private const uint SetVariables = 16;
    private const uint GetVariableUpdate = 17;
    private const string PaletteKey = "sdnes_palette";
    private const uint Xrgb8888 = 1;
    private const uint Joypad = 1;
    private const uint SaveRam = 0;
    private static CoreSession? current;

    private readonly nint library;
    private readonly delegate* unmanaged[Cdecl]<void> deinit;
    private readonly delegate* unmanaged[Cdecl]<GameInfo*, byte> load;
    private readonly delegate* unmanaged[Cdecl]<void> unload;
    private readonly delegate* unmanaged[Cdecl]<void> run;
    private readonly delegate* unmanaged[Cdecl]<void> reset;
    private readonly delegate* unmanaged[Cdecl]<nuint> stateSize;
    private readonly delegate* unmanaged[Cdecl]<byte*, nuint, byte> serialize;
    private readonly delegate* unmanaged[Cdecl]<byte*, nuint, byte> unserialize;
    private readonly delegate* unmanaged[Cdecl]<AvInfo*, void> avInfo;
    private readonly delegate* unmanaged[Cdecl]<uint, nint> memoryData;
    private readonly delegate* unmanaged[Cdecl]<uint, nuint> memorySize;
    private readonly Action<nint, int, int, nuint> video;
    private readonly Action<nint, int> audio;
    private ExceptionDispatchInfo? callbackFailure;
    private bool disposed;
    private bool videoReceived;
    private bool audioReceived;
    private nint paletteValue;
    private bool paletteChanged;
    private byte port1;
    private byte port2;

    public CoreSession(Action<nint, int, int, nuint> video, Action<nint, int> audio)
    {
        if (current is not null)
            throw new InvalidOperationException("A Libretro session is already open.");
        this.video = video;
        this.audio = audio;
        library = NativeLibrary.Load(Path.Combine(AppContext.BaseDirectory, "sd_nes_libretro.dll"));
        try
        {
            var version = (delegate* unmanaged[Cdecl]<uint>)Export("retro_api_version");
            if (version() != 1)
                throw new InvalidDataException("This build requires Libretro ABI version 1.");

            var init = (delegate* unmanaged[Cdecl]<void>)Export("retro_init");
            deinit = (delegate* unmanaged[Cdecl]<void>)Export("retro_deinit");
            load = (delegate* unmanaged[Cdecl]<GameInfo*, byte>)Export("retro_load_game");
            unload = (delegate* unmanaged[Cdecl]<void>)Export("retro_unload_game");
            run = (delegate* unmanaged[Cdecl]<void>)Export("retro_run");
            reset = (delegate* unmanaged[Cdecl]<void>)Export("retro_reset");
            stateSize = (delegate* unmanaged[Cdecl]<nuint>)Export("retro_serialize_size");
            serialize = (delegate* unmanaged[Cdecl]<byte*, nuint, byte>)Export("retro_serialize");
            unserialize = (delegate* unmanaged[Cdecl]<byte*, nuint, byte>)Export("retro_unserialize");
            avInfo = (delegate* unmanaged[Cdecl]<AvInfo*, void>)Export("retro_get_system_av_info");
            memoryData = (delegate* unmanaged[Cdecl]<uint, nint>)Export("retro_get_memory_data");
            memorySize = (delegate* unmanaged[Cdecl]<uint, nuint>)Export("retro_get_memory_size");

            current = this;
            SetCallback("retro_set_environment", (nint)(delegate* unmanaged[Cdecl]<uint, nint, byte>)&Environment);
            callbackFailure?.Throw();
            SetCallback("retro_set_video_refresh", (nint)(delegate* unmanaged[Cdecl]<nint, uint, uint, nuint, void>)&Video);
            SetCallback("retro_set_audio_sample", 0);
            SetCallback("retro_set_audio_sample_batch", (nint)(delegate* unmanaged[Cdecl]<nint, nuint, nuint>)&Audio);
            SetCallback("retro_set_input_poll", (nint)(delegate* unmanaged[Cdecl]<void>)&Poll);
            SetCallback("retro_set_input_state", (nint)(delegate* unmanaged[Cdecl]<uint, uint, uint, uint, short>)&Input);
            init();
        }
        catch
        {
            current = null;
            Marshal.FreeCoTaskMem(paletteValue);
            NativeLibrary.Free(library);
            throw;
        }
    }

    public bool Loaded { get; private set; }
    public double FramesPerSecond { get; private set; }
    public int StateSize => Loaded ? checked((int)stateSize()) : 0;
    public IReadOnlyList<string> PaletteChoices { get; private set; } = [];

    public void SetPalette(string choice)
    {
        if (!PaletteChoices.Contains(choice))
            throw new ArgumentException("The core did not advertise this palette.", nameof(choice));
        nint value = Marshal.StringToCoTaskMemUTF8(choice);
        Marshal.FreeCoTaskMem(paletteValue);
        paletteValue = value;
        paletteChanged = true;
    }

    public void Load(byte[] rom)
    {
        fixed (byte* data = rom)
        {
            GameInfo info = new() { Data = (nint)data, Size = (nuint)rom.Length };
            callbackFailure = null;
            if (load(&info) == 0)
                throw new InvalidDataException("The core rejected this NES cartridge.");
        }
        Loaded = true;
        if (callbackFailure is { } failure)
        {
            Unload();
            failure.Throw();
        }
        AvInfo av = default;
        avInfo(&av);
        if (av.Geometry.Width != 256 || av.Geometry.Height != 240 || av.Timing.SampleRate != 48_000 ||
            !double.IsFinite(av.Timing.FramesPerSecond) || av.Timing.FramesPerSecond <= 0)
        {
            Unload();
            throw new InvalidDataException("This core returned incompatible video or audio settings.");
        }
        FramesPerSecond = av.Timing.FramesPerSecond;
    }

    public void Run(byte first, byte second)
    {
        port1 = first;
        port2 = second;
        callbackFailure = null;
        videoReceived = audioReceived = false;
        run();
        callbackFailure?.Throw();
        if (!videoReceived || !audioReceived)
            throw new InvalidDataException("The NES core stopped producing frames or audio.");
    }

    public void Reset() => reset();

    public byte[] CaptureState()
    {
        int size = StateSize;
        if (size == 0)
            throw new InvalidDataException("The core cannot save this game state.");
        var state = new byte[size];
        fixed (byte* data = state)
            if (serialize(data, (nuint)size) == 0)
                throw new InvalidDataException("The core could not save this game state.");
        return state;
    }

    public void RestoreState(byte[] state)
    {
        if (state.Length == 0 || state.Length != StateSize)
            throw new InvalidDataException("The save state has an incompatible size.");
        fixed (byte* data = state)
            if (unserialize(data, (nuint)state.Length) == 0)
                throw new InvalidDataException("The save state is damaged or incompatible with this game or core version.");
    }

    public void Unload()
    {
        if (!Loaded)
            return;
        unload();
        Loaded = false;
    }

    public Span<byte> BatteryRam()
    {
        nuint size = memorySize(SaveRam);
        nint data = memoryData(SaveRam);
        if (size == 0)
            return Span<byte>.Empty;
        if (data == 0)
            throw new InvalidDataException("The core returned a null save RAM pointer.");
        return new Span<byte>((void*)data, checked((int)size));
    }

    public void Dispose()
    {
        if (disposed)
            return;
        disposed = true;
        Unload();
        deinit();
        current = null;
        Marshal.FreeCoTaskMem(paletteValue);
        NativeLibrary.Free(library);
    }

    private nint Export(string symbol) => NativeLibrary.GetExport(library, symbol);
    private void SetCallback(string symbol, nint callback) =>
        ((delegate* unmanaged[Cdecl]<nint, void>)Export(symbol))(callback);

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte Environment(uint command, nint data) => command switch
    {
        SetPixelFormat => data != 0 && *(uint*)data == Xrgb8888 ? (byte)1 : (byte)0,
        SetInputDescriptors => 1,
        SetVariables or GetVariable or GetVariableUpdate when current is { } session =>
            session.PaletteOption(command, data),
        _ => 0
    };

    private byte PaletteOption(uint command, nint data)
    {
        try
        {
            if (data == 0)
                return command == GetVariableUpdate ? (byte)0 : (byte)1;
            if (command == GetVariableUpdate)
            {
                *(byte*)data = paletteChanged ? (byte)1 : (byte)0;
                return 1;
            }

            var variable = (Variable*)data;
            bool isPalette = Marshal.PtrToStringUTF8(variable->Key) == PaletteKey;
            if (command == GetVariable)
            {
                variable->Value = isPalette ? paletteValue : 0;
                if (isPalette)
                    paletteChanged = false;
            }
            else if (isPalette && Marshal.PtrToStringUTF8(variable->Value) is { } description)
            {
                // The original ABI stores the description and the choices in one string.
                int separator = description.IndexOf(';');
                if (separator >= 0)
                    PaletteChoices = description[(separator + 1)..].Split('|', StringSplitOptions.TrimEntries);
            }
            return 1;
        }
        catch (Exception error)
        {
            callbackFailure ??= ExceptionDispatchInfo.Capture(error);
            return 0;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Video(nint data, uint width, uint height, nuint pitch)
    {
        if (current is not { } session || data == 0)
            return;
        try
        {
            session.video(data, checked((int)width), checked((int)height), pitch);
            session.videoReceived = true;
        }
        catch (Exception error) { session.callbackFailure ??= ExceptionDispatchInfo.Capture(error); }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static nuint Audio(nint data, nuint frames)
    {
        if (current is not { } session)
            return 0;
        try
        {
            session.audio(data, checked((int)frames));
            session.audioReceived = frames > 0;
            return frames;
        }
        catch (Exception error)
        {
            session.callbackFailure ??= ExceptionDispatchInfo.Capture(error);
            return 0;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Poll() { } // The window supplies the complete input snapshot before retro_run.

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static short Input(uint port, uint device, uint index, uint id)
    {
        if (current is not { } session || port > 1 || device != Joypad || index != 0)
            return 0;
        int bit = id switch
        {
            8 => 0, // A
            0 => 1, // B
            2 => 2, 3 => 3, 4 => 4, 5 => 5, 6 => 6, 7 => 7,
            _ => -1
        };
        byte buttons = port == 0 ? session.port1 : session.port2;
        return bit >= 0 && (buttons & (1 << bit)) != 0 ? (short)1 : (short)0;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct GameInfo
    {
        public nint Path;
        public nint Data;
        public nuint Size;
        public nint Metadata;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Variable
    {
        public nint Key;
        public nint Value;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Geometry
    {
        public uint Width, Height, MaximumWidth, MaximumHeight;
        public float AspectRatio;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Timing
    {
        public double FramesPerSecond, SampleRate;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct AvInfo
    {
        public Geometry Geometry;
        public Timing Timing;
    }
}
