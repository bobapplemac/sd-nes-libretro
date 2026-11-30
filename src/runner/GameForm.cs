using System.Diagnostics;

namespace SDNES.Runner;

internal sealed class GameForm : Form
{
    private readonly GameViewport viewport = new();
    private readonly MenuStrip menus = new();
    private readonly ToolStripMenuItem pauseItem;
    private readonly ToolStripMenuItem resetItem;
    private readonly ToolStripMenuItem saveStateItem;
    private readonly ToolStripMenuItem loadStateItem;
    private readonly ToolStripMenuItem integerItem;
    private readonly ToolStripMenuItem aspectItem;
    private readonly ToolStripMenuItem muteItem;
    private readonly System.Windows.Forms.Timer timer = new() { Interval = 1 };
    private readonly HashSet<Keys> pressed = [];
    private readonly HashSet<Keys> pendingPresses = [];
    private readonly Storage storage;
    private readonly Preferences preferences;
    private readonly CoreSession core;
    private readonly CartridgeSession cartridges;
    private readonly Gamepads? gamepads;
    private readonly PlaybackReport? report;
    private AudioOutput? audio;
    private string? romName;
    private bool paused;
    private bool active;
    private bool fullscreen;
    private bool resourcesDisposed;
    private Rectangle windowBounds;
    private FormWindowState windowState;
    private double due;
    private long pendingInputTimestamp;

    public GameForm(Storage storage, string? initialRom, PlaybackReport? report)
    {
        this.storage = storage;
        this.report = report;
        preferences = storage.ReadPreferences();
        Text = Program.ProductName;
        ClientSize = new Size(640, 505);
        MinimumSize = new Size(340, 290);
        StartPosition = FormStartPosition.CenterScreen;
        KeyPreview = true;

        core = new CoreSession(viewport.CopyFrame, SubmitAudio);
        cartridges = new CartridgeSession(core, storage);
        pauseItem = Item("&Pause", Keys.Control | Keys.P, TogglePause);
        resetItem = Item("&Reset", Keys.Control | Keys.R, ResetGame);
        saveStateItem = Item("&Save State", Keys.F5, SaveState);
        loadStateItem = Item("&Load State", Keys.F8, LoadState);
        integerItem = Item("&Integer scaling", Keys.None, ToggleIntegerScale);
        aspectItem = Item("&Correct aspect ratio", Keys.None, ToggleAspect);
        muteItem = Item("&Mute", Keys.Control | Keys.M, ToggleMute);
        menus.Items.AddRange([
            MenuGroup("&File", Item("&Open ROM…", Keys.Control | Keys.O, OpenDialog),
                 new ToolStripSeparator(), Item("E&xit", Keys.None, Close)),
            MenuGroup("&Emulation", pauseItem, resetItem, new ToolStripSeparator(), saveStateItem, loadStateItem),
            MenuGroup("&View", Item("&Fullscreen", Keys.F11, ToggleFullscreen), integerItem, aspectItem,
                BuildPaletteMenu()),
            MenuGroup("&Settings", Item("&Controller bindings…", Keys.None, EditBindings),
                 Item("&Audio…", Keys.None, EditAudio), muteItem),
            MenuGroup("&Help", Item("&About…", Keys.None, ShowAbout))
        ]);
        Controls.Add(viewport);
        Controls.Add(menus);
        MainMenuStrip = menus;
        ApplySettings();
        UpdateTitleAndCommands();

        var mediaErrors = new List<string>();
        try { gamepads = new Gamepads(); }
        catch (InvalidOperationException error) { mediaErrors.Add($"Gamepads: {error.Message}"); }
        try
        {
            audio = new AudioOutput();
            ApplySettings();
        }
        catch (InvalidOperationException error)
        {
            audio?.Dispose();
            audio = null;
            mediaErrors.Add($"Audio: {error.Message}");
        }
        timer.Tick += (_, _) => TickGame();
        if (report is not null)
            viewport.Paint += (_, _) => report.RecordPaint();
        Shown += (_, _) =>
        {
            viewport.Focus();
            if (mediaErrors.Count > 0)
                MessageBox.Show(this, string.Join(Environment.NewLine, mediaErrors), Text,
                    MessageBoxButtons.OK, MessageBoxIcon.Warning);
            if (initialRom is not null)
                OpenRom(initialRom);
            timer.Start();
        };
    }

