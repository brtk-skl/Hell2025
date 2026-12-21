using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;

namespace HellLauncher.Core
{
    // Installiert/aktualisiert das Spiel in einem Ordner:
    //   <Ordner>\Hell2025.exe + DLLs   (aus Hell2025-win64.zip im Release)
    //   <Ordner>\res\...              (einzeln von GitHub, nur was sich geaendert hat)
    //   <Ordner>\.launcher\state.json (was installiert ist)
    public sealed class Installer
    {
        public const string GameZipName = "Hell2025-win64.zip";
        public const string ManifestName = "manifest.json";
        public const string LauncherName = "Hell2025Launcher.exe";
        public const string GameExe = "Hell2025.exe";
        public const string GameProcessName = "Hell2025";

        public readonly string InstallDir;
        public int Parallel = 6;
        public Func<ManifestFile, bool> Filter; // nur fuer Tests
        public string RawBase = "https://raw.githubusercontent.com/";

        // Vom Nutzer im Spiel/Editor geaenderte Dateien, die ein Update ersetzt hat, liegen als Kopie hier
        public int BackupCount;
        public string BackupDir;
        long pauseUntilTicks; // gemeinsame Pause aller Downloads, wenn GitHub bremst

        // Hier speichern Editor und Debug-Menues des Spiels
        static readonly Regex UserEditable = new Regex("^res/(maps|houses|config|ragdolls|bone_masks)/", RegexOptions.IgnoreCase);
        // Diese Dateien erzeugt das Spiel selbst neu, ihr Inhalt weicht also regulaer ab
        static readonly Regex RebuiltByGame = new Regex("\\.(model|skinnedmodel|bvh)$", RegexOptions.IgnoreCase);

        public Installer(string installDir)
        {
            InstallDir = Path.GetFullPath(installDir);
        }

        string MetaDir { get { return Path.Combine(InstallDir, ".launcher"); } }
        string StatePath { get { return Path.Combine(MetaDir, "state.json"); } }
        public string GameExePath { get { return Path.Combine(InstallDir, GameExe); } }

        public InstallState LoadState()
        {
            var s = Json.Load<InstallState>(StatePath) ?? new InstallState();
            s.Normalize();
            return s;
        }

        void SaveState(InstallState s)
        {
            Json.Save(StatePath, s);
        }

        public bool IsGameInstalled(InstallState s)
        {
            return s.IsInstalled && File.Exists(GameExePath);
        }

        public sealed class Plan
        {
            public readonly List<ManifestFile> Download = new List<ManifestFile>();
            public readonly List<string> Delete = new List<string>();
            public long DownloadBytes;
            public bool NeedBinaries;
            public long BinaryBytes;
        }

        public Plan ComputePlan(GhRelease release, Manifest manifest, InstallState state, bool verify,
                                IProgress<ProgressInfo> progress = null, CancellationToken ct = default(CancellationToken))
        {
            var sw = Stopwatch.StartNew();
            long checkedBytes = 0, lastReport = -1000;
            int checkedFiles = 0;
            var plan = new Plan();
            var wanted = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var f in manifest.Files)
            {
                if (Filter != null && !Filter(f)) continue;
                wanted.Add(f.Path);
                string have;
                bool ok = state.Files.TryGetValue(f.Path, out have) && have == f.Hash;
                if (ok)
                {
                    var fi = new FileInfo(LocalPath(f.Path));
                    if (!fi.Exists) ok = false;
                    else if (verify && !RebuiltByGame.IsMatch(f.Path) && !UserEditable.IsMatch(f.Path))
                    {
                        ct.ThrowIfCancellationRequested();
                        ok = fi.Length == f.Size && GitBlobHash(fi.FullName) == f.Hash;
                    }
                }
                checkedFiles++;
                checkedBytes += f.Size;
                if (verify && sw.ElapsedMilliseconds - lastReport > 300)
                {
                    lastReport = sw.ElapsedMilliseconds;
                    Report(progress, "Pruefen", checkedFiles, manifest.Files.Count, checkedBytes, manifest.TotalBytes, sw);
                }
                if (!ok)
                {
                    plan.Download.Add(f);
                    plan.DownloadBytes += f.Size;
                }
            }
            foreach (var p in state.Files.Keys)
                if (!wanted.Contains(p)) plan.Delete.Add(p);

