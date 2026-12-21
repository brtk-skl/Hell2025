using System;
using System.IO;
using System.Runtime.Serialization.Json;
using System.Text;
using System.Threading;

namespace HellLauncher.Core
{
    public static class Json
    {
        const char Bom = (char)0xFEFF;

        static readonly DataContractJsonSerializerSettings Settings = new DataContractJsonSerializerSettings
        {
            UseSimpleDictionaryFormat = true
        };

        public static T Parse<T>(string json)
        {
            if (json.Length > 0 && json[0] == Bom) json = json.Substring(1);
            using (var ms = new MemoryStream(Encoding.UTF8.GetBytes(json)))
            {
                return (T)new DataContractJsonSerializer(typeof(T), Settings).ReadObject(ms);
            }
        }

        public static string Write<T>(T value)
        {
            using (var ms = new MemoryStream())
            {
                new DataContractJsonSerializer(typeof(T), Settings).WriteObject(ms, value);
                return Encoding.UTF8.GetString(ms.ToArray());
            }
        }

        public static T Load<T>(string path) where T : class
        {
            if (!File.Exists(path)) return null;
            try { return Parse<T>(File.ReadAllText(path, Encoding.UTF8)); }
            catch { return null; }
        }

        // Schreibt erst in eine Temp-Datei, damit bei Absturz nie eine halbe Datei liegen bleibt.
        public static void Save<T>(string path, T value)
        {
            var dir = Path.GetDirectoryName(path);
            if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
            var tmp = path + ".tmp";
            File.WriteAllText(tmp, Write(value), new UTF8Encoding(false));
            for (int i = 0; ; i++)
            {
                try
                {
                    // Replace statt Delete+Move: es gibt nie einen Moment ohne gueltige Datei
                    if (File.Exists(path)) File.Replace(tmp, path, null);
                    else File.Move(tmp, path);
                    return;
                }
                catch (Exception ex) when (i < 8 && (ex is IOException || ex is UnauthorizedAccessException))
                {
                    Thread.Sleep(100); // z. B. Virenscanner haelt die Datei kurz fest
                }
            }
        }
    }
}
