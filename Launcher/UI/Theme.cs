using System.Drawing;
using System.Windows.Forms;

namespace HellLauncher.UI
{
    internal static class Theme
    {
        public static readonly Color Bg = Color.FromArgb(14, 14, 16);
        public static readonly Color Card = Color.FromArgb(23, 23, 27);
        public static readonly Color Border = Color.FromArgb(40, 40, 46);
        public static readonly Color Text = Color.FromArgb(232, 230, 227);
        public static readonly Color Muted = Color.FromArgb(138, 138, 147);
        public static readonly Color Accent = Color.FromArgb(200, 16, 46);
        public static readonly Color AccentHover = Color.FromArgb(226, 30, 62);
        public static readonly Color Amber = Color.FromArgb(230, 165, 50);
        public static readonly Color Green = Color.FromArgb(70, 190, 100);
        public static readonly Color Red = Color.FromArgb(240, 80, 80);

        // Pixelwerte auf die Windows-Skalierung (125 %, 150 % ...) umrechnen
        static readonly float Scale = GetScale();

        static float GetScale()
        {
            using (var g = Graphics.FromHwnd(System.IntPtr.Zero)) return g.DpiX / 96f;
        }

        public static int Px(int v)
        {
            return (int)System.Math.Round(v * Scale);
        }

        public static Font Font(float size, FontStyle style = FontStyle.Regular)
        {
            return new Font("Segoe UI", size, style, GraphicsUnit.Point);
        }

        public static Button Button(string text, bool primary)
        {
            var b = new Button
            {
                Text = text,
                FlatStyle = FlatStyle.Flat,
                BackColor = primary ? Accent : Card,
                ForeColor = Text,
                Font = primary ? Font(13f, FontStyle.Bold) : Font(9f),
                Cursor = Cursors.Hand,
                UseVisualStyleBackColor = false,
                TabStop = true
            };
            b.FlatAppearance.BorderSize = primary ? 0 : 1;
            b.FlatAppearance.BorderColor = Border;
            b.FlatAppearance.MouseOverBackColor = primary ? AccentHover : Border;
            b.FlatAppearance.MouseDownBackColor = primary ? Accent : Border;
            return b;
        }

        public static Label Label(string text, float size, Color color, FontStyle style = FontStyle.Regular)
        {
            return new Label
            {
                Text = text,
                AutoSize = false,
                ForeColor = color,
                BackColor = System.Drawing.Color.Transparent,
                Font = Font(size, style),
                AutoEllipsis = true
            };
        }
    }

    // Schmaler Fortschrittsbalken im dunklen Stil
    internal sealed class SlimBar : Control
    {
        double value;

        public SlimBar()
        {
            SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.UserPaint | ControlStyles.ResizeRedraw, true);
            BackColor = Theme.Card;
        }

        public double Value
        {
            get { return value; }
            set
            {
                var v = value < 0 ? 0 : value > 1 ? 1 : value;
                if (System.Math.Abs(v - this.value) < 0.0005) return;
                this.value = v;
                Invalidate();
            }
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            e.Graphics.Clear(Theme.Card);
            int w = (int)(Width * value);
            if (w > 0)
                using (var br = new SolidBrush(Theme.Accent))
                    e.Graphics.FillRectangle(br, 0, 0, w, Height);
        }
    }

    // Karte mit Ueberschrift, grossem Wert und Detailzeile
    internal sealed class InfoCard : Panel
    {
        readonly Label caption, value, detail;

        public InfoCard(string captionText)
        {
            // Erst die Labels anlegen: BackColor/Controls.Add loesen schon ein Layout aus
            caption = Theme.Label(captionText, 8f, Theme.Muted, FontStyle.Bold);
            value = Theme.Label("–", 16f, Theme.Text, FontStyle.Bold);
            detail = Theme.Label("", 9f, Theme.Muted);
            BackColor = Theme.Card;
            SetStyle(ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
            Controls.Add(caption);
            Controls.Add(value);
            Controls.Add(detail);
        }

        protected override void OnLayout(LayoutEventArgs e)
        {
            base.OnLayout(e);
            if (caption == null) return;
            int x = Theme.Px(16), w = Width - 2 * x;
            caption.SetBounds(x, Theme.Px(12), w, Theme.Px(18));
            value.SetBounds(x, Theme.Px(32), w, Theme.Px(32));
            detail.SetBounds(x, Theme.Px(66), w, Theme.Px(20));
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            using (var p = new Pen(Theme.Border))
                e.Graphics.DrawRectangle(p, 0, 0, Width - 1, Height - 1);
        }

        public void Set(string valueText, string detailText, Color? valueColor = null)
        {
            value.Text = valueText;
            value.ForeColor = valueColor ?? Theme.Text;
            detail.Text = detailText;
        }
    }
}