            plan.NeedBinaries = verify || state.GameTag != release.Tag || !File.Exists(GameExePath);
            if (plan.NeedBinaries)
            {
                var zip = release.FindAsset(GameZipName);
                plan.BinaryBytes = zip != null ? zip.Size : 0;
            }
            return plan;
        }

        public long FreeSpace()
        {
            try { return new DriveInfo(Path.GetPathRoot(InstallDir)).AvailableFreeSpace; }
            catch { return long.MaxValue; }
        }

        public async Task RunAsync(GhRelease release, Manifest manifest, bool verify, IProgress<ProgressInfo> progress, CancellationToken ct)
        {
            Directory.CreateDirectory(InstallDir);
            var state = LoadState();
            var plan = ComputePlan(release, manifest, state, verify, progress, ct);

            long needed = plan.DownloadBytes + plan.BinaryBytes * 3 + 512L * 1024 * 1024;
            long free = FreeSpace();
            if (free < needed)
                throw new LauncherException(string.Format("Zu wenig Speicherplatz: {0} frei, {1} benoetigt.", Format.Bytes(free), Format.Bytes(needed)));

            BackupCount = 0;
            BackupDir = Path.Combine(MetaDir, "backup", DateTime.Now.ToString("yyyyMMdd-HHmmss"));
            if (plan.Download.Count > 0 || plan.Delete.Count > 0 || plan.NeedBinaries)
            {
                state.Incomplete = true;
                SaveState(state);
            }

            // Dateien, die es im neuen Build nicht mehr gibt
            foreach (var p in plan.Delete)
            {
                BackupIfEdited(p, state.Files[p]);
                try { var lp = LocalPath(p); if (File.Exists(lp)) File.Delete(lp); } catch { }
                state.Files.Remove(p);
            }

            // Assets: nur was neu oder geaendert ist
            if (plan.Download.Count > 0)
                await DownloadAssetsAsync(manifest, plan, state, progress, ct).ConfigureAwait(false);

            // Spiel-exe + DLLs
            if (plan.NeedBinaries)
            {
                await InstallBinariesAsync(release, progress, ct).ConfigureAwait(false);
                state.GameTag = release.Tag;
            }

            state.Tag = release.Tag;
            state.Build = manifest.Build;
            state.Commit = manifest.Commit;
            state.Notes = release.Body;
            state.InstalledAt = DateTime.Now.ToString("o");
            state.Incomplete = false;
            SaveState(state);
        }

