// Everything the app does, without the window: the catalogue, finding the game, install, remove, restore.
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;

namespace BumMods
{
    // ------------------------------------------------------------ catalogue (catalog.json)

    public class FileItem { public string path, url, sha256; public long size; }
    public class Warning { public string without, text; }
    public class Block { public string runner, reason; }      // runner: first characters of the program's SHA-256
    public class AppInfo { public string version, url, sha256, notes; }

    public class Group { public string title { get; set; } public List<string> items { get; set; } }

    public class Package
    {
        public string id, name, tagline, icon, version, category;
        public FileItem art;                                  // picture on the card, 16:9
        public bool hidden;                                   // a part other mods need, not shown
        public List<string> changes = new List<string>(), needs = new List<string>();
        public List<Group> features = new List<Group>();
        public List<FileItem> files = new List<FileItem>();
        public List<string> data = new List<string>();        // what the player made: kept unless told otherwise
        public List<string> effectsOff = new List<string>();  // options of Vodka's settings.ini to switch off
        public List<Warning> warnings = new List<Warning>();
        public List<Block> blocked = new List<Block>();
    }

    public class Catalog
    {
        public int schema, serial;
        public AppInfo app = new AppInfo();
        public List<Package> packages = new List<Package>();
        public Package Find(string id) { return packages.First(p => p.id == id); }
        public IEnumerable<Package> Shown { get { return packages.Where(p => !p.hidden); } }
    }

    public enum State { None, Update, Current, Paused }

    public class GameOpenException : Exception { }
    public class NeedAdminException : Exception { }
    public class UserException : Exception { public UserException(string m) : base(m) { } }

    public static class Net
    {
        // The one place mods come from. BUMMODS_URL is for trying a release on this machine before it goes out.
        const string Home = "https://raw.githubusercontent.com/tnqaquocanh-vn/bum-mods/main/";
        static string Base
        {
            get
            {
                string t = Environment.GetEnvironmentVariable("BUMMODS_URL");
                return t != null && t.StartsWith("http://127.0.0.1:") ? t : Home;
            }
        }

        public static byte[] Get(string relative, int timeout, long most)
        {
            if (relative.Contains("..") || relative.Contains(":") || relative.StartsWith("/") || relative.Contains("\\"))
                throw new UserException("Địa chỉ tải không hợp lệ.");
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            var r = (HttpWebRequest)WebRequest.Create(Base + relative);
            r.UserAgent = "BumMods";
            r.Timeout = r.ReadWriteTimeout = timeout;
            r.CachePolicy = new System.Net.Cache.RequestCachePolicy(System.Net.Cache.RequestCacheLevel.NoCacheNoStore);
            using (var a = r.GetResponse())
            using (var s = a.GetResponseStream())
            using (var m = new MemoryStream())
            {
                var b = new byte[81920];
                for (int n; (n = s.Read(b, 0, b.Length)) > 0;)
                {
                    m.Write(b, 0, n);
                    if (m.Length > most) throw new UserException("File tải về lớn bất thường.");
                }
                return m.ToArray();
            }
        }
    }

    public static class Pack
    {
        static byte[] Resource(string name)
        {
            using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream(name))
            {
                if (s == null) return null;
                var b = new byte[s.Length];
                for (int at = 0; at < b.Length;) at += s.Read(b, at, b.Length - at);
                return b;
            }
        }

        public static string Sha(byte[] b)
        {
            using (var h = SHA256.Create()) return BitConverter.ToString(h.ComputeHash(b)).Replace("-", "").ToLowerInvariant();
        }

        public static Catalog Parse(byte[] json)
        {
            string t = Encoding.UTF8.GetString(json).TrimStart('\uFEFF');
            var c = new JavaScriptSerializer { MaxJsonLength = 4 << 20 }.Deserialize<Catalog>(t);
            if (c == null || c.schema != 1 || c.packages.Count == 0) throw new UserException("Danh mục mod không đọc được.");
            foreach (var p in c.packages)
            {
                foreach (var f in p.files) Check(f.path);
                foreach (var d in p.data) Check(d);
                foreach (var n in p.needs) c.Find(n);
            }
            return c;
        }

        // A catalogue may only write where mods belong.
        static void Check(string path)
        {
            string[] ok = { "plugins/", "scripts/", "profiles/", "licenses/" };
            if (path.Contains("..") || path.Contains(":") || path.Contains("\\") ||
                !(ok.Any(path.StartsWith) || path == "vise_core.dll" || path == "xinput1_4.dll"))
                throw new UserException("Danh mục mod có đường dẫn lạ.");
        }