    private static ToolStripMenuItem Item(string text, Keys shortcut, Action action)
    {
        var item = new ToolStripMenuItem(text) { ShortcutKeys = shortcut };
        item.Click += (_, _) => action();
        return item;
    }

    private static ToolStripMenuItem MenuGroup(string text, params ToolStripItem[] items) => new(text, null, items);

    private ToolStripMenuItem BuildPaletteMenu()
    {
        var menu = new ToolStripMenuItem("Color &palette") { Enabled = core.PaletteChoices.Count > 0 };
        if (!menu.Enabled)
            return menu;
        string selected = preferences.Palette is { } saved && core.PaletteChoices.Contains(saved)
            ? saved
            : core.PaletteChoices[0];
        core.SetPalette(selected);
        foreach (string choice in core.PaletteChoices)
        {
            var item = new ToolStripMenuItem(choice) { Checked = choice == selected };
            item.Click += (_, _) =>
            {
                core.SetPalette(choice);
                preferences.Palette = choice;
                foreach (ToolStripMenuItem entry in menu.DropDownItems)
                    entry.Checked = entry == item;
            };
            menu.DropDownItems.Add(item);
        }
        return menu;
    }

    private void UpdateTitleAndCommands()
    {
        pauseItem.Enabled = resetItem.Enabled = romName is not null;
        saveStateItem.Enabled = cartridges.CanSaveState;
        loadStateItem.Enabled = cartridges.HasSaveState;
        pauseItem.Text = paused ? "&Resume" : "&Pause";
        Text = romName is null ? Program.ProductName :
            $"{romName}  |  {Program.ProductName}" + (paused ? " (paused)" : "");
    }

    private void ApplySettings()
    {
        integerItem.Checked = preferences.IntegerScale;
        aspectItem.Checked = preferences.CorrectAspect;
        viewport.SetScaling(preferences.IntegerScale, preferences.CorrectAspect);
        muteItem.Checked = preferences.Mute;
        if (audio is not null)
            audio.SetGain(preferences.Mute ? 0 : preferences.Volume / 100f);
    }

    private void ToggleIntegerScale()
    {
        preferences.IntegerScale = !preferences.IntegerScale;
        HandleMediaAction(ApplySettings);
    }

    private void ToggleAspect()
    {
        preferences.CorrectAspect = !preferences.CorrectAspect;
        HandleMediaAction(ApplySettings);
    }

    private void ToggleMute()
    {
        preferences.Mute = !preferences.Mute;
        HandleMediaAction(ApplySettings);
    }

    private void EditBindings() => WithModalPause(() =>
    {
        using var dialog = new InputDialog(preferences);
        if (dialog.ShowDialog(this) == DialogResult.OK)
            dialog.ApplyTo(preferences);
    });

    private void EditAudio() => WithModalPause(() =>
    {
        using var dialog = new AudioDialog(preferences);
        if (dialog.ShowDialog(this) == DialogResult.OK)
        {
            dialog.ApplyTo(preferences);
            ApplySettings();
        }
    });

    private void ShowAbout() => WithModalPause(() =>
    {
        string version = typeof(GameForm).Assembly.GetName().Version!.ToString(3);
        MessageBox.Show(this, $"{Program.ProductName} {version}\nWindows companion for the native NES core\n" +
            "Copyright © 2026 Andrew Moore · MIT license", Program.ProductName,
            MessageBoxButtons.OK, MessageBoxIcon.Information);
    });