        async Task DownloadAssetsAsync(Manifest manifest, Plan plan, InstallState state, IProgress<ProgressInfo> progress, CancellationToken outerCt)
        {
            var queue = new ConcurrentQueue<ManifestFile>(plan.Download.OrderByDescending(f => f.Size));
            var gate = new object();
            long bytesDone = 0;
            int filesDone = 0;
            int sinceSave = 0;
            var sw = Stopwatch.StartNew();

            using (var cts = CancellationTokenSource.CreateLinkedTokenSource(outerCt))
            {
                var ct = cts.Token;
                Func<Task> worker = async () =>
                {
                    ManifestFile f;
                    while (queue.TryDequeue(out f))
                    {
                        ct.ThrowIfCancellationRequested();
                        string known;
                        lock (gate) state.Files.TryGetValue(f.Path, out known);
                        try
                        {
                            await DownloadAssetAsync(manifest, f, known, n => Interlocked.Add(ref bytesDone, n), ct).ConfigureAwait(false);
                        }
                        catch (Exception ex) when (!(ex is OperationCanceledException && ct.IsCancellationRequested))
                        {
                            cts.Cancel();
                            throw new LauncherException("Download fehlgeschlagen: " + f.Path + " (" + ex.Message + ")", ex);
                        }
                        lock (gate)
                        {
                            state.Files[f.Path] = f.Hash;
                            filesDone++;
                            if (++sinceSave >= 25) { SaveState(state); sinceSave = 0; }
                        }
                    }
                };

                var workers = Enumerable.Range(0, Math.Max(1, Parallel)).Select(_ => Task.Run(worker)).ToArray();
                var all = Task.WhenAll(workers);
                try
                {
                    while (!all.IsCompleted)
                    {
                        Report(progress, "Assets", filesDone, plan.Download.Count, Interlocked.Read(ref bytesDone), plan.DownloadBytes, sw);
                        await Task.WhenAny(all, Task.Delay(300)).ConfigureAwait(false);
                    }
                    Report(progress, "Assets", filesDone, plan.Download.Count, Interlocked.Read(ref bytesDone), plan.DownloadBytes, sw);
                    try
                    {
                        await all.ConfigureAwait(false);
                    }
                    catch
                    {
                        // Den eigentlichen Fehler melden, nicht die Folge-Abbrueche der anderen Downloads
                        var real = workers.Where(w => w.IsFaulted).Select(w => w.Exception.InnerException)
                                          .FirstOrDefault(e => e is LauncherException);
                        if (real != null && !outerCt.IsCancellationRequested) throw real;
                        throw;
                    }
                }
                finally
                {
                    lock (gate) SaveState(state);
                }
            }
        }

        void Report(IProgress<ProgressInfo> progress, string phase, int filesDone, int filesTotal, long bytesDone, long bytesTotal, Stopwatch sw)
        {
            if (progress == null) return;
            double secs = Math.Max(0.5, sw.Elapsed.TotalSeconds);
            progress.Report(new ProgressInfo
            {
                Phase = phase,
                FilesDone = filesDone,
                FilesTotal = filesTotal,
                BytesDone = bytesDone,
                BytesTotal = bytesTotal,
                BytesPerSecond = bytesDone / secs,
                PausedSeconds = (int)Math.Max(0, (Interlocked.Read(ref pauseUntilTicks) - DateTime.UtcNow.Ticks) / TimeSpan.TicksPerSecond)
            });
        }

        public string RawUrl(Manifest m, string relPath)
        {
            var full = (m.Root ?? "") + relPath;
            var parts = full.Split('/').Select(Uri.EscapeDataString);
            return RawBase + m.Repo + "/" + m.Commit + "/" + string.Join("/", parts);
        }

        public string LocalPath(string relPath)
        {
            var p = Path.GetFullPath(Path.Combine(InstallDir, relPath.Replace('/', Path.DirectorySeparatorChar)));
            var root = InstallDir.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            if (!p.StartsWith(root, StringComparison.OrdinalIgnoreCase))
                throw new LauncherException("Ungueltiger Pfad im Manifest: " + relPath);
            return p;
        }

