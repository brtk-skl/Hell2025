using System;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;

namespace HellLauncher.Core
{
    public sealed class GitHub
    {
        public static readonly HttpClient Http = CreateClient();

        static HttpClient CreateClient()
        {
#pragma warning disable SYSLIB0014
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            ServicePointManager.DefaultConnectionLimit = 32;
#pragma warning restore SYSLIB0014
            var handler = new HttpClientHandler
            {
                AutomaticDecompression = DecompressionMethods.GZip | DecompressionMethods.Deflate
            };
            var client = new HttpClient(handler) { Timeout = TimeSpan.FromMinutes(20) };
            client.DefaultRequestHeaders.UserAgent.ParseAdd("Hell2025Launcher/1.0");
            return client;
        }

        public readonly string Repo;

        public GitHub(string repo)
        {
            Repo = repo;
        }

        public string ReleasesPage { get { return "https://github.com/" + Repo + "/releases"; } }
        public string ActionsPage { get { return "https://github.com/" + Repo + "/actions"; } }

        public Task<GhRelease> GetLatestReleaseAsync(CancellationToken ct)
        {
            return GetApiAsync<GhRelease>("https://api.github.com/repos/" + Repo + "/releases/latest", ct);
        }

        public async Task<GhRun> GetLatestBuildRunAsync(CancellationToken ct)
        {
            var list = await GetApiAsync<GhRunList>(
                "https://api.github.com/repos/" + Repo + "/actions/workflows/build.yml/runs?per_page=1&branch=main", ct).ConfigureAwait(false);
            if (list == null || list.Runs == null || list.Runs.Count == 0) return null;
            return list.Runs[0];
        }

        public async Task<Manifest> GetManifestAsync(GhRelease release, CancellationToken ct)
        {
            var asset = release.FindAsset(Installer.ManifestName);
            if (asset == null) throw new LauncherException("Im Build " + release.Tag + " fehlt " + Installer.ManifestName);
            using (var resp = await Http.GetAsync(asset.Url, ct).ConfigureAwait(false))
            {
                resp.EnsureSuccessStatusCode();
                var text = await resp.Content.ReadAsStringAsync().ConfigureAwait(false);
                var m = Json.Parse<Manifest>(text);
                if (m.Files == null) throw new LauncherException("manifest.json ist leer");
                return m;
            }
        }

        async Task<T> GetApiAsync<T>(string url, CancellationToken ct) where T : class
        {
            using (var req = new HttpRequestMessage(HttpMethod.Get, url))
            {
                req.Headers.Accept.ParseAdd("application/vnd.github+json");
                using (var resp = await Http.SendAsync(req, ct).ConfigureAwait(false))
                {
                    if (resp.StatusCode == HttpStatusCode.NotFound) return null;
                    if ((int)resp.StatusCode == 403 || (int)resp.StatusCode == 429)
                        throw new LauncherException("GitHub sagt: zu viele Anfragen. Bitte in ein paar Minuten nochmal probieren.");
                    resp.EnsureSuccessStatusCode();
                    var text = await resp.Content.ReadAsStringAsync().ConfigureAwait(false);
                    return Json.Parse<T>(text);
                }
            }
        }
    }
}