    private void OpenDialog() => WithModalPause(() =>
    {
        using var dialog = new OpenFileDialog { Filter = "NES images (*.nes)|*.nes", CheckFileExists = true };
        if (dialog.ShowDialog(this) == DialogResult.OK)
            OpenRom(dialog.FileName);
    });

    private void OpenRom(string path)
    {
        try
        {
            byte[] rom = Storage.ReadRom(path);
            cartridges.Load(rom, () =>
            {
                ClearKeyboard();
                romName = null;
                viewport.ClearFrame();
                ClearAudio();
            });
            romName = Path.GetFileNameWithoutExtension(path);
            paused = false;
            due = Stopwatch.GetTimestamp();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException)
        {
            ShowError(error);
        }
        UpdateTitleAndCommands();
        viewport.Focus();
    }

    private void TogglePause()
    {
        if (!core.Loaded)
            return;
        paused = !paused;
        ClearKeyboard();
        ClearAudio();
        due = Stopwatch.GetTimestamp();
        UpdateTitleAndCommands();
    }

    private void ResetGame()
    {
        if (!core.Loaded)
            return;
        core.Reset();
        ClearKeyboard();
        ClearAudio();
    }

    private void SaveState()
    {
        try
        {
            cartridges.SaveState();
            loadStateItem.Enabled = true;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            ShowError(error);
        }
    }

    private void LoadState()
    {
        try
        {
            cartridges.LoadState();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            UpdateTitleAndCommands();
            ShowError(error);
            return;
        }
        ClearKeyboard();
        ClearAudio();
        viewport.ClearFrame();
        paused = false;
        due = Stopwatch.GetTimestamp();
        UpdateTitleAndCommands();
    }

    private void ToggleFullscreen()
    {
        if (!fullscreen)
        {
            windowState = WindowState;
            windowBounds = WindowState == FormWindowState.Normal ? Bounds : RestoreBounds;
            Rectangle monitor = Screen.FromControl(this).Bounds;
            WindowState = FormWindowState.Normal;
            FormBorderStyle = FormBorderStyle.None;
            menus.Visible = false;
            Bounds = monitor;
            fullscreen = true;
        }
        else
        {
            WindowState = FormWindowState.Normal;
            FormBorderStyle = FormBorderStyle.Sizable;
            menus.Visible = true;
            Bounds = windowBounds;
            WindowState = windowState;
            fullscreen = false;
        }
        viewport.Focus();
    }

    protected override bool ProcessCmdKey(ref Message message, Keys keyData)
    {
        if (fullscreen && keyData is Keys.F11 or Keys.Escape)
        {
            ToggleFullscreen();
            return true;
        }
        return base.ProcessCmdKey(ref message, keyData);
    }

    protected override void OnKeyDown(KeyEventArgs args)
    {
        if (active && (args.Modifiers == Keys.None || args.KeyCode == Keys.ShiftKey) &&
            preferences.Keyboard.Any(keys => Array.IndexOf(keys, args.KeyCode) >= 0))
        {
            if (pressed.Add(args.KeyCode))
            {
                // Even a short tap is visible at one input snapshot.
                pendingPresses.Add(args.KeyCode);
                if (report is not null && pendingInputTimestamp == 0)
                    pendingInputTimestamp = Stopwatch.GetTimestamp();
            }
            args.Handled = true;
        }
        base.OnKeyDown(args);
    }

    protected override void OnKeyUp(KeyEventArgs args)
    {
        pressed.Remove(args.KeyCode);
        base.OnKeyUp(args);
    }

    protected override void OnActivated(EventArgs args)
    {
        active = true;
        base.OnActivated(args);
    }

    protected override void OnDeactivate(EventArgs args)
    {
        active = false;
        ClearKeyboard();
        base.OnDeactivate(args);
    }

    private void ClearKeyboard()
    {
        pressed.Clear();
        pendingPresses.Clear();
        pendingInputTimestamp = 0;
    }

