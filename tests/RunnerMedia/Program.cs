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
if (args.Length >= 1)
    CheckBattery(args[0]);
if (args.Length == 2)
    PackagedFormTest.Run(args[1], args[0]);

static void CheckBattery(string directory)
{
    Directory.CreateDirectory(directory);
    var storage = new Storage(directory);
    byte[] firstRom = Mmc1Image(1);
    byte[] secondRom = Mmc3Image();
    File.WriteAllBytes(Path.Combine(directory, "battery.nes"), firstRom);
    File.WriteAllBytes(Path.Combine(directory, "mmc3-battery.nes"), secondRom);

    using (var core = new CoreSession((_, _, _, _) => { }, (_, _) => { }))
    {
        var cartridge = new CartridgeSession(core, storage);
        cartridge.Load(firstRom, () => { });
        core.Run(0, 0);
        cartridge.Load(secondRom, () => { });
        core.Run(0, 0);
        cartridge.Load(firstRom, () => { });
        Require(core.BatteryRam()[0] == 1, "Returning to the first game didn't restore its saved byte.");
        core.Run(0, 0);
        cartridge.Save();
    }
    using (var core = new CoreSession((_, _, _, _) => { }, (_, _) => { }))
    {
        var cartridge = new CartridgeSession(core, storage);
        cartridge.Load(firstRom, () => { });
        Require(core.BatteryRam()[0] == 2, "A new session didn't restore the saved byte.");
        cartridge.Load(secondRom, () => { });
        Require(core.BatteryRam()[0] == 1, "The second game didn't retain its separate save.");
        core.Run(0, 0);
        cartridge.Save();
    }
    using (var core = new CoreSession((_, _, _, _) => { }, (_, _) => { }))
    {
        new CartridgeSession(core, storage).Load(secondRom, () => { });
        Require(core.BatteryRam()[0] == 2, "A new session didn't restore the MMC3 save.");
    }
    Console.WriteLine("Runner MMC1 and MMC3 save RAM passed game changes, save on close, and new sessions.");

    static void Require(bool condition, string message)
    {
        if (!condition)
            throw new InvalidOperationException(message);
    }

    static byte[] Mmc1Image(byte identity)
    {
        const int header = 16;
        const int prg = 128 * 1024;
        byte[] rom = new byte[header + prg + 8192];
        byte[] fields = [0x4e, 0x45, 0x53, 0x1a, 8, 1, 0x12, 8, 0, 0, 0x70];
        fields.CopyTo(rom, 0);
        byte[] program = [0x78, 0xee, 0x00, 0x60, 0x4c, 0x04, 0xc0]; // SEI, INC $6000, JMP $C004.
        program.CopyTo(rom, header + prg - 16384);
        rom[header + prg - 3] = 0xc0;
        rom[^1] = identity;
        return rom;
    }

    static byte[] Mmc3Image()
    {
        const int header = 16;
        const int prg = 128 * 1024;
        byte[] rom = new byte[header + prg + 8192];
        byte[] fields = [0x4e, 0x45, 0x53, 0x1a, 8, 1, 0x42, 8, 0, 0, 0x70];
        fields.CopyTo(rom, 0);
        // SEI, enable PRG RAM, increment $6000 once, then spin.
        byte[] program = [0x78, 0xa9, 0x80, 0x8d, 0x01, 0xa0, 0xee, 0x00, 0x60, 0x4c, 0x09, 0xe0];
        program.CopyTo(rom, header + prg - 8192);
        rom[header + prg - 3] = 0xe0;
        return rom;
    }
}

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