        // Kopie anlegen, bevor eine vom Nutzer geaenderte Map/Config ersetzt oder geloescht wird
        void BackupIfEdited(string relPath, string knownHash)
        {
            var p = LocalPath(relPath);
            if (!UserEditable.IsMatch(relPath) || !File.Exists(p) || GitBlobHash(p) == knownHash) return;
            var b = Path.Combine(BackupDir, relPath.Replace('/', Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(b));
            File.Copy(p, b, true);
            Interlocked.Increment(ref BackupCount);
        }

        // Antwort-Kopf holen, hoechstens 60 s lang
        static async Task<HttpResponseMessage> GetHeadersAsync(string url, CancellationToken ct)
        {
            using (var t = CancellationTokenSource.CreateLinkedTokenSource(ct))
            {
                t.CancelAfter(60000);
                return await GitHub.Http.GetAsync(url, HttpCompletionOption.ResponseHeadersRead, t.Token).ConfigureAwait(false);
            }
        }

        // Im .NET Framework bricht ReadAsync ein haengendes Lesen weder per Token noch per Timeout ab.
        // Deshalb schliessen wir die Verbindung selbst: bei Abbruch oder wenn 60 s lang nichts kommt.
        static async Task<int> ReadAsync(HttpResponseMessage resp, Stream src, byte[] buf, CancellationToken ct)
        {
            using (var t = CancellationTokenSource.CreateLinkedTokenSource(ct))
            {
                t.CancelAfter(60000);
                using (t.Token.Register(resp.Dispose))
                {
                    try
                    {
                        return await src.ReadAsync(buf, 0, buf.Length).ConfigureAwait(false);
                    }
                    catch (Exception) when (t.IsCancellationRequested)
                    {
                        ct.ThrowIfCancellationRequested();
                        throw new IOException("Verbindung haengt");
                    }
                }
            }
        }

        async Task DownloadAssetAsync(Manifest m, ManifestFile f, string knownHash, Action<long> onBytes, CancellationToken ct)
        {
            var url = RawUrl(m, f.Path);
            var dest = LocalPath(f.Path);
            Directory.CreateDirectory(Path.GetDirectoryName(dest));
            var tmp = dest + ".part";
            const int maxAttempts = 8;
            var throttled = TimeSpan.Zero;

            // Liegt die richtige Datei schon da (z. B. state.json verloren), nichts laden
            if (File.Exists(dest) && new FileInfo(dest).Length == f.Size && GitBlobHash(dest) == f.Hash)
            {
                onBytes(f.Size);
                return;
            }

            for (int attempt = 1; ; attempt++)
            {
                long added = 0;
                while (DateTime.UtcNow.Ticks < Interlocked.Read(ref pauseUntilTicks))
                    await Task.Delay(500, ct).ConfigureAwait(false);
                try
                {
                    using (var resp = await GetHeadersAsync(url, ct).ConfigureAwait(false))
                    {
                        int code = (int)resp.StatusCode;
                        if (code == 429 || code == 403)
                        {
                            // GitHub bremst: alle Downloads warten gemeinsam, das zaehlt nicht als Fehlversuch
                            var ra = resp.Headers.RetryAfter;
                            var wait = ra != null && ra.Delta.HasValue ? ra.Delta.Value
                                     : ra != null && ra.Date.HasValue ? ra.Date.Value - DateTimeOffset.UtcNow
                                     : TimeSpan.FromSeconds(60);
                            if (wait < TimeSpan.FromSeconds(5)) wait = TimeSpan.FromSeconds(5);
                            throttled += wait;
                            if (throttled > TimeSpan.FromMinutes(75))
                                throw new LauncherException("GitHub bremst die Downloads gerade zu stark. Bitte spaeter weitermachen, es geht an derselben Stelle weiter.");
                            Interlocked.Exchange(ref pauseUntilTicks, (DateTime.UtcNow + wait).Ticks);
                            attempt--;
                            continue;
                        }
                        if (code >= 500) throw new IOException("Server antwortet " + code);
                        resp.EnsureSuccessStatusCode();

                        using (var src = await resp.Content.ReadAsStreamAsync().ConfigureAwait(false))
                        using (var dst = new FileStream(tmp, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 16, true))
                        using (var sha = SHA1.Create())
                        {
                            // Git-Pruefsumme: sha1("blob <groesse>\0" + inhalt)
                            var header = Encoding.ASCII.GetBytes("blob " + f.Size + "\0");
                            sha.TransformBlock(header, 0, header.Length, null, 0);
                            var buf = new byte[1 << 16];
                            long total = 0;
                            int n;
                            while ((n = await ReadAsync(resp, src, buf, ct).ConfigureAwait(false)) > 0)
                            {
                                sha.TransformBlock(buf, 0, n, null, 0);
                                await dst.WriteAsync(buf, 0, n, ct).ConfigureAwait(false);
                                total += n;
                                added += n;
                                onBytes(n);
                            }
                            sha.TransformFinalBlock(new byte[0], 0, 0);
                            if (total != f.Size)
                                throw new IOException("Datei unvollstaendig (" + total + " von " + f.Size + " Bytes)");
                            var hex = ToHex(sha.Hash);
                            if (!string.Equals(hex, f.Hash, StringComparison.OrdinalIgnoreCase))
                                throw new IOException("Pruefsumme stimmt nicht");
                        }
                    }
                    BackupIfEdited(f.Path, knownHash);
                    ReplaceFile(tmp, dest);
                    return;
                }
                catch (OperationCanceledException) when (ct.IsCancellationRequested)
                {
                    onBytes(-added);
                    TryDelete(tmp);
                    throw;
                }
                catch (Exception ex) when (attempt < maxAttempts && !(ex is LauncherException))
                {
                    onBytes(-added);
                    TryDelete(tmp);
                    await Task.Delay(TimeSpan.FromSeconds(Math.Min(30, Math.Pow(2, attempt))), ct).ConfigureAwait(false);
                }
            }
        }

        async Task InstallBinariesAsync(GhRelease release, IProgress<ProgressInfo> progress, CancellationToken ct)
        {
            var asset = release.FindAsset(GameZipName);
            if (asset == null) throw new LauncherException("Im Build " + release.Tag + " fehlt " + GameZipName);
            Directory.CreateDirectory(MetaDir);
            var zipPath = Path.Combine(MetaDir, GameZipName);
            var sw = Stopwatch.StartNew();
            long done = 0;
            var tick = new Timer(_ => Report(progress, "Spieldateien", 0, 1, Interlocked.Read(ref done), asset.Size, sw), null, 0, 300);
            try
            {
                await DownloadPlainAsync(asset, zipPath, n => Interlocked.Add(ref done, n), ct).ConfigureAwait(false);
            }
            finally
            {
                tick.Dispose();
            }

            Report(progress, "Entpacken", 0, 1, asset.Size, asset.Size, sw);
            using (var zip = ZipFile.OpenRead(zipPath))
            {
                foreach (var e in zip.Entries)
                {
                    if (string.IsNullOrEmpty(e.Name)) continue;
                    var dest = LocalPath(e.FullName.Replace('\\', '/'));
                    Directory.CreateDirectory(Path.GetDirectoryName(dest));
                    try
                    {
                        e.ExtractToFile(dest, true);
                    }
                    catch (IOException ex)
                    {
                        throw new LauncherException("Kann " + e.Name + " nicht ersetzen. Laeuft das Spiel noch? (" + ex.Message + ")", ex);
                    }
                }
            }
            TryDelete(zipPath);
        }

        // Release-Datei laden und Groesse + SHA-256 (liefert GitHub mit) pruefen
        public static async Task DownloadPlainAsync(GhAsset asset, string dest, Action<long> onBytes, CancellationToken ct)
        {
            var tmp = dest + ".part";
            for (int attempt = 1; ; attempt++)
            {
                long added = 0;
                try
                {
                    using (var resp = await GetHeadersAsync(asset.Url, ct).ConfigureAwait(false))
                    {
                        resp.EnsureSuccessStatusCode();
                        using (var src = await resp.Content.ReadAsStreamAsync().ConfigureAwait(false))
                        using (var dst = new FileStream(tmp, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 16, true))
                        using (var sha = SHA256.Create())
                        {
                            var buf = new byte[1 << 16];
                            int n;
                            while ((n = await ReadAsync(resp, src, buf, ct).ConfigureAwait(false)) > 0)
                            {
                                sha.TransformBlock(buf, 0, n, null, 0);
                                await dst.WriteAsync(buf, 0, n, ct).ConfigureAwait(false);
                                added += n;
                                if (onBytes != null) onBytes(n);
                            }
                            sha.TransformFinalBlock(new byte[0], 0, 0);
                            if (!string.IsNullOrEmpty(asset.Digest) && asset.Digest.StartsWith("sha256:") &&
                                !string.Equals(asset.Digest.Substring(7), ToHex(sha.Hash), StringComparison.OrdinalIgnoreCase))
                                throw new IOException("Pruefsumme stimmt nicht");
                        }
                    }
                    if (asset.Size > 0 && new FileInfo(tmp).Length != asset.Size)
                        throw new IOException("Download unvollstaendig");
                    ReplaceFile(tmp, dest);
                    return;
                }
                catch (OperationCanceledException) when (ct.IsCancellationRequested)
                {
                    TryDelete(tmp);
                    throw;
                }
                catch (Exception) when (attempt < 5)
                {
                    if (onBytes != null) onBytes(-added);
                    TryDelete(tmp);
                    await Task.Delay(TimeSpan.FromSeconds(2 * attempt), ct).ConfigureAwait(false);
                }
            }
        }

        static void ReplaceFile(string tmp, string dest)
        {
            if (File.Exists(dest)) File.Delete(dest);
            File.Move(tmp, dest);
        }

        static void TryDelete(string path)
        {
            try { if (File.Exists(path)) File.Delete(path); } catch { }
        }

        public static string ToHex(byte[] bytes)
        {
            var sb = new StringBuilder(bytes.Length * 2);
            foreach (var b in bytes) sb.Append(b.ToString("x2"));
            return sb.ToString();
        }

        public static string GitBlobHash(string path)
        {
            using (var sha = SHA1.Create())
            using (var fs = File.OpenRead(path))
            {
                var header = Encoding.ASCII.GetBytes("blob " + fs.Length + "\0");
                sha.TransformBlock(header, 0, header.Length, null, 0);
                var buf = new byte[1 << 16];
                int n;
                while ((n = fs.Read(buf, 0, buf.Length)) > 0) sha.TransformBlock(buf, 0, n, null, 0);
                sha.TransformFinalBlock(new byte[0], 0, 0);
                return ToHex(sha.Hash);
            }
        }
    }

