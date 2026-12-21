using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using HellLauncher.Core;
using HellLauncher.UI;

namespace HellLauncher
{
    public sealed class MainForm : Form
    {
        // --- Zustand ---
        LauncherSettings settings;
        GitHub gh;
        GhRelease latest;
        Manifest manifest;
        GhRun lastRun;
        InstallState state = new InstallState();
        CancellationTokenSource busyCts;
        bool busy, refreshing, closeAfterCancel, cleanedUp;
        internal static bool SelfUpdateEnabled = true;
        string statusText = "";
        Color statusColor = Theme.Muted;

        // --- Oberflaeche ---
        readonly Label lblTitle, lblSub, lblNotesCaption, lblFolder, lblStatus;
        readonly LinkLabel lnkRun, lnkFolder;
        readonly InfoCard cardInstalled, cardLatest;
        readonly RichTextBox txtNotes;
        readonly Panel notesFrame;
        readonly SlimBar bar;
        readonly Button btnMain, btnPlay, btnRefresh, btnVerify, btnOpen, btnGitHub;
        readonly System.Windows.Forms.Timer refreshTimer;

        static string SettingsPath
        {
            get
            {
                return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
                                    "Hell2025Launcher", "settings.json");
            }
        }

        public MainForm()
        {
            // Erst nach dem Anlegen aller Elemente skalieren, sonst bleibt bei 125/150 % alles auf 100 %
            SuspendLayout();
            AutoScaleDimensions = new SizeF(96F, 96F);
            AutoScaleMode = AutoScaleMode.Dpi;
            Text = "Hell 2025 Launcher";
            BackColor = Theme.Bg;
            ForeColor = Theme.Text;
            Font = Theme.Font(9f);
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            ClientSize = new Size(880, 610);
            try { Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch { }

            lblTitle = Theme.Label("HELL 2025", 30f, Theme.Accent, FontStyle.Bold);
            lblTitle.SetBounds(28, 14, 500, 58);
            lblSub = Theme.Label("Dev-Launcher", 9.5f, Theme.Muted);
            lblSub.SetBounds(34, 72, 812, 20);

            cardInstalled = new InfoCard("INSTALLIERT");
            cardInstalled.SetBounds(32, 104, 400, 96);
            cardLatest = new InfoCard("NEUESTER BUILD");
            cardLatest.SetBounds(448, 104, 400, 96);

            lnkRun = new LinkLabel
            {
                AutoSize = false,
                BackColor = Color.Transparent,
                Font = Theme.Font(9.5f),
                LinkBehavior = LinkBehavior.HoverUnderline,
                LinkColor = Theme.Muted,
                ActiveLinkColor = Theme.Text
            };
            lnkRun.SetBounds(32, 210, 816, 22);
            lnkRun.LinkClicked += (s, e) => OpenUrl(lastRun != null ? lastRun.HtmlUrl : gh != null ? gh.ActionsPage : null);

            lblNotesCaption = Theme.Label("ÄNDERUNGEN IM NEUESTEN BUILD", 8f, Theme.Muted, FontStyle.Bold);
            lblNotesCaption.SetBounds(32, 240, 816, 18);

            notesFrame = new Panel { BackColor = Theme.Card, Padding = new Padding(12, 10, 4, 10) };
            notesFrame.SetBounds(32, 262, 816, 170);
            notesFrame.Paint += (s, e) => { using (var p = new Pen(Theme.Border)) e.Graphics.DrawRectangle(p, 0, 0, notesFrame.Width - 1, notesFrame.Height - 1); };
            txtNotes = new RichTextBox
            {
                ReadOnly = true,
                ScrollBars = RichTextBoxScrollBars.Vertical,
                BorderStyle = BorderStyle.None,
                BackColor = Theme.Card,
                ForeColor = Theme.Text,
                Font = Theme.Font(9.5f),
                DetectUrls = false,
                TabStop = false,
                Dock = DockStyle.Fill
            };
            notesFrame.Controls.Add(txtNotes);

            lblFolder = Theme.Label("", 9f, Theme.Muted);
            lblFolder.AutoSize = true;
            lblFolder.MaximumSize = new Size(640, 0);
            lblFolder.Location = new Point(32, 444);
            lnkFolder = new LinkLabel
            {
                Text = "ändern",
                AutoSize = true,
                BackColor = Color.Transparent,
                Font = Theme.Font(9f),
                LinkColor = Theme.Accent,
                ActiveLinkColor = Theme.AccentHover,
                LinkBehavior = LinkBehavior.HoverUnderline
            };
            lnkFolder.Location = new Point(400, 444);
            lnkFolder.LinkClicked += (s, e) => ChangeFolder();

            bar = new SlimBar();
            bar.SetBounds(32, 472, 816, 6);
            lblStatus = Theme.Label("", 9.5f, Theme.Muted);
            lblStatus.SetBounds(32, 484, 816, 22);

            btnMain = Theme.Button("…", true);
            btnMain.SetBounds(628, 530, 220, 52);
            btnMain.Click += async (s, e) => await OnMainClick();

            btnPlay = Theme.Button("Alte Version spielen", false);
            btnPlay.SetBounds(32, 540, 150, 34);
            btnPlay.Click += (s, e) => Play();

            btnRefresh = Theme.Button("Neu prüfen", false);
            btnRefresh.Click += async (s, e) => await RefreshAsync(true);
            btnVerify = Theme.Button("Dateien prüfen", false);
            btnVerify.Click += async (s, e) => await InstallAsync(true);
            btnOpen = Theme.Button("Ordner öffnen", false);
            btnOpen.Click += (s, e) => { if (settings != null && settings.InstallDir != null && Directory.Exists(settings.InstallDir)) OpenUrl(settings.InstallDir); };
            btnGitHub = Theme.Button("GitHub", false);
            btnGitHub.Click += (s, e) => OpenUrl(gh != null ? gh.ReleasesPage : null);

            Controls.AddRange(new Control[] { lblTitle, lblSub, cardInstalled, cardLatest, lnkRun, lblNotesCaption, notesFrame,
                lblFolder, lnkFolder, bar, lblStatus, btnMain, btnPlay, btnRefresh, btnVerify, btnOpen, btnGitHub });

            refreshTimer = new System.Windows.Forms.Timer { Interval = 3 * 60 * 1000 };
            refreshTimer.Tick += async (s, e) => await RefreshAsync(false);

            Load += async (s, e) => await OnLoadAsync();
            FormClosing += OnClosing;
            ResumeLayout(false);
            PerformLayout();
        }

        // ------------------------------------------------------------------ Start

        async Task OnLoadAsync()
        {
            settings = Json.Load<LauncherSettings>(SettingsPath) ?? new LauncherSettings();
            gh = new GitHub(string.IsNullOrEmpty(settings.Repo) ? BuildInfo.DefaultRepo : settings.Repo);
            lblSub.Text = "Dev-Launcher  ·  github.com/" + gh.Repo + (BuildInfo.LauncherVersion == "dev" ? "  ·  dev" : "");
            LoadLocalState();
            Render();
            await RefreshAsync(true);
            refreshTimer.Start();
        }

        void SaveSettings()
        {
            try { Json.Save(SettingsPath, settings); } catch { }
        }

        Installer CurrentInstaller
        {
            get { return settings == null || string.IsNullOrEmpty(settings.InstallDir) ? null : new Installer(settings.InstallDir); }
        }

        void LoadLocalState()
        {
            var inst = CurrentInstaller;
            state = inst != null ? inst.LoadState() : new InstallState();
            state.Normalize();
        }

        bool Installed
        {
            get { var inst = CurrentInstaller; return inst != null && inst.IsGameInstalled(state); }
        }

        bool UpdateAvailable
        {
            get { return latest != null && manifest != null && state.Tag != latest.Tag; }
        }

        // ------------------------------------------------------------------ GitHub abfragen

        async Task RefreshAsync(bool showStatus)
        {
            if (busy || refreshing || gh == null) return;
            refreshing = true;
            if (showStatus) SetStatus("Suche nach neuen Builds …", Theme.Muted);
            try
            {
                using (var timeout = new CancellationTokenSource(60 * 1000))
                {
                    var rel = await gh.GetLatestReleaseAsync(timeout.Token);
                    if (rel != null && (manifest == null || latest == null || latest.Tag != rel.Tag))
                        manifest = await gh.GetManifestAsync(rel, timeout.Token);
                    if (rel == null) manifest = null;
                    latest = rel;

                    try { lastRun = await gh.GetLatestBuildRunAsync(timeout.Token); }
                    catch { lastRun = null; }
                }

                // 2 Anfragen alle 3 min = 40 pro Stunde. GitHub erlaubt ohne Anmeldung 60.
                refreshTimer.Interval = 3 * 60 * 1000;
                CleanupOldLauncher(); // erst wenn dieser Launcher nachweislich laeuft

                if (latest != null && manifest != null && await TrySelfUpdateAsync()) return;

                if (latest == null) SetStatus("Es gibt noch keinen fertigen Build. Der erste wird gerade auf GitHub gebaut.", Theme.Amber);
                else if (showStatus || statusColor != Theme.Red) SetStatus("", Theme.Muted);
            }
            catch (OperationCanceledException)
            {
                SetStatus("GitHub antwortet nicht. Bitte Internetverbindung prüfen.", Theme.Red);
            }
            catch (LauncherException ex)
            {
                SetStatus(ex.Message, Theme.Red);
                refreshTimer.Interval = 15 * 60 * 1000; // Limit erreicht: nicht weiter anklopfen
            }
            catch (Exception ex)
            {
                SetStatus("Keine Verbindung zu GitHub: " + ex.Message, Theme.Red);
            }
            finally
            {
                refreshing = false;
            }
            Render();
        }

        // ------------------------------------------------------------------ Anzeige

        void Render()
        {
            var inst = CurrentInstaller;

            if (inst == null || !state.IsInstalled)
                cardInstalled.Set("Nicht installiert", inst == null ? "Noch kein Spielordner gewählt" : "Ordner: " + inst.InstallDir, Theme.Muted);
            else
                cardInstalled.Set("Build #" + state.Build,
                    Format.Date(state.InstalledAt) + "  ·  " + Format.Short(state.Commit) + (UpdateAvailable ? "  ·  veraltet" : "  ·  aktuell"),
                    UpdateAvailable ? Theme.Amber : Theme.Green);

            if (latest == null || manifest == null)
                cardLatest.Set("–", "Noch nichts auf GitHub", Theme.Muted);
            else
                cardLatest.Set("Build #" + manifest.Build,
                    Format.Date(latest.PublishedAt) + "  ·  " + Format.Short(manifest.Commit) + "  ·  " + Format.Bytes(manifest.TotalBytes) + " Assets");

            var notes = latest != null ? latest.Body : state.Notes;
            if (string.IsNullOrEmpty(notes))
                notes = latest == null ? "Sobald der erste Build auf GitHub fertig ist, stehen hier die Änderungen (Commit-Nachrichten)." : "";
            txtNotes.Text = notes.Replace("\r\n", "\n").Replace("\n", "\r\n");

            RenderRun();

            lblFolder.Text = inst == null ? "Spielordner: noch nicht gewählt" : "Spielordner: " + inst.InstallDir;
            lnkFolder.Location = new Point(lblFolder.Right + Theme.Px(6), lblFolder.Top);

            if (busy)
            {
                btnMain.Text = "ABBRECHEN";
                btnMain.Enabled = true;
            }
            else if (!Installed)
            {
                btnMain.Text = latest == null || manifest == null ? "WARTE AUF BUILD" : state.IsInstalled ? "REPARIEREN" : "INSTALLIEREN";
                btnMain.Enabled = latest != null && manifest != null;
            }
            else if (state.Incomplete)
            {
                btnMain.Text = "FORTSETZEN";
                btnMain.Enabled = latest != null && manifest != null;
            }
            else if (UpdateAvailable)
            {
                btnMain.Text = "AKTUALISIEREN";
                btnMain.Enabled = true;
            }
            else
            {
                btnMain.Text = "SPIELEN";
                btnMain.Enabled = true;
            }

            btnMain.BackColor = btnMain.Enabled ? Theme.Accent : Theme.Border;
            btnMain.ForeColor = btnMain.Enabled ? Theme.Text : Theme.Muted;

            bool showPlay = !busy && Installed && UpdateAvailable && !state.Incomplete;
            btnPlay.Visible = showPlay;
            // Platz links vom Hauptbutton: 32 .. 620
            int x = showPlay ? 32 + 150 + 6 : 32;
            int bw = showPlay ? 100 : 108, gap = showPlay ? 6 : 8;
            foreach (var b in new[] { btnRefresh, btnVerify, btnOpen, btnGitHub })
            {
                b.SetBounds(Theme.Px(x), Theme.Px(540), Theme.Px(bw), Theme.Px(34));
                x += bw + gap;
            }
            btnRefresh.Enabled = !busy;
            btnVerify.Enabled = !busy && state.IsInstalled && latest != null && manifest != null;
            btnOpen.Enabled = inst != null && Directory.Exists(inst.InstallDir);
            lnkFolder.Enabled = !busy;

            lblStatus.Text = statusText;
            lblStatus.ForeColor = statusColor;
        }

        void RenderRun()
        {
            if (lastRun == null)
            {
                lnkRun.Text = "";
                return;
            }
            int latestBuild = manifest != null ? manifest.Build : 0;
            if (lastRun.IsRunning)
            {
                string since = "";
                DateTime started;
                if (DateTime.TryParse(lastRun.CreatedAt, System.Globalization.CultureInfo.InvariantCulture,
                        System.Globalization.DateTimeStyles.AdjustToUniversal | System.Globalization.DateTimeStyles.AssumeUniversal, out started))
                    since = " (seit " + Math.Max(0, (int)(DateTime.UtcNow - started).TotalMinutes) + " min)";
                lnkRun.Text = "●  Build #" + lastRun.RunNumber + " wird gerade auf GitHub kompiliert" + since + "  –  " + Trim(lastRun.Title, 60);
                lnkRun.LinkColor = Theme.Amber;
            }
            else if (lastRun.Conclusion == "failure" && lastRun.RunNumber > latestBuild)
            {
                lnkRun.Text = "✖  Build #" + lastRun.RunNumber + " ist fehlgeschlagen  –  Klick für das Fehler-Log";
                lnkRun.LinkColor = Theme.Red;
            }
            else if (lastRun.Conclusion == "success")
            {
                lnkRun.Text = "✔  Letzter Build #" + lastRun.RunNumber + " erfolgreich  –  " + Trim(lastRun.Title, 70);
                lnkRun.LinkColor = Theme.Muted;
            }
            else
            {
                lnkRun.Text = "Letzter Build #" + lastRun.RunNumber + ": " + (lastRun.Conclusion ?? lastRun.Status);
                lnkRun.LinkColor = Theme.Muted;
            }
        }

        static string Trim(string s, int max)
        {
            if (string.IsNullOrEmpty(s)) return "";
            s = s.Split('\n')[0].Trim();
            return s.Length > max ? s.Substring(0, max - 1) + "…" : s;
        }

        void SetStatus(string text, Color color)
        {
            statusText = text;
            statusColor = color;
            lblStatus.Text = text;
            lblStatus.ForeColor = color;
        }

        void ShowProgress(ProgressInfo p)
        {
            if (!busy) return;
            double frac = p.BytesTotal > 0 ? p.BytesDone / (double)p.BytesTotal : 0;
            bar.Value = frac;
            string eta = p.BytesPerSecond > 1 ? Format.Duration((p.BytesTotal - p.BytesDone) / p.BytesPerSecond) : "";
            string text;
            if (p.PausedSeconds > 0)
                text = string.Format("GitHub bremst gerade, weiter in {0} s  ·  {1} / {2} Dateien", p.PausedSeconds, Format.Number(p.FilesDone), Format.Number(p.FilesTotal));
            else if (p.Phase == "Pruefen")
                text = string.Format("Prüfe Dateien: {0} / {1}", Format.Number(p.FilesDone), Format.Number(p.FilesTotal));
            else if (p.Phase == "Assets")
                text = string.Format("Lade Assets: {0} / {1} Dateien  ·  {2} / {3}  ·  {4}/s{5}",
                    Format.Number(p.FilesDone), Format.Number(p.FilesTotal), Format.Bytes(p.BytesDone), Format.Bytes(p.BytesTotal),
                    Format.Bytes((long)p.BytesPerSecond), eta != "" ? "  ·  noch ca. " + eta : "");
            else if (p.Phase == "Entpacken")
                text = "Entpacke Spieldateien …";
            else
                text = string.Format("Lade Spieldateien: {0} / {1}", Format.Bytes(p.BytesDone), Format.Bytes(p.BytesTotal));
            SetStatus(text, Theme.Text);
        }

        // ------------------------------------------------------------------ Aktionen

        async Task OnMainClick()
        {
            if (busy)
            {
                if (busyCts != null) busyCts.Cancel();
                return;
            }
            if (!Installed || UpdateAvailable || state.Incomplete) await InstallAsync(false);
            else Play();
        }

        async Task InstallAsync(bool verify)
        {
            if (busy) return;
            if (latest == null || manifest == null)
            {
                await RefreshAsync(true);
                if (latest == null || manifest == null) return;
            }
            if (CurrentInstaller == null && !ChooseFolder()) return;
            if (GameRunning())
            {
                MessageBox.Show(this, "Bitte schließe zuerst das Spiel.", Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
                return;
            }

            var inst = CurrentInstaller;
            var plan = inst.ComputePlan(latest, manifest, state, false);
            if (!state.IsInstalled && plan.DownloadBytes > 1L << 30)
            {
                var msg = string.Format("Beim ersten Mal werden {0} Assets ({1} Dateien) heruntergeladen.\n\nZiel: {2}\nFrei: {3}\n\nLos geht's?",
                    Format.Bytes(plan.DownloadBytes + plan.BinaryBytes), Format.Number(plan.Download.Count), inst.InstallDir, Format.Bytes(inst.FreeSpace()));
                if (MessageBox.Show(this, msg, Text, MessageBoxButtons.OKCancel, MessageBoxIcon.Information) != DialogResult.OK) return;
            }

            busy = true;
            busyCts = new CancellationTokenSource();
            bar.Value = 0;
            SetStatus(verify ? "Prüfe Dateien …" : "Starte Download …", Theme.Text);
            Render();
            var progress = new Progress<ProgressInfo>(ShowProgress);
            try
            {
                await Task.Run(() => inst.RunAsync(latest, manifest, verify, progress, busyCts.Token));
                LoadLocalState();
                SetStatus("Fertig. Build #" + state.Build + " ist installiert." + BackupHint(inst), Theme.Green);
            }
            catch (OperationCanceledException)
            {
                LoadLocalState();
                SetStatus("Abgebrochen. Beim nächsten Mal geht es an derselben Stelle weiter." + BackupHint(inst), Theme.Amber);
            }
            catch (Exception ex)
            {
                LoadLocalState();
                SetStatus("Fehler: " + ex.Message, Theme.Red);
            }
            finally
            {
                busy = false;
                busyCts = null;
                bar.Value = 0;
                Render();
                if (closeAfterCancel) Close();
            }
        }

        static string BackupHint(Installer inst)
        {
            return inst.BackupCount == 0 ? "" : "  " + inst.BackupCount + " geänderte Datei(en) von dir gesichert in .launcher\\backup.";
        }

        void Play()
        {
            var inst = CurrentInstaller;
            if (inst == null || !File.Exists(inst.GameExePath)) return;
            try
            {
                Process.Start(new ProcessStartInfo(inst.GameExePath)
                {
                    WorkingDirectory = inst.InstallDir,
                    UseShellExecute = true
                });
                SetStatus("Spiel gestartet (Build #" + state.Build + "). Der erste Start kann etwas dauern.", Theme.Green);
            }
            catch (Exception ex)
            {
                SetStatus("Konnte das Spiel nicht starten: " + ex.Message, Theme.Red);
            }
        }

        static bool GameRunning()
        {
            try { return Process.GetProcessesByName(Installer.GameProcessName).Length > 0; }
            catch { return false; }
        }

        bool ChooseFolder()
        {
            var exeDir = Path.GetDirectoryName(Application.ExecutablePath);
            using (var dlg = new FolderBrowserDialog
            {
                Description = "Wohin soll Hell 2025 installiert werden? (braucht ca. " +
                              (manifest != null ? Format.Bytes(manifest.TotalBytes) : "11 GB") + ")\n" +
                              "Es wird automatisch ein Unterordner \"Hell2025\" angelegt.",
                ShowNewFolderButton = true,
                SelectedPath = exeDir
            })
            {
                if (dlg.ShowDialog(this) != DialogResult.OK) return false;
                var chosen = dlg.SelectedPath;
                bool isInstall = File.Exists(Path.Combine(chosen, ".launcher", "state.json"));
                if (!isInstall && !string.Equals(Path.GetFileName(chosen.TrimEnd('\\', '/')), "Hell2025", StringComparison.OrdinalIgnoreCase))
                    chosen = Path.Combine(chosen, "Hell2025");
                settings.InstallDir = chosen;
                SaveSettings();
                LoadLocalState();
                Render();
                return true;
            }
        }

        void ChangeFolder()
        {
            if (busy) return;
            if (state.IsInstalled &&
                MessageBox.Show(this, "Das Spiel ist schon in\n" + settings.InstallDir + "\ninstalliert.\n\n" +
                    "Wenn du einen anderen Ordner wählst, wird dort neu installiert. Die alten Dateien bleiben liegen und können von Hand gelöscht werden.",
                    Text, MessageBoxButtons.OKCancel, MessageBoxIcon.Question) != DialogResult.OK)
                return;
            ChooseFolder();
        }

        // ------------------------------------------------------------------ Launcher aktualisiert sich selbst

        async Task<bool> TrySelfUpdateAsync()
        {
            if (!SelfUpdateEnabled || BuildInfo.LauncherVersion == "dev") return false;
            if (string.IsNullOrEmpty(manifest.Launcher) || manifest.Launcher == BuildInfo.LauncherVersion) return false;
            if (settings.LastSelfUpdateTo == manifest.Launcher) return false; // nicht in einer Schleife landen
            var asset = latest.FindAsset(Installer.LauncherName);
            if (asset == null) return false;

            var exe = Application.ExecutablePath;
            var newPath = exe + ".new";
            var oldPath = exe + ".old";
            try
            {
                SetStatus("Neue Launcher-Version wird geladen …", Theme.Text);
                await Installer.DownloadPlainAsync(asset, newPath, null, CancellationToken.None);
                if (busy) { File.Delete(newPath); return false; } // inzwischen wurde eine Installation gestartet
                if (File.Exists(oldPath)) File.Delete(oldPath);
                File.Move(exe, oldPath);   // eine laufende exe darf man umbenennen
                File.Move(newPath, exe);
                settings.LastSelfUpdateTo = manifest.Launcher;
                SaveSettings();
                Process.Start(new ProcessStartInfo(exe) { UseShellExecute = true });
                closeAfterCancel = false;
                Close();
                return true;
            }
            catch
            {
                try { if (!File.Exists(exe) && File.Exists(oldPath)) File.Move(oldPath, exe); } catch { }
                try { if (File.Exists(newPath)) File.Delete(newPath); } catch { }
                return false;
            }
        }

        void CleanupOldLauncher()
        {
            if (cleanedUp) return;
            cleanedUp = true;
            try { File.Delete(Application.ExecutablePath + ".old"); } catch { }
        }

        // ------------------------------------------------------------------ Sonstiges

        void OnClosing(object sender, FormClosingEventArgs e)
        {
            if (!busy) return;
            var r = MessageBox.Show(this, "Der Download läuft noch. Abbrechen und schließen?\n(Beim nächsten Start geht es an derselben Stelle weiter.)",
                Text, MessageBoxButtons.YesNo, MessageBoxIcon.Question);
            if (r != DialogResult.Yes)
            {
                e.Cancel = true;
            }
            else if (busy && busyCts != null)
            {
                // Erst sauber abbrechen, das Fenster schliesst sich danach selbst
                e.Cancel = true;
                closeAfterCancel = true;
                busyCts.Cancel();
            }
        }

        static void OpenUrl(string target)
        {
            if (string.IsNullOrEmpty(target)) return;
            try { Process.Start(new ProcessStartInfo(target) { UseShellExecute = true }); } catch { }
        }
    }
}
