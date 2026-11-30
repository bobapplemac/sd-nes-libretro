namespace SDNES.Runner;

internal sealed class CartridgeSession(CoreSession core, Storage storage)
{
    private string? romId;

    public bool CanSaveState => romId is not null && core.StateSize > 0;
    public bool HasSaveState => CanSaveState && File.Exists(storage.StatePath(romId!));

    public void Load(byte[] rom, Action onPreviousGameUnloaded)
    {
        Save();
        core.Unload();
        romId = null;
        onPreviousGameUnloaded();
        core.Load(rom);
        try
        {
            string id = Storage.RomId(rom);
            Storage.ReadBattery(storage.BatteryPath(id), core.BatteryRam());
            romId = id;
        }
        catch
        {
            core.Unload();
            throw;
        }
    }

    public void Save()
    {
        if (romId is not null && core.Loaded)
            Storage.WriteBattery(storage.BatteryPath(romId), core.BatteryRam());
    }

    public void SaveState()
    {
        if (romId is null)
            throw new InvalidOperationException("Open a ROM to save its state.");
        Storage.WriteState(storage.StatePath(romId), core.CaptureState());
    }

    public void LoadState()
    {
        if (romId is null)
            throw new InvalidOperationException("Open a ROM to load its state.");
        core.RestoreState(Storage.ReadState(storage.StatePath(romId), core.StateSize));
    }
}