    public static class Format
    {
        static readonly System.Globalization.CultureInfo De = new System.Globalization.CultureInfo("de-DE");

        public static string Bytes(long b)
        {
            if (b >= 1L << 30) return (b / (double)(1L << 30)).ToString("0.0", De) + " GB";
            if (b >= 1L << 20) return (b / (double)(1L << 20)).ToString("0.0", De) + " MB";
            if (b >= 1L << 10) return (b / (double)(1L << 10)).ToString("0", De) + " KB";
            return b + " B";
        }

        public static string Number(int n)
        {
            return n.ToString("N0", De);
        }

        public static string Duration(double seconds)
        {
            if (double.IsInfinity(seconds) || double.IsNaN(seconds) || seconds < 0) return "";
            if (seconds < 60) return "unter 1 min";
            if (seconds < 3600) return Math.Ceiling(seconds / 60) + " min";
            return Math.Floor(seconds / 3600) + " h " + Math.Ceiling((seconds % 3600) / 60) + " min";
        }

        public static string Date(string iso)
        {
            DateTime d;
            if (string.IsNullOrEmpty(iso) || !DateTime.TryParse(iso, System.Globalization.CultureInfo.InvariantCulture,
                    System.Globalization.DateTimeStyles.AdjustToUniversal | System.Globalization.DateTimeStyles.AssumeUniversal, out d))
                return "";
            return d.ToLocalTime().ToString("dd.MM.yyyy HH:mm", De);
        }

        public static string Short(string sha)
        {
            return string.IsNullOrEmpty(sha) ? "" : sha.Substring(0, Math.Min(7, sha.Length));
        }
    }
}