    private byte ReadKeyboard(int port)
    {
        if (!active)
            return 0;
        byte bits = 0;
        Keys[] bindings = preferences.Keyboard[port];
        for (int bit = 0; bit < bindings.Length; ++bit)
            if (pressed.Contains(bindings[bit]) || pendingPresses.Contains(bindings[bit]))
                bits |= (byte)(1 << bit);
        return bits;
    }

    private void TickGame()
    {
        if (!core.Loaded || paused)
            return;
        long now = Stopwatch.GetTimestamp();
        if (now < due)
            return;
        double frameTicks = Stopwatch.Frequency / core.FramesPerSecond;
        int frames = 0;
        try
        {
            if (active)
                gamepads?.Poll();
            byte firstPad = active ? gamepads?.Read(0, preferences.Gamepad[0]) ?? 0 : (byte)0;
            byte secondPad = active ? gamepads?.Read(1, preferences.Gamepad[1]) ?? 0 : (byte)0;
            // Bound catch-up work so the window continues handling input and paint messages.
            do
            {
                byte firstKey = ReadKeyboard(0);
                byte secondKey = ReadKeyboard(1);
                long started = report is null ? 0 : Stopwatch.GetTimestamp();
                core.Run((byte)(firstPad | firstKey), (byte)(secondPad | secondKey));
                if (report is not null)
                    report.RecordFrame(started, Stopwatch.GetTimestamp(), (firstKey | secondKey) != 0,
                        (firstPad | secondPad) != 0, pendingInputTimestamp);
                pendingPresses.Clear();
                pendingInputTimestamp = 0;
                due += frameTicks;
                ++frames;
            } while (due <= now && frames < 3);
            viewport.Invalidate();
            if (due <= now)
            {
                due = now + frameTicks;
                report?.RecordLateTick();
            }
            if (report?.DeadlineReached == true)
                Close();
        }
        catch (Exception error) when (error is InvalidOperationException or InvalidDataException)
        {
            paused = true;
            ClearAudio();
            UpdateTitleAndCommands();
            ShowError(error);
        }
    }

    private void SubmitAudio(nint pcm, int frames)
    {
        try { audio?.Submit(pcm, frames); }
        catch (InvalidOperationException error) { DisableAudio(error); }
    }

    private void ClearAudio() => HandleMediaAction(() => audio?.Clear());

    private void HandleMediaAction(Action action)
    {
        try { action(); }
        catch (InvalidOperationException error) { DisableAudio(error); }
    }

    private void DisableAudio(InvalidOperationException error)
    {
        audio?.Dispose();
        audio = null;
        // Native callbacks return before a modal message pumps the window queue.
        BeginInvoke(() => ShowError(error));
    }

    private void WithModalPause(Action action)
    {
        timer.Stop();
        ClearAudio();
        ClearKeyboard();
        try { HandleMediaAction(action); }
        finally
        {
            due = Stopwatch.GetTimestamp();
            timer.Start();
            viewport.Focus();
        }
    }

    private void ShowError(Exception error) =>
        MessageBox.Show(this, error.Message, Program.ProductName, MessageBoxButtons.OK, MessageBoxIcon.Error);

    protected override void OnFormClosing(FormClosingEventArgs args)
    {
        timer.Stop();
        try { cartridges.Save(); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            args.Cancel = MessageBox.Show(this, $"{error.Message}{Environment.NewLine}Close without saving battery RAM?",
                Program.ProductName, MessageBoxButtons.YesNo, MessageBoxIcon.Warning) != DialogResult.Yes;
        }
        if (!args.Cancel)
        {
            try { storage.WritePreferences(preferences); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { ShowError(error); }
            try { report?.Save(audio, gamepads, core.FramesPerSecond); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { ShowError(error); }
        }
        else
        {
            due = Stopwatch.GetTimestamp();
            timer.Start();
        }
        base.OnFormClosing(args);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing && !resourcesDisposed)
        {
            resourcesDisposed = true;
            timer.Dispose();
            core?.Dispose();
            audio?.Dispose();
            gamepads?.Dispose();
        }
        base.Dispose(disposing);
    }
}
