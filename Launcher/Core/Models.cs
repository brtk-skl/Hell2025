using System.Collections.Generic;
using System.Runtime.Serialization;

namespace HellLauncher.Core
{
    [DataContract]
    public sealed class GhAsset
    {
        [DataMember(Name = "name")] public string Name;
        [DataMember(Name = "size")] public long Size;
        [DataMember(Name = "browser_download_url")] public string Url;
        [DataMember(Name = "digest")] public string Digest; // "sha256:..."
    }

    [DataContract]
    public sealed class GhRelease
    {
        [DataMember(Name = "tag_name")] public string Tag;
        [DataMember(Name = "name")] public string Name;
        [DataMember(Name = "body")] public string Body;
        [DataMember(Name = "html_url")] public string HtmlUrl;
        [DataMember(Name = "published_at")] public string PublishedAt;
        [DataMember(Name = "assets")] public List<GhAsset> Assets;

        public GhAsset FindAsset(string name)
        {
            if (Assets == null) return null;
            return Assets.Find(a => a.Name == name);
        }
    }

    [DataContract]
    public sealed class GhRun
    {
        [DataMember(Name = "id")] public long Id;
        [DataMember(Name = "run_number")] public int RunNumber;
        [DataMember(Name = "status")] public string Status;
        [DataMember(Name = "conclusion")] public string Conclusion;
        [DataMember(Name = "html_url")] public string HtmlUrl;
        [DataMember(Name = "created_at")] public string CreatedAt;
        [DataMember(Name = "display_title")] public string Title;
        [DataMember(Name = "head_sha")] public string HeadSha;

        public bool IsRunning { get { return Status != "completed"; } }
    }

    [DataContract]
    public sealed class GhRunList
    {
        [DataMember(Name = "workflow_runs")] public List<GhRun> Runs;
    }

    [DataContract]
    public sealed class ManifestFile
    {
        [DataMember(Name = "p")] public string Path;
        [DataMember(Name = "h")] public string Hash;
        [DataMember(Name = "s")] public long Size;
    }

    [DataContract]
    public sealed class Manifest
    {
        [DataMember(Name = "format")] public int Format;
        [DataMember(Name = "repo")] public string Repo;
        [DataMember(Name = "commit")] public string Commit;
        [DataMember(Name = "root")] public string Root;
        [DataMember(Name = "build")] public int Build;
        [DataMember(Name = "launcher")] public string Launcher;
        [DataMember(Name = "created")] public string Created;
        [DataMember(Name = "totalBytes")] public long TotalBytes;
        [DataMember(Name = "files")] public List<ManifestFile> Files;
    }

    [DataContract]
    public sealed class InstallState
    {
        [DataMember] public string Tag;
        [DataMember] public int Build;
        [DataMember] public string Commit;
        [DataMember] public string GameTag;
        [DataMember] public string InstalledAt;
        [DataMember] public string Notes;
        [DataMember] public bool Incomplete; // Update angefangen, aber nicht fertig
        [DataMember] public Dictionary<string, string> Files;

        public bool IsInstalled { get { return !string.IsNullOrEmpty(Tag); } }

        public void Normalize()
        {
            if (Files == null) Files = new Dictionary<string, string>();
        }
    }

    [DataContract]
    public sealed class LauncherSettings
    {
        [DataMember] public string InstallDir;
        [DataMember] public string Repo;
        [DataMember] public string LastSelfUpdateTo;
    }

    public sealed class ProgressInfo
    {
        public string Phase;
        public int FilesDone;
        public int FilesTotal;
        public long BytesDone;
        public long BytesTotal;
        public double BytesPerSecond;
        public int PausedSeconds; // GitHub bremst, so lange wird noch gewartet
    }

    public sealed class LauncherException : System.Exception
    {
        public LauncherException(string message) : base(message) { }
        public LauncherException(string message, System.Exception inner) : base(message, inner) { }
    }
}
