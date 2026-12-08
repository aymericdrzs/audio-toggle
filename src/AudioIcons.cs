// Outil de build uniquement : dessine les icônes (PNG par état/taille + .ico de l'exe).
// Il n'est pas embarqué dans AudioToggle.exe, qui n'utilise donc pas GDI+ à l'exécution.
// Forme : spk = haut-parleurs, hp = casque, tv = écran ; chiffre = position dans le cycle (couleur).
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;

static class IconMaker
{
    static readonly int[] TraySizes = { 16, 20, 24, 32, 40, 48, 64 };
    static readonly Color[][] Slots = {
        new[] { Color.FromArgb(40, 150, 255), Color.FromArgb(0, 95, 200) },   // 1re sortie : bleu
        new[] { Color.FromArgb(255, 190, 40), Color.FromArgb(240, 110, 20) }, // 2e sortie : orange
        new[] { Color.FromArgb(70, 200, 150), Color.FromArgb(20, 140, 100) }, // autres : vert
    };

    static void Main(string[] args)
    {
        string dir = args[0];
        Directory.CreateDirectory(dir);
        foreach (int s in TraySizes)
        {
            foreach (string g in new[] { "spk", "hp", "tv" })
                for (int slot = 0; slot < 3; slot++)
                    Save(Draw(s, g, slot), Path.Combine(dir, g + slot + "_" + s + ".png"));
            Save(Draw(s, "spk", -1), Path.Combine(dir, "na_" + s + ".png"));
        }
        MakeIco(Path.Combine(dir, "AudioToggle.ico"));
    }

    static void Save(Bitmap b, string path) { using (b) b.Save(path, ImageFormat.Png); }

    static Bitmap Draw(int size, string glyph, int slot)
    {
        var bmp = new Bitmap(size, size, PixelFormat.Format32bppArgb);
        using (var g = Graphics.FromImage(bmp))
        {
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.Clear(Color.Transparent);
            float S = size;
            var rect = new RectangleF(S * 0.03f, S * 0.03f, S * 0.94f, S * 0.94f);
            using (var path = RoundRect(rect, S * 0.2f))
            {
                if (slot >= 0)
                    using (var br = new LinearGradientBrush(rect, Slots[slot][0], Slots[slot][1], LinearGradientMode.Vertical))
                        g.FillPath(br, path);
                else
                    using (var br = new SolidBrush(Color.FromArgb(90, 90, 90)))
                        g.FillPath(br, path);
            }

            Color fg = slot == 1 ? Color.FromArgb(45, 22, 0) : Color.White;
            float w = Math.Max(1.2f, S * 0.085f);
            using (var br = new SolidBrush(fg))
            using (var pen = new Pen(fg, w))
            {
                pen.StartCap = pen.EndCap = LineCap.Round;
                if (glyph == "spk")
                {
                    g.FillRectangle(br, S * 0.17f, S * 0.38f, S * 0.14f, S * 0.24f);
                    g.FillPolygon(br, new[] { P(S, .29f, .38f), P(S, .50f, .20f), P(S, .50f, .80f), P(S, .29f, .62f) });
                    g.DrawArc(pen, S * 0.42f, S * 0.36f, S * 0.28f, S * 0.28f, -50, 100);
                    g.DrawArc(pen, S * 0.36f, S * 0.24f, S * 0.48f, S * 0.52f, -50, 100);
                }
                else if (glyph == "hp")
                {
                    g.DrawArc(pen, S * 0.20f, S * 0.18f, S * 0.60f, S * 0.66f, 180, 180);
                    using (var p1 = RoundRect(new RectangleF(S * 0.15f, S * 0.50f, S * 0.18f, S * 0.32f), S * 0.06f)) g.FillPath(br, p1);
                    using (var p2 = RoundRect(new RectangleF(S * 0.67f, S * 0.50f, S * 0.18f, S * 0.32f), S * 0.06f)) g.FillPath(br, p2);
                }
                else // tv
                {
                    pen.StartCap = pen.EndCap = LineCap.Flat;
                    g.DrawRectangle(pen, S * 0.18f, S * 0.24f, S * 0.64f, S * 0.42f);
                    g.FillRectangle(br, S * 0.46f, S * 0.66f, S * 0.08f, S * 0.10f);
                    g.FillRectangle(br, S * 0.32f, S * 0.75f, S * 0.36f, Math.Max(1f, S * 0.07f));
                }
            }
            if (slot < 0)
                using (var pen = new Pen(Color.FromArgb(235, 60, 60), Math.Max(1.5f, S * 0.1f)))
                    g.DrawLine(pen, S * 0.15f, S * 0.85f, S * 0.85f, S * 0.15f);
        }
        return bmp;
    }

    static PointF P(float S, float x, float y) { return new PointF(S * x, S * y); }

    static GraphicsPath RoundRect(RectangleF r, float rad)
    {
        var p = new GraphicsPath();
        float d = Math.Min(rad * 2, Math.Min(r.Width, r.Height));
        p.AddArc(r.X, r.Y, d, d, 180, 90);
        p.AddArc(r.Right - d, r.Y, d, d, 270, 90);
        p.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
        p.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
        p.CloseFigure();
        return p;
    }

    static void MakeIco(string path)
    {
        int[] sizes = { 16, 24, 32, 48, 64, 256 };
        var pngs = new List<byte[]>();
        foreach (int s in sizes)
            using (var bmp = Draw(s, "spk", 0))
            using (var ms = new MemoryStream())
            {
                bmp.Save(ms, ImageFormat.Png);
                pngs.Add(ms.ToArray());
            }
        using (var w = new BinaryWriter(File.Create(path)))
        {
            w.Write((short)0); w.Write((short)1); w.Write((short)sizes.Length);
            int offset = 6 + 16 * sizes.Length;
            for (int i = 0; i < sizes.Length; i++)
            {
                byte b = (byte)(sizes[i] >= 256 ? 0 : sizes[i]);
                w.Write(b); w.Write(b); w.Write((byte)0); w.Write((byte)0);
                w.Write((short)1); w.Write((short)32);
                w.Write(pngs[i].Length); w.Write(offset);
                offset += pngs[i].Length;
            }
            foreach (var b in pngs) w.Write(b);
        }
    }
}
