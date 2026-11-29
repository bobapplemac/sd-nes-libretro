using System.Drawing.Drawing2D;
using System.Drawing.Imaging;

namespace SDNES.Runner;

internal sealed class GameViewport : Control
{
    private const int FrameWidth = 256;
    private const int FrameHeight = 240;
    private readonly Bitmap frame = new(FrameWidth, FrameHeight, PixelFormat.Format32bppRgb);
    private bool hasFrame;

    public GameViewport()
    {
        Dock = DockStyle.Fill;
        BackColor = Color.Black;
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint |
                 ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw |
                 ControlStyles.Selectable, true);
        MouseDown += (_, _) => Focus();
    }

    private bool integerScale = true;
    private bool correctAspect = true;

    public void SetScaling(bool integer, bool correct)
    {
        integerScale = integer;
        correctAspect = correct;
        Invalidate();
    }

    public unsafe void CopyFrame(nint pixels, int width, int height, nuint pitch)
    {
        const int rowBytes = FrameWidth * sizeof(uint);
        if (width != FrameWidth || height != FrameHeight || pitch < rowBytes)
            throw new InvalidDataException("Unexpected core video geometry.");
        var bounds = new Rectangle(0, 0, FrameWidth, FrameHeight);
        BitmapData destination = frame.LockBits(bounds, ImageLockMode.WriteOnly, PixelFormat.Format32bppRgb);
        try
        {
            byte* source = (byte*)pixels;
            byte* target = (byte*)destination.Scan0;
            for (int y = 0; y < FrameHeight; ++y)
                Buffer.MemoryCopy(source + checked((nint)pitch) * y, target + destination.Stride * y,
                                  rowBytes, rowBytes);
        }
        finally { frame.UnlockBits(destination); }
        hasFrame = true;
    }

    public void ClearFrame()
    {
        hasFrame = false;
        Invalidate();
    }

    protected override bool IsInputKey(Keys keyData) => (keyData & Keys.KeyCode) switch
    {
        Keys.Up or Keys.Down or Keys.Left or Keys.Right or Keys.Enter => true,
        _ => base.IsInputKey(keyData)
    };

    protected override void OnPaint(PaintEventArgs args)
    {
        if (!hasFrame || ClientSize.Width == 0 || ClientSize.Height == 0)
            return;
        int displayWidth = correctAspect ? 320 : FrameWidth;
        double scale = Math.Min(ClientSize.Width / (double)displayWidth, ClientSize.Height / (double)FrameHeight);
        if (integerScale && scale >= 1)
            scale = Math.Floor(scale);
        int width = (int)Math.Round(displayWidth * scale);
        int height = (int)Math.Round(FrameHeight * scale);
        var destination = new Rectangle((ClientSize.Width - width) / 2, (ClientSize.Height - height) / 2, width, height);
        args.Graphics.InterpolationMode = InterpolationMode.NearestNeighbor;
        args.Graphics.PixelOffsetMode = PixelOffsetMode.Half;
        args.Graphics.DrawImage(frame, destination, 0, 0, FrameWidth, FrameHeight, GraphicsUnit.Pixel);
        base.OnPaint(args);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
            frame.Dispose();
        base.Dispose(disposing);
    }
}
