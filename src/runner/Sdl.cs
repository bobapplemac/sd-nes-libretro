using System.Runtime.InteropServices;

[assembly: DefaultDllImportSearchPaths(DllImportSearchPath.AssemblyDirectory | DllImportSearchPath.System32)]

namespace SDNES.Runner;

internal enum GamepadButton
{
    Unbound = -1, South, East, West, North, Back, Guide, Start, LeftStick, RightStick,
    LeftShoulder, RightShoulder, DpadUp, DpadDown, DpadLeft, DpadRight
}

internal static unsafe class Sdl
{
    private const string Library = "SDL3.dll";
    private const CallingConvention Cdecl = CallingConvention.Cdecl;
    public const uint Audio = 0x0000_0010;
    public const uint Gamepad = 0x0000_2000;
    public const uint DefaultPlayback = 0xffff_ffff;
    public const int Signed16LittleEndian = 0x8010;

    [StructLayout(LayoutKind.Sequential)]
    public struct AudioSpec
    {
        public int Format, Channels, Frequency;
    }

    public static void Check(byte result)
    {
        if (result == 0)
            throw Error();
    }

    public static InvalidOperationException Error() =>
        new(Marshal.PtrToStringUTF8(SDL_GetError()) ?? "SDL3 reported an error.");

    [DllImport(Library, CallingConvention = Cdecl)] public static extern int SDL_GetVersion();
    [DllImport(Library, CallingConvention = Cdecl)] private static extern nint SDL_GetError();
    [DllImport(Library, CallingConvention = Cdecl)] public static extern byte SDL_InitSubSystem(uint flags);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern void SDL_QuitSubSystem(uint flags);
    [DllImport(Library, CallingConvention = Cdecl)]
    public static extern byte SDL_SetHint([MarshalAs(UnmanagedType.LPUTF8Str)] string name,
                                          [MarshalAs(UnmanagedType.LPUTF8Str)] string value);

    [DllImport(Library, CallingConvention = Cdecl)]
    public static extern nint SDL_OpenAudioDeviceStream(uint device, in AudioSpec spec, nint callback, nint userData);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern void SDL_DestroyAudioStream(nint stream);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern byte SDL_ResumeAudioStreamDevice(nint stream);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern byte SDL_PauseAudioStreamDevice(nint stream);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern byte SDL_ClearAudioStream(nint stream);
    [DllImport(Library, CallingConvention = Cdecl)]
    public static extern byte SDL_PutAudioStreamData(nint stream, nint data, int bytes);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern int SDL_GetAudioStreamQueued(nint stream);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern byte SDL_SetAudioStreamGain(nint stream, float gain);
    [DllImport(Library, CallingConvention = Cdecl)]
    public static extern byte SDL_SetAudioStreamFrequencyRatio(nint stream, float ratio);

    [DllImport(Library, CallingConvention = Cdecl)] public static extern void SDL_SetGamepadEventsEnabled(byte enabled);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern void SDL_SetJoystickEventsEnabled(byte enabled);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern void SDL_UpdateGamepads();
    [DllImport(Library, CallingConvention = Cdecl)] public static extern uint* SDL_GetGamepads(out int count);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern void SDL_free(void* items);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern nint SDL_OpenGamepad(uint instance);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern void SDL_CloseGamepad(nint gamepad);
    [DllImport(Library, CallingConvention = Cdecl)] public static extern byte SDL_GamepadConnected(nint gamepad);
    [DllImport(Library, CallingConvention = Cdecl)]
    public static extern byte SDL_GetGamepadButton(nint gamepad, GamepadButton button);
}
