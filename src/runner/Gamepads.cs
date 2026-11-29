namespace SDNES.Runner;

internal sealed unsafe class Gamepads : IDisposable
{
    private readonly nint[] handles = new nint[2];
    private readonly uint[] instances = new uint[2];
    private long nextDiscovery;
    private bool disposed;
    public int MaximumConnected { get; private set; }

    public Gamepads()
    {
        // WinForms owns focus. Poll SDL without enqueuing events from an SDL window.
        Sdl.SDL_SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
        Sdl.Check(Sdl.SDL_InitSubSystem(Sdl.Gamepad));
        Sdl.SDL_SetGamepadEventsEnabled(0);
        Sdl.SDL_SetJoystickEventsEnabled(0);
    }

    public void Poll()
    {
        Sdl.SDL_UpdateGamepads();
        for (int port = 0; port < handles.Length; ++port)
            if (handles[port] != 0 && Sdl.SDL_GamepadConnected(handles[port]) == 0)
                Close(port);

        long now = Environment.TickCount64;
        if (now < nextDiscovery || (handles[0] != 0 && handles[1] != 0))
            return;
        nextDiscovery = now + 250;
        uint* available = Sdl.SDL_GetGamepads(out int count);
        if (available == null)
            return;
        try
        {
            for (int index = 0; index < count; ++index)
            {
                uint instance = available[index];
                if (instance == instances[0] || instance == instances[1])
                    continue;
                int port = Array.IndexOf(handles, 0);
                if (port < 0)
                    break;
                nint handle = Sdl.SDL_OpenGamepad(instance);
                if (handle != 0)
                {
                    handles[port] = handle;
                    instances[port] = instance;
                    MaximumConnected = Math.Max(MaximumConnected, handles[0] != 0 && handles[1] != 0 ? 2 : 1);
                }
            }
        }
        finally { Sdl.SDL_free(available); }
    }

    public byte Read(int port, GamepadButton[] bindings)
    {
        nint pad = handles[port];
        if (pad == 0)
            return 0;
        byte buttons = 0;
        for (int bit = 0; bit < bindings.Length; ++bit)
            if (bindings[bit] != GamepadButton.Unbound && Sdl.SDL_GetGamepadButton(pad, bindings[bit]) != 0)
                buttons |= (byte)(1 << bit);
        return buttons;
    }

    private void Close(int port)
    {
        if (handles[port] != 0)
            Sdl.SDL_CloseGamepad(handles[port]);
        handles[port] = 0;
        instances[port] = 0;
    }

    public void Dispose()
    {
        if (disposed)
            return;
        disposed = true;
        Close(0);
        Close(1);
        Sdl.SDL_QuitSubSystem(Sdl.Gamepad);
    }
}
