namespace SDNES.Runner;

internal sealed class CartridgeSession(CoreSession core, Storage storage)
{
    private string? batteryFile;

    public void Load(byte[] rom, Action onPreviousGameUnloaded)
    {
        Save();
        core.Unload();
        batteryFile = null;
        onPreviousGameUnloaded();
        core.Load(rom);
        try
        {
            string path = storage.BatteryPath(rom);
            Storage.ReadBattery(path, core.BatteryRam());
            batteryFile = path;
        }
        catch
        {
            core.Unload();
            throw;
        }
    }

    public void Save()
    {
        if (batteryFile is not null && core.Loaded)
            Storage.WriteBattery(batteryFile, core.BatteryRam());
    }
}
