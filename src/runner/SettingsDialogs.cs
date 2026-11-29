namespace SDNES.Runner;

internal sealed class InputDialog : Form
{
    private static readonly string[] ButtonNames = ["A", "B", "Select", "Start", "Up", "Down", "Left", "Right"];
    private readonly Keys[][] keyboard;
    private readonly ComboBox[][] gamepadControls = [new ComboBox[8], new ComboBox[8]];
    private readonly Button[][] keyControls = [new Button[8], new Button[8]];
    private (int Port, int Button)? capturing;

    public InputDialog(Preferences preferences)
    {
        keyboard = [.. preferences.Keyboard.Select(keys => (Keys[])keys.Clone())];
        Text = "Controller bindings";
        StartPosition = FormStartPosition.CenterParent;
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MaximizeBox = MinimizeBox = false;
        Padding = new Padding(12);
        var table = new TableLayoutPanel
        {
            ColumnCount = 5, RowCount = 10, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink,
            Location = new Point(Padding.Left, Padding.Top)
        };
        string[] headings = ["Button", "Port 1 keyboard", "Port 1 gamepad", "Port 2 keyboard", "Port 2 gamepad"];
        for (int column = 0; column < headings.Length; ++column)
            table.Controls.Add(new Label { Text = headings[column], AutoSize = true, Anchor = AnchorStyles.Left }, column, 0);
        for (int bit = 0; bit < ButtonNames.Length; ++bit)
        {
            table.Controls.Add(new Label { Text = ButtonNames[bit], AutoSize = true, Anchor = AnchorStyles.Left }, 0, bit + 1);
            for (int port = 0; port < 2; ++port)
                AddBindings(table, preferences, port, bit);
        }
        var ok = new Button { Text = "OK", DialogResult = DialogResult.OK, AutoSize = true };
        var cancel = new Button { Text = "Cancel", DialogResult = DialogResult.Cancel, AutoSize = true };
        var actions = new FlowLayoutPanel { AutoSize = true, FlowDirection = FlowDirection.RightToLeft, Dock = DockStyle.Fill };
        actions.Controls.AddRange([cancel, ok]);
        table.SetColumnSpan(actions, 5);
        table.Controls.Add(actions, 0, 9);
        Controls.Add(table);
        ClientSize = table.GetPreferredSize(Size.Empty) + Padding.Size;
        AcceptButton = ok;
        CancelButton = cancel;
    }

    private void AddBindings(TableLayoutPanel table, Preferences preferences, int port, int bit)
    {
        var key = new Button { Text = KeyLabel(keyboard[port][bit]), AutoSize = true, MinimumSize = new Size(110, 0) };
        key.Click += (_, _) =>
        {
            EndCapture();
            capturing = (port, bit);
            key.Text = "Press a key";
        };
        key.LostFocus += (_, _) => EndCapture();
        keyControls[port][bit] = key;
        table.Controls.Add(key, 1 + 2 * port, bit + 1);
        var gamepad = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 124 };
        gamepad.Items.AddRange(Enum.GetValues<GamepadButton>().Cast<object>().ToArray());
        gamepad.SelectedItem = preferences.Gamepad[port][bit];
        gamepadControls[port][bit] = gamepad;
        table.Controls.Add(gamepad, 2 + 2 * port, bit + 1);
    }

    private static string KeyLabel(Keys key) => key == Keys.None ? "Unbound" : key.ToString();

    private void EndCapture()
    {
        if (capturing is not { } capture)
            return;
        keyControls[capture.Port][capture.Button].Text = KeyLabel(keyboard[capture.Port][capture.Button]);
        capturing = null;
    }

    protected override bool ProcessCmdKey(ref Message message, Keys keyData)
    {
        if (capturing is not { } capture)
            return base.ProcessCmdKey(ref message, keyData);
        Keys key = keyData & Keys.KeyCode;
        if (key != Keys.Escape)
            keyboard[capture.Port][capture.Button] = key == Keys.Delete ? Keys.None : key;
        EndCapture();
        return true;
    }

    public void ApplyTo(Preferences preferences)
    {
        preferences.Keyboard = keyboard;
        preferences.Gamepad = [.. gamepadControls.Select(port => port
            .Select(control => (GamepadButton)control.SelectedItem!).ToArray())];
    }
}

internal sealed class AudioDialog : Form
{
    private readonly TrackBar volume;
    private readonly CheckBox mute;

    public AudioDialog(Preferences preferences)
    {
        Text = "Audio settings";
        StartPosition = FormStartPosition.CenterParent;
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MaximizeBox = MinimizeBox = false;
        Padding = new Padding(12);
        var fields = new FlowLayoutPanel
        {
            AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, WrapContents = false,
            FlowDirection = FlowDirection.TopDown, Location = new Point(Padding.Left, Padding.Top)
        };
        var label = new Label { Text = $"Volume {preferences.Volume}%", AutoSize = true };
        volume = new TrackBar { Minimum = 0, Maximum = 100, TickFrequency = 10, Value = preferences.Volume, Width = 240 };
        volume.ValueChanged += (_, _) => label.Text = $"Volume {volume.Value}%";
        mute = new CheckBox { Text = "Mute", Checked = preferences.Mute, AutoSize = true };
        var ok = new Button { Text = "OK", DialogResult = DialogResult.OK, AutoSize = true };
        var cancel = new Button { Text = "Cancel", DialogResult = DialogResult.Cancel, AutoSize = true };
        var actions = new FlowLayoutPanel { AutoSize = true };
        actions.Controls.AddRange([ok, cancel]);
        fields.Controls.AddRange([label, volume, mute, actions]);
        Controls.Add(fields);
        ClientSize = fields.GetPreferredSize(Size.Empty) + Padding.Size;
        AcceptButton = ok;
        CancelButton = cancel;
    }

    public void ApplyTo(Preferences preferences)
    {
        preferences.Volume = volume.Value;
        preferences.Mute = mute.Checked;
    }
}