        public static Catalog BuiltIn() { return Parse(Resource("catalog.json")); }

        // The newest catalogue that can be had; the one inside the app when there is no internet.
        public static Catalog Newest(out bool online)
        {
            var mine = BuiltIn();
            string kept = Path.Combine(Config.Folder, "catalog.json");
            try { var k = Parse(File.ReadAllBytes(kept)); if (k.serial > mine.serial) mine = k; } catch { }
            online = false;
            try
            {
                var raw = Net.Get("catalog.json", 12000, 4 << 20);
                var c = Parse(raw);
                online = true;
                if (c.serial >= mine.serial)
                {
                    Directory.CreateDirectory(Config.Folder);
                    File.WriteAllBytes(kept, raw);
                    return c;
                }
            }
            catch (Exception e) { Config.Log("catalogue: " + e.Message); }
            return mine;
        }

        // Every byte is checked against the catalogue, wherever it comes from.
        public static byte[] Content(FileItem f)
        {
            var b = Resource("pack/" + f.sha256);
            if (b != null) return b;
            string kept = Path.Combine(Config.Folder, "files", f.sha256);
            if (File.Exists(kept)) { b = File.ReadAllBytes(kept); if (Sha(b) == f.sha256) return b; }
            b = Download(f.url, f.sha256);
            Directory.CreateDirectory(Path.GetDirectoryName(kept));
            File.WriteAllBytes(kept, b);
            return b;
        }

