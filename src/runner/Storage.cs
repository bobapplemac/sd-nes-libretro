using System.Security.Cryptography;
using System.Text.Json;

namespace SDNES.Runner;

internal sealed class Preferences
{
    public bool IntegerScale { get; set; } = true;
    public bool CorrectAspect { get; set; } = true;
    public string? Palette { get; set; }
    public bool Mute { get; set; }
    public int Volume { get; set; } = 75;
    public Keys[][] Keyboard { get; set; } =
    [
        [Keys.X, Keys.Z, Keys.Back, Keys.Enter, Keys.Up, Keys.Down, Keys.Left, Keys.Right],
        [Keys.G, Keys.F, Keys.R, Keys.T, Keys.W, Keys.S, Keys.A, Keys.D]
    ];
    public GamepadButton[][] Gamepad { get; set; } = [DefaultGamepad(), DefaultGamepad()];

    public bool Valid() =>
        Volume is >= 0 and <= 100 &&
        Keyboard is { Length: 2 } && Keyboard.All(keys => keys is { Length: 8 } &&
            Array.TrueForAll(keys, key => key == (key & Keys.KeyCode))) &&
        Gamepad is { Length: 2 } && Gamepad.All(buttons => buttons is { Length: 8 } &&
            Array.TrueForAll(buttons, button => Enum.IsDefined(button)));

    private static GamepadButton[] DefaultGamepad() =>
    [
        GamepadButton.South, GamepadButton.East, GamepadButton.Back, GamepadButton.Start,
        GamepadButton.DpadUp, GamepadButton.DpadDown, GamepadButton.DpadLeft, GamepadButton.DpadRight
    ];
}

internal sealed class Storage
{
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };
    private readonly string root;

    public Storage(string directory) => root = directory;

    public Preferences ReadPreferences()
    {
        string path = Path.Combine(root, "preferences.json");
        try
        {
            if (File.Exists(path))
            {
                using FileStream file = File.OpenRead(path);
                if (file.Length <= 64 * 1024 && JsonSerializer.Deserialize<Preferences>(file) is { } preferences &&
                    preferences.Valid())
                    return preferences;
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            // Preferences can be reset independently of cartridge save data.
        }
        return new Preferences();
    }

    public void WritePreferences(Preferences preferences) =>
        ReplaceFile(Path.Combine(root, "preferences.json"), JsonSerializer.SerializeToUtf8Bytes(preferences, JsonOptions));

    public static string RomId(byte[] rom) => Convert.ToHexString(SHA256.HashData(rom));
    public string BatteryPath(string romId) => Path.Combine(root, "saves", romId + ".sav");
    public string StatePath(string romId) => Path.Combine(root, "states", romId + ".state");

    public static byte[] ReadState(string path, int size)
    {
        using FileStream file = File.OpenRead(path);
        if (size == 0 || file.Length != size)
            throw new InvalidDataException("The save state has an incompatible size.");
        var state = new byte[size];
        file.ReadExactly(state);
        return state;
    }

    public static void WriteState(string path, byte[] state) => ReplaceFile(path, state);

    public static void ReadBattery(string path, Span<byte> ram)
    {
        if (ram.IsEmpty)
            return;
        try
        {
            using FileStream file = File.OpenRead(path);
            if (file.Length != ram.Length)
                throw new InvalidDataException("The battery save has an unexpected size.");
            file.ReadExactly(ram);
        }
        catch (FileNotFoundException) { }
        catch (DirectoryNotFoundException) { }
    }

    public static void WriteBattery(string path, ReadOnlySpan<byte> ram)
    {
        if (!ram.IsEmpty)
            ReplaceFile(path, ram);
    }

    public static byte[] ReadRom(string path)
    {
        using FileStream file = File.OpenRead(path);
        if (file.Length is < 16 or > 8 * 1024 * 1024)
            throw new InvalidDataException("The NES image size is outside the supported range.");
        var rom = new byte[(int)file.Length];
        file.ReadExactly(rom);
        if (file.ReadByte() != -1)
            throw new IOException("The ROM changed while it was being read.");
        return rom;
    }

    private static void ReplaceFile(string path, ReadOnlySpan<byte> bytes)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var file = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                file.Write(bytes);
                file.Flush(flushToDisk: true);
            }
            File.Move(temporary, path, overwrite: true);
        }
        finally
        {
            // Preserve the main write error if cleanup also fails.
            try { File.Delete(temporary); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
    }
}
