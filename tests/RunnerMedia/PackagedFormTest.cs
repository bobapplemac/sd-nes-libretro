using System.Reflection;
using System.Security.Cryptography;

internal static class PackagedFormTest
{
    public static void Run(string package, string data)
    {
        // Invoke the real packaged form on an STA without showing a window.
        var thread = new Thread(() => Check(package, data));
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        thread.Join();
    }

    private static void Check(string package, string data)
    {
        string root = Path.Combine(data, "form");
        Directory.CreateDirectory(root);
        byte[] rom = MakeInputRom();
        string file = Path.Combine(root, "input.nes");
        File.WriteAllBytes(file, rom);
        string save = Path.Combine(root, "saves", Convert.ToHexString(SHA256.HashData(rom)) + ".sav");
        string other = Path.Combine(data, "battery.nes");

        Assembly assembly = Assembly.LoadFrom(Path.Combine(Path.GetFullPath(package), "SDNES.dll"));
        Type formType = assembly.GetType("SDNES.Runner.GameForm", throwOnError: true)!;
        Type storageType = assembly.GetType("SDNES.Runner.Storage", throwOnError: true)!;
        object storage = Activator.CreateInstance(storageType, root)!;
        using (Form form = Open())
        {
            Call(form, "OpenRom", file);
            Call(form, "OnActivated", EventArgs.Empty);
            Control viewport = form.Controls.Cast<Control>().Single(control => control.GetType().Name == "GameViewport");
            if (Call(viewport, "IsInputKey", Keys.Enter) is not true)
                throw new InvalidOperationException("The viewport delegated Enter away from game input.");
            var pressed = new KeyEventArgs(Keys.Enter);
            Call(form, "OnKeyDown", pressed);
            Call(form, "OnKeyUp", new KeyEventArgs(Keys.Enter));
            Call(form, "TickGame");
            ToolStripMenuItem saveState = EmulationItem(form, "&Save State");
            ToolStripMenuItem loadState = EmulationItem(form, "&Load State");
            if (!saveState.Enabled || loadState.Enabled || saveState.ShortcutKeys != Keys.F5 ||
                loadState.ShortcutKeys != Keys.F8)
                throw new InvalidOperationException("State commands were not ready for a game without a saved state.");
            saveState.PerformClick();
            if (!loadState.Enabled)
                throw new InvalidOperationException("Saving did not enable Load State.");
            CheckPalette(form, "Persune 2C02G (US)", 0x575757);
            PaletteItems(form).Single(item => item.Text == "Persune GV-USB2 (NTSC-M)").PerformClick();
            Thread.Sleep(20); // Let the next frame become due while the test owns the message loop.
            Call(form, "TickGame");
            CheckPalette(form, "Persune GV-USB2 (NTSC-M)", 0x494949);
            Call(form, "OpenRom", other);
            if (loadState.Enabled)
                throw new InvalidOperationException("A different ROM inherited the initial ROM's save state.");
            if (!pressed.Handled || File.ReadAllBytes(save)[0] != 1)
                throw new InvalidOperationException("The Start tap did not reach the guest or save during the game change.");
            Call(form, "OnFormClosing", new FormClosingEventArgs(CloseReason.UserClosing, false));
        }
        using (Form form = Open())
        {
            Call(form, "OpenRom", file);
            Call(form, "OnActivated", EventArgs.Empty);
            Call(form, "TickGame");
            CheckPalette(form, "Persune GV-USB2 (NTSC-M)", 0x494949);
            var closing = new FormClosingEventArgs(CloseReason.UserClosing, false);
            Call(form, "OnFormClosing", closing);
            if (closing.Cancel || File.ReadAllBytes(save)[0] != 0)
                throw new InvalidOperationException("The form did not save the new guest byte during normal closing.");
        }
        using (Form form = Open())
        {
            Call(form, "OpenRom", file);
            ToolStripMenuItem loadState = EmulationItem(form, "&Load State");
            if (!loadState.Enabled)
                throw new InvalidOperationException("The new session could not see the saved state.");
            loadState.PerformClick();
            Call(form, "OnFormClosing", new FormClosingEventArgs(CloseReason.UserClosing, false));
            if (File.ReadAllBytes(save)[0] != 1)
                throw new InvalidOperationException("The shortcut command did not restore the original battery byte.");
        }
        Console.WriteLine("Packaged form passed input, ROM switch, close, palette selection, and per-ROM save-state commands across sessions.");

        Form Open() => (Form)Activator.CreateInstance(formType, storage, null, null)!;
    }

    private static object? Call(object target, string method, params object[] args) =>
        target.GetType().GetMethod(method, BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(target, args);

    private static IEnumerable<ToolStripMenuItem> PaletteItems(Form form)
    {
        var view = (ToolStripMenuItem)form.MainMenuStrip!.Items.Cast<ToolStripItem>().Single(item => item.Text == "&View");
        var menu = (ToolStripMenuItem)view.DropDownItems.Cast<ToolStripItem>().Single(item => item.Text == "Color &palette");
        return menu.DropDownItems.Cast<ToolStripMenuItem>();
    }

    private static ToolStripMenuItem EmulationItem(Form form, string name)
    {
        var menu = (ToolStripMenuItem)form.MainMenuStrip!.Items.Cast<ToolStripItem>()
            .Single(item => item.Text == "&Emulation");
        return (ToolStripMenuItem)menu.DropDownItems.Cast<ToolStripItem>().Single(item => item.Text == name);
    }

    private static void CheckPalette(Form form, string choice, int rgb)
    {
        Control viewport = form.Controls.Cast<Control>().Single(control => control.GetType().Name == "GameViewport");
        var bitmap = (Bitmap)viewport.GetType().GetField("frame", BindingFlags.Instance | BindingFlags.NonPublic)!
            .GetValue(viewport)!;
        if (PaletteItems(form).Single(item => item.Checked).Text != choice ||
            (bitmap.GetPixel(0, 0).ToArgb() & 0xffffff) != rgb)
            throw new InvalidOperationException($"The selected palette {choice} did not reach the viewport.");
    }

    private static byte[] MakeInputRom()
    {
        const int header = 16;
        const int prg = 128 * 1024;
        byte[] rom = new byte[header + prg + 8192];
        byte[] fields = [0x4e, 0x45, 0x53, 0x1a, 8, 1, 0x42, 8, 0, 0, 0x70];
        fields.CopyTo(rom, 0);
        byte[] program =
        [
            0x78,
            0xa9, 0x80, 0x8d, 0x01, 0xa0, // Enable PRG RAM.
            0xa9, 1, 0x8d, 0x16, 0x40,    // Latch pad 1.
            0xa9, 0, 0x8d, 0x16, 0x40,
            0xa2, 3,                       // Skip A, B, and Select.
            0xad, 0x16, 0x40, 0xca, 0xd0, 0xfa,
            0xad, 0x16, 0x40, 0x29, 1, 0x8d, 0x00, 0x60, // Store Start in PRG RAM.
            0x4c, 0x20, 0xe0
        ];
        program.CopyTo(rom, header + prg - 8192);
        rom[header + prg - 3] = 0xe0;
        return rom;
    }
}