        public static byte[] Download(string url, string sha)
        {
            byte[] b;
            try { b = Net.Get(url, 60000, 200 << 20); }
            catch (WebException) { throw new UserException("Không tải được mod. Hãy kiểm tra mạng rồi bấm Thử lại."); }
            if (Sha(b) != sha) throw new UserException("File tải về bị lỗi. Hãy bấm Thử lại sau ít phút.");
            return b;
        }
    }

    // ------------------------------------------------------------ the app's own settings

    public class Config
    {
        public List<string> games = new List<string>();
        public List<string> skipped = new List<string>();     // found, but the person does not want mods there
        public bool autoUpdate = true, background = false;
        public string starter;                                // the program this person starts the game with

        public static readonly string Folder = Environment.GetEnvironmentVariable("BUMMODS_HOME") ??
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BumMods");
        static string At { get { return Path.Combine(Folder, "settings.json"); } }

        public static Config Load()
        {
            try { return new JavaScriptSerializer().Deserialize<Config>(File.ReadAllText(At)) ?? new Config(); }
            catch { return new Config(); }
        }

        public void Save()
        {
            try { Directory.CreateDirectory(Folder); File.WriteAllText(At, new JavaScriptSerializer().Serialize(this)); }
            catch (Exception e) { Log("settings: " + e.Message); }
        }

        public static void Log(string s)
        {
            try
            {
                Directory.CreateDirectory(Folder);
                string f = Path.Combine(Folder, "log.txt");
                if (File.Exists(f) && new FileInfo(f).Length > 300000) File.Delete(f);
                File.AppendAllText(f, DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss ") + s + "\r\n");
            }
            catch { }
        }
    }

    // ------------------------------------------------------------ finding the game

    public static class Finder
    {
        // Vodka's own launcher if it is there, else the runner itself.
        public static string Starter(string dir)
        {
            // A build that NicG's launcher brings is started from that launcher.
            if (Runners(dir).Any(f => Path.GetFileName(f).StartsWith("larp_", StringComparison.OrdinalIgnoreCase)))
            {
                foreach (var p in Process.GetProcessesByName("NicG Mod Launcher"))
                    using (p) try { return p.MainModule.FileName; } catch { }
                return null;
            }
            string l = Path.Combine(dir, "vodka-launcher.exe");
            return File.Exists(l) ? l : Runners(dir).FirstOrDefault();
        }

        static readonly HashSet<string> Skip = new HashSet<string>(StringComparer.OrdinalIgnoreCase) {
            "windows", "winsxs", "system volume information", "node_modules", "msocache", "recovery", "windowsapps",
            "driverstore", "steamapps", "package cache", "temp", "cache", "caches" };

        public static bool IsRunner(string file)
        {
            string n = Path.GetFileName(file).ToLowerInvariant();
            return n == "vodka.exe" || n == "larp.exe" || n == "larpcity.exe" || (n.StartsWith("larp_") && n.EndsWith(".exe"));
        }

        public static IEnumerable<string> Runners(string dir)
        {
            try { return Directory.GetFiles(dir, "*.exe").Where(IsRunner).ToArray(); } catch { return new string[0]; }
        }

        static void Search(string root, int depth, ConcurrentDictionary<string, bool> found, CancellationToken stop)
        {
            var todo = new Queue<KeyValuePair<string, int>>();
            todo.Enqueue(new KeyValuePair<string, int>(root, 0));
            while (todo.Count > 0 && !stop.IsCancellationRequested)
            {
                var at = todo.Dequeue();
                try
                {
                    var d = new DirectoryInfo(at.Key);
                    foreach (var e in d.EnumerateFileSystemInfos())
                    {
                        if ((e.Attributes & FileAttributes.Directory) == 0)
                        {
                            if (IsRunner(e.Name)) found[at.Key.TrimEnd('\\')] = true;
                        }
                        else if (at.Value < depth && !Skip.Contains(e.Name) && e.Name[0] != '$' && e.Name[0] != '.' &&
                                 (e.Attributes & FileAttributes.ReparsePoint) == 0)
                            todo.Enqueue(new KeyValuePair<string, int>(e.FullName, at.Value + 1));
                    }
                }
                catch { }                                     // folders without permission
            }
        }

        // Fixed and removable drives, 7 levels down, at most a minute.
        public static List<string> WholePc()
        {
            var found = new ConcurrentDictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
            using (var stop = new CancellationTokenSource(60000))
            {
                var t = DriveInfo.GetDrives().Where(d => (d.DriveType == DriveType.Fixed || d.DriveType == DriveType.Removable) && d.IsReady)
                    .Select(d => { var x = new Thread(() => Search(d.RootDirectory.FullName, 7, found, stop.Token)) { IsBackground = true }; x.Start(); return x; }).ToList();
                foreach (var x in t) x.Join();
            }
            return found.Keys.OrderBy(k => k, StringComparer.OrdinalIgnoreCase).ToList();
        }

        public static List<string> Under(string folder)
        {
            var found = new ConcurrentDictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
            using (var stop = new CancellationTokenSource(20000)) Search(folder, 4, found, stop.Token);
            return found.Keys.ToList();
        }
    }

    // ------------------------------------------------------------ one copy of the game

    public class Game
    {
        public readonly string Dir;
        public Game(string dir) { Dir = dir; }

        const string Off = ".tam-tat", ViseBackup = ".truoc-dong-ho", EffectsBackup = ".truoc-do-hoa";
        string Marker { get { return At("plugins/VehicleHud_vise.txt"); } }    // VISE came from us (name from the first installer)
        string At(string path) { return Path.Combine(Dir, path.Replace('/', '\\')); }

        // ---- state

        public bool Running
        {
            get
            {
                foreach (var f in Finder.Runners(Dir))
                    foreach (var p in Process.GetProcessesByName(Path.GetFileNameWithoutExtension(f)))
                        using (p)
                            try { if (string.Equals(p.MainModule.FileName, f, StringComparison.OrdinalIgnoreCase)) return true; }
                            catch { return true; }            // cannot be looked at: rather wait
                return false;
            }
        }

        // The launcher that started the game running now, if there is one.
        public string Starter()
        {
            foreach (var f in Finder.Runners(Dir))
                foreach (var p in Process.GetProcessesByName(Path.GetFileNameWithoutExtension(f)))
                    using (p)
                        try
                        {
                            if (!string.Equals(p.MainModule.FileName, f, StringComparison.OrdinalIgnoreCase)) continue;
                            var i = new long[6]; int n;
                            if (NtQueryInformationProcess(p.Handle, 0, i, IntPtr.Size * 6, out n) != 0 || IntPtr.Size != 8) continue;
                            using (var q = Process.GetProcessById((int)i[5]))
                            {
                                if (q.StartTime > p.StartTime) continue;      // number used again by another program
                                string s = q.MainModule.FileName, name = Path.GetFileName(s).ToLowerInvariant();
                                if (name.Contains("launcher") || name.Contains("vodka") || name.Contains("larp")) return s;
                            }
                        }
                        catch { }
            return null;
        }
        [System.Runtime.InteropServices.DllImport("ntdll.dll")]
        static extern int NtQueryInformationProcess(IntPtr h, int kind, long[] info, int size, out int got);

        static bool Same(string file, FileItem f)
        {
            try { return new FileInfo(file).Length == f.size && Pack.Sha(File.ReadAllBytes(file)) == f.sha256; } catch { return false; }
        }

        static Version FileVer(string file)
        {
            try { var v = FileVersionInfo.GetVersionInfo(file); return new Version(v.FileMajorPart, v.FileMinorPart, v.FileBuildPart); }
            catch { return new Version(0, 0, 0); }
        }

        public bool HasVise { get { return File.Exists(At("vise_core.dll")) && File.Exists(At("xinput1_4.dll")); } }
        bool ViseTooOld { get { try { return !Contains(At("vise_core.dll"), "vise_core_get_ui_bridge"); } catch { return false; } } }

        public State StateOf(Package p)
        {
            if (p.id == "vise") return HasVise && !ViseTooOld ? State.Current : State.None;
            if (p.files.Any(f => File.Exists(At(f.path) + Off))) return State.Paused;
            var there = p.files.Where(f => File.Exists(At(f.path))).ToList();
            if (there.Count == 0) return State.None;
            if (p.files.All(f => Same(At(f.path), f))) return State.Current;
            // A newer file than the catalogue knows is somebody trying out a new version: leave it.
            var main = p.files[0];
            return there.Count == p.files.Count && main.path.EndsWith(".asi") && FileVer(At(main.path)) > Version.Parse(p.version) ? State.Current : State.Update;
        }

        public string InstalledVersion(Package p)
        {
            string f = At(p.files[0].path);
            return File.Exists(f) && f.EndsWith(".asi") ? FileVer(f).ToString(3) : null;
        }

        // Text inside a program says what it can do.
        static readonly ConcurrentDictionary<string, bool> seen = new ConcurrentDictionary<string, bool>();
        static bool Contains(string file, string word)
        {
            var i = new FileInfo(file);
            return seen.GetOrAdd(file + "|" + i.Length + "|" + i.LastWriteTimeUtc.Ticks + "|" + word,
                _ => Encoding.GetEncoding(28591).GetString(File.ReadAllBytes(file)).IndexOf(word, StringComparison.Ordinal) >= 0);
        }
        bool RunnerHas(string word) { return Finder.Runners(Dir).Any(f => { try { return Contains(f, word); } catch { return false; } }); }

        public IEnumerable<string> Warnings(Package p) { return p.warnings.Where(w => !RunnerHas(w.without)).Select(w => w.text); }

        static readonly ConcurrentDictionary<string, string> shas = new ConcurrentDictionary<string, string>();
        public string BlockedBy(Package p)
        {
            if (p.blocked.Count == 0) return null;
            foreach (var f in Finder.Runners(Dir))
                try
                {
                    var i = new FileInfo(f);
                    string sha = shas.GetOrAdd(f + i.Length + i.LastWriteTimeUtc.Ticks, _ => Pack.Sha(File.ReadAllBytes(f)));
                    foreach (var b in p.blocked) if (b.runner.Length >= 12 && sha.StartsWith(b.runner)) return b.reason;
                }
                catch { }
            return null;
        }

        // ---- files

        static Exception Plain(Exception e, string file)
        {
            if (e is UnauthorizedAccessException)
                try { string t = Path.Combine(Path.GetDirectoryName(file), "bum_thu.tmp"); File.WriteAllText(t, ""); File.Delete(t); return new GameOpenException(); }
                catch { return new NeedAdminException(); }
            if (e is IOException && ((e.HResult & 0xFFFF) == 32 || (e.HResult & 0xFFFF) == 33 || (e.HResult & 0xFFFF) == 1224)) return new GameOpenException();
            return e;
        }

        static void Write(string to, byte[] b)
        {
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(to));
                string tmp = to + ".tmp";
                File.WriteAllBytes(tmp, b);
                try { if (File.Exists(to)) File.Replace(tmp, to, null); else File.Move(tmp, to); }
                catch { File.Delete(tmp); throw; }
            }
            catch (Exception e) { throw Plain(e, to); }
        }

        static void Delete(string f)
        {
            try { if (File.Exists(f)) File.Delete(f); } catch (Exception e) { throw Plain(e, f); }
        }

        // ---- install

        public void Install(Catalog c, Package p) { Install(c, p, new HashSet<string>()); }

        void Install(Catalog c, Package p, HashSet<string> done)
        {
            if (!done.Add(p.id)) return;
            if (Running) throw new GameOpenException();
            foreach (var n in p.needs) Install(c, c.Find(n), done);
            if (p.id == "vise") { InstallVise(p); return; }
            foreach (var f in p.files)
            {
                if (!Same(At(f.path), f)) Write(At(f.path), Pack.Content(f));
                Delete(At(f.path) + Off);
            }
            if (p.needs.Contains("vise")) OverlayOn();
            if (p.effectsOff.Count > 0) EffectsOff(p);
            Config.Log("installed " + p.id + " " + p.version + " in " + Dir);
        }

        // Only when there is none (or one too old to draw). What was there is kept beside it.
        void InstallVise(Package p)
        {
            if (HasVise && !ViseTooOld) return;
            bool fresh = !HasVise;
            foreach (var f in p.files)                        // the loader comes last in the catalogue
            {
                string to = At(f.path);
                if (Same(to, f)) continue;
                var b = Pack.Content(f);
                if (File.Exists(to) && !File.Exists(to + ViseBackup))
                    try { File.Copy(to, to + ViseBackup); } catch (Exception e) { throw Plain(e, to); }
                Write(to, b);
            }
            if (!File.Exists(At("vise.ini"))) Write(At("vise.ini"), Encoding.ASCII.GetBytes(ViseIni));
            if (fresh) Write(Marker, Encoding.ASCII.GetBytes("VISE 0.7.1 (MIT, github.com/letilav0/VISE) was added by the installer of Bum's mods.\r\n"));
        }
        const string ViseIni = "[vise]\r\ntick_hz = 60\r\ngame_tick = frame\r\nlog_level = info\r\nenable_overlay = true\r\n";

        void OverlayOn()
        {
            string f = At("vise.ini");
            if (!File.Exists(f)) return;
            string s = File.ReadAllText(f), t = System.Text.RegularExpressions.Regex.Replace(s, @"(?im)^([ \t]*enable_overlay[ \t]*=[ \t]*)(false|0)(?=[ \t]*\r?$)", "${1}true");
            if (s == t) return;
            if (!File.Exists(f + ".bak")) File.Copy(f, f + ".bak");
            Write(f, new UTF8Encoding(false).GetBytes(t));
        }

        // ---- remove

        public void Remove(Catalog c, Package p, bool data)
        {
            if (Running) throw new GameOpenException();
            bool was = StateOf(p) != State.None;
            foreach (var f in p.files) { Delete(At(f.path)); Delete(At(f.path) + Off); }
            if (data) foreach (var d in p.data) Delete(At(d));
            if (was && p.effectsOff.Count > 0) EffectsBack(p);
            Config.Log("removed " + p.id + " from " + Dir + (data ? " with its data" : ""));
            if (p.hidden) return;
            // Shared parts go with the last mod that needs them.
            foreach (var part in c.packages.Where(x => x.hidden && x.id != "vise"))
                if (!c.Shown.Any(x => x.needs.Contains(part.id) && StateOf(x) != State.None)) Remove(c, part, data);
            RemoveVise(c.Find("vise"));
            foreach (var d in new[] { "plugins/BumMenu", "plugins", "profiles", "licenses" })
                try { if (Directory.Exists(At(d)) && !Directory.EnumerateFileSystemEntries(At(d)).Any()) Directory.Delete(At(d)); } catch { }
        }

        public void Restore(Catalog c, bool data)
        {
            foreach (var p in c.Shown.ToList()) Remove(c, p, data);
        }

        void RemoveVise(Package p)
        {
            if (!File.Exists(Marker)) return;                 // it was there before us
            Func<string, string, bool> any = (d, mask) => Directory.Exists(At(d)) && Directory.GetFiles(At(d), mask).Length > 0;
            if (any("plugins", "*.asi") || any("plugins", "*.dll") || any("scripts", "*.luau")) return;   // other mods use it
            foreach (var f in Enumerable.Reverse(p.files))
            {
                string to = At(f.path);
                if (!Same(to, f)) continue;                   // changed since: not ours any more
                Delete(to);
                if (File.Exists(to + ViseBackup)) File.Move(to + ViseBackup, to);
            }
            if (File.Exists(At("vise.ini")) && File.ReadAllText(At("vise.ini")) == ViseIni) Delete(At("vise.ini"));
            Delete(Marker);
        }

        // ---- switched off while it does not fit this build of the runner

        public void Pause(Package p)
        {
            foreach (var f in p.files.Where(x => x.path.EndsWith(".asi") && File.Exists(At(x.path))))
                try { Delete(At(f.path) + Off); File.Move(At(f.path), At(f.path) + Off); }
                catch (Exception e) { throw Plain(e, At(f.path)); }
            Config.Log("paused " + p.id + " in " + Dir);
        }

        // ---- dark corners and bands: options in Vodka's settings.ini

        List<string> SettingsFiles()
        {
            var roots = new[] { At("data"), Path.Combine(Path.GetDirectoryName(Dir) ?? Dir, "data"),
                Path.Combine(Environment.GetEnvironmentVariable("APPDATA") ?? "", "app.skuza.vodka", "data") };
            foreach (var r in roots)                          // the nearest one is the one this copy uses
                if (Directory.Exists(r))
                {
                    var f = Directory.GetDirectories(r).Select(d => Path.Combine(d, "settings.ini")).Where(File.Exists).ToList();
                    if (f.Count > 0) return f;
                }
            return new List<string>();
        }

        static int Line(List<string> l, string key)
        {
            return l.FindIndex(x => { int e = x.IndexOf('='); return e > 0 && x.Substring(0, e).Trim() == key; });
        }
        static string ValueOf(string line) { return line.Substring(line.IndexOf('=') + 1).Trim(); }

        static void Edit(string file, Action<List<string>> change)
        {
            string s = File.ReadAllText(file, Encoding.UTF8), nl = s.Contains("\r\n") ? "\r\n" : "\n";
            var l = s.Replace("\r\n", "\n").Split('\n').ToList();
            change(l);
            string t = string.Join(nl, l);
            if (t != s) Write(file, new UTF8Encoding(false).GetBytes(t));
        }

        void EffectsOff(Package p)
        {
            if (!p.effectsOff.All(RunnerHas)) return;
            foreach (var f in SettingsFiles())
                try
                {
                    var now = File.ReadAllLines(f).ToList();
                    if (p.effectsOff.All(k => { int i = Line(now, k); return i >= 0 && ValueOf(now[i]) == "off"; })) continue;
                    // Switched on again by the player since we first did it: their choice stays.
                    if (File.Exists(f + EffectsBackup)) continue;
                    File.Copy(f, f + EffectsBackup);
                    Edit(f, l =>
                    {
                        foreach (var k in p.effectsOff)
                        {
                            int i = Line(l, k), head = l.FindIndex(x => x.Trim() == "[picture]");
                            if (i >= 0) { l[i] = l[i].Substring(0, l[i].IndexOf('=')) + "= off"; continue; }
                            if (head < 0) continue;
                            int put = head + 1;               // after the last option of [picture]
                            for (int n = head + 1; n < l.Count && !l[n].StartsWith("["); ++n)
                                if (l[n].Contains("=") && !l[n].StartsWith(";") && !l[n].StartsWith("#")) put = n + 1;
                            l.Insert(put, k + " = off");
                        }
                    });
                }
                catch (Exception e) { throw Plain(e, f); }
        }

        void EffectsBack(Package p)
        {
            foreach (var f in SettingsFiles())
            {
                if (!File.Exists(f + EffectsBackup)) continue;
                var old = File.ReadAllLines(f + EffectsBackup).ToList();
                Edit(f, l =>
                {
                    foreach (var k in p.effectsOff)
                    {
                        int i = Line(l, k), was = Line(old, k);
                        if (i < 0 || ValueOf(l[i]) != "off") continue;
                        if (was >= 0) l[i] = old[was]; else l.RemoveAt(i);
                    }
                });
                Delete(f + EffectsBackup);
            }
        }
    }

    // ------------------------------------------------------------ a newer app

    public static class SelfUpdate
    {
        public static Version Mine { get { var v = Assembly.GetExecutingAssembly().GetName().Version; return new Version(v.Major, v.Minor, v.Build); } }
        public static string Exe { get { return Assembly.GetExecutingAssembly().Location; } }
        public static bool Wanted(Catalog c)
        {
            Version v;
            return c.app != null && !string.IsNullOrEmpty(c.app.url) && Version.TryParse(c.app.version, out v) && v > Mine;
        }

        // A running program can be renamed, not overwritten.
        public static void Apply(Catalog c)
        {
            var b = Pack.Download(c.app.url, c.app.sha256);
            string old = Exe + ".cu";
            try
            {
                if (File.Exists(old)) File.Delete(old);
                File.WriteAllBytes(Exe + ".moi", b);
                File.Move(Exe, old);
                try { File.Move(Exe + ".moi", Exe); } catch { File.Move(old, Exe); throw; }
            }
            catch (UnauthorizedAccessException) { throw new NeedAdminException(); }
            Config.Log("app updated to " + c.app.version);
        }

        public static void CleanUp() { try { File.Delete(Exe + ".cu"); } catch { } }
    }
}
