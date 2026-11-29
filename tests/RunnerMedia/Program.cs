using System.Diagnostics;
using System.Runtime.InteropServices;
using SDNES.Runner;

using var gamepads = new Gamepads();
using var first = new VirtualPad();
using var second = new VirtualPad();
GamepadButton[] standard =
[
    GamepadButton.South, GamepadButton.East, GamepadButton.Back, GamepadButton.Start,
    GamepadButton.DpadUp, GamepadButton.DpadDown, GamepadButton.DpadLeft, GamepadButton.DpadRight
];
first.Press(GamepadButton.South);
second.Press(GamepadButton.DpadRight);
WaitFor(() => gamepads.Read(0, standard) == 1 && gamepads.Read(1, standard) == 0x80,
    "Independent SDL virtual gamepads did not reach ports 1 and 2.");
GamepadButton[] remapped = (GamepadButton[])standard.Clone();
remapped[0] = GamepadButton.DpadRight;
remapped[7] = GamepadButton.Unbound;
WaitFor(() => gamepads.Read(1, remapped) == 1, "Remapped gamepad binding did not reach port 2.");
first.Dispose();
WaitFor(() => gamepads.Read(0, standard) == 0 && gamepads.Read(1, standard) == 0x80,
    "Unplugging the first gamepad did not clear its port independently.");
using var replacement = new VirtualPad();
replacement.Press(GamepadButton.East);
WaitFor(() => gamepads.Read(0, standard) == 2 && gamepads.Read(1, standard) == 0x80,
    "Hotplugged gamepad did not fill the first port.");
Console.WriteLine("SDL3 virtual gamepads passed both ports, remapping, disconnect, and hotplug.");

void WaitFor(Func<bool> check, string error)
{
    var timeout = Stopwatch.StartNew();
    while (timeout.ElapsedMilliseconds < 1500)
    {
        gamepads.Poll();
        if (check())
            return;
        Thread.Sleep(10);
    }
    throw new InvalidOperationException(error);
}

internal sealed unsafe class VirtualPad : IDisposable
{
    private uint instance;
    private nint joystick;

    public VirtualPad()
    {
        // The official SDL virtual descriptor is initialized by its size.
        const ushort buttons = 15;
        VirtualDescriptor descriptor = new()
        {
            Version = (uint)sizeof(VirtualDescriptor), Type = 1, Buttons = buttons,
            ButtonMask = (1u << buttons) - 1
        };
        instance = SDL_AttachVirtualJoystick(in descriptor);
        if (instance == 0)
            throw Sdl.Error();
        joystick = SDL_OpenJoystick(instance);
        if (joystick == 0)
        {
            InvalidOperationException error = Sdl.Error();
            Dispose();
            throw error;
        }
    }

    public void Press(GamepadButton button) => Sdl.Check(SDL_SetJoystickVirtualButton(joystick, (int)button, 1));

    public void Dispose()
    {
        if (joystick != 0)
        {
            SDL_CloseJoystick(joystick);
            joystick = 0;
        }
        if (instance != 0)
        {
            SDL_DetachVirtualJoystick(instance);
            instance = 0;
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct VirtualDescriptor
    {
        public uint Version;
        public ushort Type, Reserved, Vendor, Product, Axes, Buttons, Balls, Hats, Touchpads, Sensors;
        public fixed ushort Reserved2[2];
        public uint ButtonMask, AxisMask;
        public nint Name, TouchpadDescriptions, SensorDescriptions, Userdata;
        public nint Update, SetPlayerIndex, Rumble, RumbleTriggers, SetLed, SendEffect, SetSensorsEnabled, Cleanup;
    }

    [DllImport("SDL3.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern uint SDL_AttachVirtualJoystick(in VirtualDescriptor descriptor);
    [DllImport("SDL3.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern byte SDL_DetachVirtualJoystick(uint instance);
    [DllImport("SDL3.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern nint SDL_OpenJoystick(uint instance);
    [DllImport("SDL3.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void SDL_CloseJoystick(nint joystick);
    [DllImport("SDL3.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern byte SDL_SetJoystickVirtualButton(nint joystick, int button, byte pressed);
}
