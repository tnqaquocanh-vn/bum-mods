// The window of the Bum Mods app. One big button that always says what to do next.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Principal;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Markup;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Forms = System.Windows.Forms;

[assembly: AssemblyTitle("Bum Mods - cài và cập nhật mod GTA VI")]
[assembly: AssemblyProduct("Bum Mods")]
[assembly: AssemblyCompany("Bum")]
[assembly: AssemblyCopyright("Mod phát triển bởi Bum. Kèm VISE của letilav0 (giấy phép MIT) và ReShade của crosire (giấy phép BSD-3)")]
[assembly: AssemblyVersion("1.1.0.0")]
[assembly: AssemblyFileVersion("1.1.0.0")]

namespace BumMods
{
    public class Card
    {
        public string Id { get; set; } public string Name { get; set; } public string Tagline { get; set; } public string Category { get; set; }
        public string Status { get; set; } public string Note { get; set; } public string Action { get; set; } public Brush Art { get; set; }
        public Geometry Icon { get; set; } public Brush ChipBack { get; set; } public Brush ChipText { get; set; }
        public Visibility IconShown { get; set; } public Visibility OpenShown { get; set; } public Visibility ActionShown { get; set; }
        public bool Free { get; set; } public State Now;
    }

    public class Shell
    {
        public readonly Window W;
        readonly Config config = Config.Load();
        Catalog catalog = Pack.BuiltIn();
        List<Game> games = new List<Game>();
        Dictionary<string, State> states = new Dictionary<string, State>();
        ViseRelease vise;                                     // the newest one, when known
        string viseBad;                                       // could not be used; not tried again until the app is opened anew
        Dictionary<string, string> viseNow = new Dictionary<string, string>();   // game folder -> version, null when not ours
        bool busy, online, quitting, searching;
        string error;                                         // shown until the next try
        bool needAdmin;
        Func<Task> waiting;                                   // goes on by itself when the game is closed
        string waitingFor;
        string done;                                          // good news to show once
        Action answer;
        readonly Forms.NotifyIcon tray = new Forms.NotifyIcon();
        string told;                                          // versions already announced from the tray

        T F<T>(string name) where T : class { return (T)W.FindName(name); }
        TextBlock Head { get { return F<TextBlock>("HeroHead"); } }
        TextBlock Text { get { return F<TextBlock>("HeroText"); } }
        Button Main { get { return F<Button>("Main"); } }
        Button Second { get { return F<Button>("Second"); } }

        public Shell(bool hidden)
        {
            using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream("Window.xaml")) W = (Window)XamlReader.Load(s);
            using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream("icon.ico"))
            {
                var m = new MemoryStream(); s.CopyTo(m); m.Position = 0;
                W.Icon = BitmapFrame.Create(m, BitmapCreateOptions.None, BitmapCacheOption.OnLoad);
                m.Position = 0; tray.Icon = new System.Drawing.Icon(m, 32, 32);
            }
            F<Image>("Logo1").Source = F<Image>("Logo2").Source = Picture("icon.png");
            F<Border>("Banner").Background = new ImageBrush(Picture("banner.jpg")) { Stretch = Stretch.UniformToFill, AlignmentY = AlignmentY.Bottom };
            F<TextBlock>("AppVersion").Text = "Phát triển bởi Bum · bản " + SelfUpdate.Mine;
            tray.Text = "Bum Mods";
            tray.MouseClick += (s, e) => { if (e.Button == Forms.MouseButtons.Left) Front(); };
            tray.BalloonTipClicked += (s, e) => Front();
            tray.ContextMenuStrip = new Forms.ContextMenuStrip();
            tray.ContextMenuStrip.Items.Add("Mở Bum Mods", null, (s, e) => Front());
            tray.ContextMenuStrip.Items.Add("Thoát", null, (s, e) => { quitting = true; tray.Visible = false; Application.Current.Shutdown(); });
            tray.Visible = config.background;

            F<Button>("Min").Click += (s, e) => W.WindowState = WindowState.Minimized;
            F<Button>("Close").Click += (s, e) => W.Close();
            W.Closing += (s, e) =>
            {
                if (busy) { e.Cancel = true; return; }        // never leave an install half done
                if (config.background && !quitting) { e.Cancel = true; W.Hide(); return; }
                tray.Visible = false;
            };
            W.Closed += (s, e) => Application.Current.Shutdown();
            F<RadioButton>("NavMods").Checked += (s, e) => Filter("", "Danh mục Mod");
            F<RadioButton>("NavHave").Checked += (s, e) => Filter("+have", "Mod đã cài");
            F<RadioButton>("NavNew").Checked += (s, e) => Filter("+new", "Có bản mới");
            F<RadioButton>("NavSettings").Checked += (s, e) => Page("Settings");
            F<RadioButton>("NavHelp").Checked += (s, e) => Page("Help");
            F<TextBox>("Find").TextChanged += (s, e) => ShowCards();
            F<Button>("Back").Click += (s, e) => Page("Mods");
            F<Button>("Play").Click += (s, e) => Play();
            F<Button>("OneInstall").Click += async (s, e) => { if (!busy) await InstallSome(new List<Package> { catalog.Find(one) }); };
            F<Button>("OneRemove").Click += (s, e) => AskRemove(catalog.Find(one));
            Main.Click += (s, e) => { if (mainAction != null) mainAction(); };
            Second.Click += (s, e) => { if (secondAction != null) secondAction(); };
            F<ItemsControl>("Mods").AddHandler(Button.ClickEvent, new RoutedEventHandler(CardClick));
            F<Button>("AskNo").Click += (s, e) => F<Grid>("Ask").Visibility = Visibility.Collapsed;
            F<Button>("AskYes").Click += (s, e) => { F<Grid>("Ask").Visibility = Visibility.Collapsed; answer(); };
            F<Button>("Restore").Click += (s, e) => AskRestore();
            F<Button>("FindAgain").Click += async (s, e) => { GoMods(); await Search(); };
            F<Button>("AddGame").Click += (s, e) => PickGame();
            var auto = F<CheckBox>("AutoUpdate"); auto.IsChecked = config.autoUpdate;
            auto.Click += (s, e) => { config.autoUpdate = auto.IsChecked == true; config.Save(); };
            var va = F<CheckBox>("ViseAuto"); va.IsChecked = config.viseAuto;
            va.Click += async (s, e) => { config.viseAuto = va.IsChecked == true; config.Save(); if (!config.viseAuto) vise = null; ShowVise(); if (config.viseAuto) await Check(); };
            F<Button>("ViseBack").Click += async (s, e) => await ViseBack();
            var back = F<CheckBox>("Background"); back.IsChecked = config.background;
            back.Click += (s, e) => { config.background = back.IsChecked == true; config.Save(); tray.Visible = config.background; WithWindows(config.background); };
            BuildHelp();

            var tick = new DispatcherTimer { Interval = TimeSpan.FromSeconds(2) };
            tick.Tick += async (s, e) => await Tick();
            tick.Start();
            var check = new DispatcherTimer { Interval = TimeSpan.FromHours(2) };
            check.Tick += async (s, e) => await Check();
            check.Start();
            W.Height = Math.Min(W.Height, SystemParameters.WorkArea.Height - 16); W.Width = Math.Min(W.Width, SystemParameters.WorkArea.Width - 16);
            W.StateChanged += (s, e) => ((FrameworkElement)W.Content).Margin = new Thickness(W.WindowState == WindowState.Maximized ? 7 : 0);
            if (!hidden) W.Show();
            W.Dispatcher.BeginInvoke(new Action(async () => await Start()), DispatcherPriority.Background);
        }

        public void Front()
        {
            W.Show();
            if (W.WindowState == WindowState.Minimized) W.WindowState = WindowState.Normal;
            W.Activate(); W.Topmost = true; W.Topmost = false;
        }

        static BitmapImage Picture(string name)
        {
            using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream(name)) return Picture(s);
        }
        static BitmapImage Picture(Stream s)
        {
            var b = new BitmapImage(); b.BeginInit(); b.CacheOption = BitmapCacheOption.OnLoad; b.StreamSource = s; b.EndInit(); b.Freeze();
            return b;
        }

        string page = "Mods", filter = "", pageName = "Danh mục Mod", one;

        void Filter(string f, string name)
        {
            filter = f; pageName = name;
            Page("Mods"); ShowCards();
        }

        void Page(string n)
        {
            page = n;
            F<TextBlock>("PageTitle").Text = n == "Settings" ? "Thiết lập" : n == "Help" ? "Hướng dẫn" : pageName;
            foreach (var p in new[] { "Mods", "One", "Settings", "Help" })
            {
                var v = F<ScrollViewer>("Page" + p);
                v.Visibility = p == n ? Visibility.Visible : Visibility.Collapsed;
                if (p == n) v.BeginAnimation(UIElement.OpacityProperty, new DoubleAnimation(0, 1, TimeSpan.FromMilliseconds(180)));
            }
            if (n == "Settings") { ShowGames(); ShowVise(); }
            if (n == "One") F<ScrollViewer>("PageOne").ScrollToTop();
        }

        // Where the messages and the big button are.
        void GoMods()
        {
            if (page == "Settings" || page == "Help") F<RadioButton>("NavMods").IsChecked = true;
            Page("Mods"); F<ScrollViewer>("PageMods").ScrollToTop();
        }

        // Starts whatever this person normally starts the game with; seen while the game was running.
        async void Play()
        {
            if (busy) return;
            if (games.Count == 0) { GoMods(); return; }
            var g = games;
            if (await Task.Run(() => g.Any(x => x.Running))) { done = "Game đang chạy rồi. Vào game bấm F3 để mở bảng chỉnh."; GoMods(); Show(); return; }
            string f = config.starter != null && File.Exists(config.starter) ? config.starter : Finder.Starter(g[0].Dir);
            try
            {
                if (f == null) { done = null; error = "App chưa biết bạn hay mở game bằng gì. Bạn cứ để app mở rồi vào game như mọi khi, app sẽ nhớ cho lần sau."; retry = null; GoMods(); Show(); return; }
                Process.Start(new ProcessStartInfo(f) { UseShellExecute = true, WorkingDirectory = Path.GetDirectoryName(f) });
                done = Path.GetFileName(f).IndexOf("launcher", StringComparison.OrdinalIgnoreCase) >= 0 ? "Đã mở " + Path.GetFileNameWithoutExtension(f) + ". Bạn vào game từ đó nhé." : "Đang mở game. Vào game bấm F3 để mở bảng chỉnh.";
            }
            catch (Exception e) { Config.Log("play: " + e.Message); error = "Không mở được game từ đây. Bạn hãy mở game như mọi khi."; retry = null; }
            GoMods(); Show();
        }

        static void WithWindows(bool on)
        {
            try
            {
                using (var k = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Run"))
                    if (on) k.SetValue("BumMods", "\"" + SelfUpdate.Exe + "\" --tray"); else k.DeleteValue("BumMods", false);
            }
            catch (Exception e) { Config.Log("run with Windows: " + e.Message); }
        }

        // ---------------------------------------------------------------- what is going on

        async Task Start()
        {
            SelfUpdate.CleanUp();
            UseGames();
            if (games.Count == 0) await Search();
            else { await Look(); }
            await Check();
        }

        void UseGames()
        {
            config.games.RemoveAll(d => !Finder.Runners(d).Any());
            games = config.games.Where(d => !config.skipped.Contains(d, StringComparer.OrdinalIgnoreCase)).Select(d => new Game(d)).ToList();
        }

        async Task Search()
        {
            if (busy) return;
            busy = searching = true; error = null; done = null; Show();
            var found = await Task.Run(() => Finder.WholePc());
            foreach (var f in found) if (!config.games.Contains(f, StringComparer.OrdinalIgnoreCase)) config.games.Add(f);
            UseGames(); config.Save();
            busy = searching = false;
            await Look();
        }

        void PickGame()
        {
            using (var d = new Forms.FolderBrowserDialog { Description = "Chọn thư mục có game (nơi có file Vodka hoặc Larp)", ShowNewFolderButton = false })
            {
                if (d.ShowDialog() != Forms.DialogResult.OK) return;
                var found = Finder.Under(d.SelectedPath);
                if (found.Count == 0) { error = "Thư mục đó không có Vodka hoặc Larp. Hãy chọn thư mục bạn hay mở game."; GoMods(); Show(); return; }
                foreach (var f in found)
                {
                    if (!config.games.Contains(f, StringComparer.OrdinalIgnoreCase)) config.games.Add(f);
                    config.skipped.RemoveAll(x => string.Equals(x, f, StringComparison.OrdinalIgnoreCase));
                }
                UseGames(); config.Save(); ShowGames();
            }
            var _ = Look();
        }

        // Reads the state of every mod from the files themselves.
        async Task Look()
        {
            var g = games; var c = catalog;
            states = await Task.Run(() => c.packages.ToDictionary(p => p.id, p =>
            {
                var s = g.Select(x => x.StateOf(p)).ToList();
                return s.Contains(State.Paused) ? State.Paused : s.Contains(State.Update) ? State.Update
                     : s.Contains(State.Current) ? State.Current : State.None;
            }));
            viseNow = await Task.Run(() => g.ToDictionary(x => x.Dir, x => x.ViseVersion(c.Find("vise")), StringComparer.OrdinalIgnoreCase));
            Show(); ShowVise();
        }

        bool HasMods { get { return catalog.Shown.Any(p => S(p) != State.None); } }
        State S(Package p) { State s; return states.TryGetValue(p.id, out s) ? s : State.None; }
        List<Package> Outdated
        {
            get
            {
                // The shared parts count when a mod that needs them is there.
                return catalog.packages.Where(p => p.id != "vise" && (S(p) == State.Update ||
                    (p.hidden && S(p) == State.None && catalog.Shown.Any(m => m.needs.Contains(p.id) && S(m) != State.None)))).ToList();
            }
        }

        // Copies of the game whose VISE came from us and is older than the newest release.
        List<Game> ViseTodo
        {
            get
            {
                Version n, h;
                if (vise == null || vise.version == viseBad || config.viseSkip.Contains(vise.version) || catalog.viseSkip.Contains(vise.version) || !Version.TryParse(vise.version, out n)) return new List<Game>();
                return games.Where(g => viseNow.ContainsKey(g.Dir) && viseNow[g.Dir] != null && Version.TryParse(viseNow[g.Dir], out h) && h < n).ToList();
            }
        }

        async Task Check(bool asked = false)
        {
            if (busy) return;
            bool on = false; Catalog c = null; ViseRelease v = null;
            await Task.Run(() => { c = Pack.Newest(out on); if (config.viseAuto) v = ViseRelease.Latest(); });
            if (busy) return;
            catalog = c; online = on; if (v != null) vise = v;
            if (SelfUpdate.Wanted(c) && (config.autoUpdate || asked))
            {
                busy = true; Working("Đang cập nhật app…", "App sẽ tự mở lại sau vài giây.", 0.5);
                try { await Task.Run(() => SelfUpdate.Apply(c)); busy = false; Restart(); return; }
                catch (Exception e) { Config.Log("app update: " + e.Message); }
                busy = false;
            }
            await Look();
            await Compat();
            var todo = Outdated; var vt = ViseTodo;
            if (todo.Count == 0 && vt.Count == 0) return;
            string what = Names(todo, vt.Count > 0);
            if (config.autoUpdate) await Update(true);
            if (!W.IsVisible && tray.Visible && what != "" && told != what + c.serial)
            {
                told = what + c.serial;
                tray.ShowBalloonTip(8000, "Bum Mods", Outdated.Count == 0 && ViseTodo.Count == 0 ? "Đã cập nhật: " + what : "Có bản mới: " + what + ". Tắt game là app tự cài.", Forms.ToolTipIcon.None);
            }
        }

        string Names(List<Package> what, bool withVise)
        {
            var n = what.Where(p => !p.hidden).Select(p => p.name).ToList();
            if (withVise) n.Add("VISE " + vise.version);
            return n.Count == 0 ? what.Count == 0 ? "" : "bảng F3" : string.Join(", ", n);
        }

        // Mods known not to fit this build of Vodka are switched off until a version that fits is out.
        async Task Compat()
        {
            var g = games; var c = catalog; bool changed = false;
            try
            {
                await Task.Run(() =>
                {
                    foreach (var x in g) foreach (var p in c.Shown)
                    {
                        var s = x.StateOf(p); bool bad = x.BlockedBy(p) != null;
                        if (bad && s != State.None && s != State.Paused && !x.Running) { x.Pause(p); changed = true; }
                        else if (!bad && s == State.Paused && !x.Running) { x.Install(c, p); changed = true; }
                    }
                });
            }
            catch (Exception e) { Config.Log("fit: " + e.Message); }
            if (changed) await Look();
        }

        int ticks;
        async Task Tick()
        {
            if (busy) return;
            if (++ticks % 8 == 1)
            {
                var all = games; string s = await Task.Run(() => all.Select(x => x.Starter()).FirstOrDefault(x => x != null));
                if (s != null && s != config.starter) { config.starter = s; config.Save(); }
            }
            if (busy || waiting == null) return;
            var g = games;
            if (await Task.Run(() => g.Any(x => x.Running)) || busy || waiting == null) return;
            var w = waiting; waiting = null;
            await w();
        }

        void Restart()
        {
            Program.Release();
            Process.Start(new ProcessStartInfo(SelfUpdate.Exe, W.IsVisible ? "" : "--tray") { UseShellExecute = true });
            quitting = true; tray.Visible = false;
            Application.Current.Shutdown();
        }

        // ---------------------------------------------------------------- doing things

        async Task Do(string head, string open, string good, Func<Task> again, List<Action> steps)
        {
            if (busy) return;
            busy = true; error = null; needAdmin = false; done = null; waiting = null;
            GoMods();
            Show();
            try
            {
                for (int i = 0; i < steps.Count; ++i)
                {
                    Working(head, "Xin chờ một chút, đừng tắt app.", (i + 0.4) / steps.Count);
                    var s = steps[i];
                    await Task.Run(s);
                    await Task.Delay(120);
                }
                Working(head, "Xong rồi!", 1);
                await Task.Delay(300);
                done = good;
            }
            catch (GameOpenException) { waiting = again; waitingFor = open; }
            catch (NeedAdminException) { needAdmin = true; error = "Windows không cho ghi vào thư mục game. Bấm nút bên dưới, rồi chọn Có (Yes) khi Windows hỏi."; }
            catch (UserException e) { error = e.Message; }
            catch (Exception e) { Config.Log(e.ToString()); error = "Có lỗi lạ: " + e.Message; }
            retry = again;
            busy = false;
            await Look();
        }
        Func<Task> retry;

        async Task InstallSome(List<Package> what)
        {
            await InstallOnly(what);
            if (done == null || !config.autoUpdate || ViseTodo.Count == 0) return;
            string good = done;                               // VISE came along with the mod: straight to its newest version
            await Update(true);
            if (error == null && waiting == null) { done = good; Show(); }
        }

        Task InstallOnly(List<Package> what)
        {
            var c = catalog; var g = games;
            string names = string.Join(", ", what.Where(p => !p.hidden).Select(p => p.name));
            // Replacing a file of somebody else's mod only when this very mod was asked for.
            return Do("Đang cài mod…", "cài " + names, "Đã cài xong. Mở game rồi bấm F3 để xem bảng chỉnh.", () => InstallSome(what),
                what.SelectMany(p => g.Where(x => x.BlockedBy(p) == null && (what.Count == 1 || x.Clash(p) == null)).Select(x => (Action)(() => x.Install(c, p)))).ToList());
        }

        async Task Update(bool quiet)
        {
            var c = catalog; var g = games; var what = Outdated; var vt = ViseTodo; var v = vise; var vp = c.Find("vise");
            string names = Names(what, vt.Count > 0);
            var after = new List<Action>();
            if (vt.Count > 0)
            {
                Dictionary<string, byte[]> files = null;
                after.Add(() => { if (vt.Any(x => x.Running)) throw new GameOpenException(); try { files = v.Files(vp); } catch (UserException e) { if (!quiet) throw; Config.Log(e.Message); viseBad = v.version; } });
                after.AddRange(vt.Select(x => (Action)(() => { if (files != null) x.SetVise(vp, v.version, files); })));
            }
            await Do("Đang cập nhật…", "cập nhật " + names, "Đã cập nhật: " + names + ".", () => Update(quiet),
                what.SelectMany(p => g.Where(x => x.StateOf(p) == State.Update || (p.hidden && c.Shown.Any(m => m.needs.Contains(p.id) && x.StateOf(m) != State.None)))
                    .Select(x => (Action)(() => x.Install(c, p)))).Concat(after).ToList());
            if (vt.Count > 0 && viseBad == v.version && done != null) { done = null; Show(); }
        }

        // Back to the version the mods were made with; the newer one is not offered again.
        Task ViseBack()
        {
            var c = catalog; var p = c.Find("vise"); var g = games.Where(x => viseNow.ContainsKey(x.Dir) && viseNow[x.Dir] != null && viseNow[x.Dir] != p.version).ToList();
            return Do("Đang đổi VISE…", "đổi VISE", "Đã dùng lại VISE " + p.version + ". App sẽ chờ bản VISE mới hơn rồi mới cập nhật tiếp.", ViseBack,
                g.Select(x => (Action)(() =>
                {
                    string was = x.ViseVersion(p);
                    x.SetVise(p, p.version, p.files.ToDictionary(f => f.path, f => Pack.Content(f)));
                    if (was != null && !config.viseSkip.Contains(was)) { config.viseSkip.Add(was); config.Save(); }
                })).ToList());
        }

        void ShowVise()
        {
            var have = viseNow.Values.Where(v => v != null).Distinct().ToList(); string mine = catalog.Find("vise").version;
            bool others = games.Any(g => g.HasVise && (!viseNow.ContainsKey(g.Dir) || viseNow[g.Dir] == null));
            F<TextBlock>("ViseText").Text = (have.Count == 0 ? "" : "Đang dùng VISE " + string.Join(" và ", have) + ".") + (vise == null || have.Count == 0 ? "" : ViseTodo.Count > 0 ? " Có bản " + vise.version + "." : have.Contains(vise.version) ? " Đây là bản mới nhất." : "") +
                (others ? (have.Count == 0 ? "" : "\n") + "Có bản game dùng VISE đi kèm launcher hoặc do bạn tự cài. App không thay bản đó, hãy cập nhật từ launcher." : "") + (have.Count == 0 && !others ? "Chưa có VISE. App tự cài cùng mod đầu tiên." : "");
            F<Button>("ViseBack").Visibility = have.Any(v => v != mine) ? Visibility.Visible : Visibility.Collapsed;
        }

        Task RemoveSome(Package p, bool data)
        {
            var c = catalog; var g = games;
            return Do("Đang gỡ…", "gỡ " + p.name, "Đã gỡ " + p.name + "." + (data || p.data.Count == 0 ? "" : " Cài đặt của bạn vẫn được giữ."), () => RemoveSome(p, data),
                g.Select(x => (Action)(() => x.Remove(c, p, data))).ToList());
        }

        Task RestoreAll(bool data)
        {
            var c = catalog; var g = config.games.Select(d => new Game(d)).ToList();   // also where it is switched off now
            return Do("Đang khôi phục…", "khôi phục", "Game đã về như trước khi cài mod.", () => RestoreAll(data), g.Select(x => (Action)(() => x.Restore(c, data))).ToList());
        }

        void Question(string head, string text, string yes, bool askData, Action go)
        {
            F<TextBlock>("AskHead").Text = head; F<TextBlock>("AskText").Text = text; F<Button>("AskYes").Content = yes;
            var d = F<CheckBox>("AskData"); d.IsChecked = false; d.Visibility = askData ? Visibility.Visible : Visibility.Collapsed;
            answer = go;
            var a = F<Grid>("Ask"); a.Visibility = Visibility.Visible;
            a.BeginAnimation(UIElement.OpacityProperty, new DoubleAnimation(0, 1, TimeSpan.FromMilliseconds(150)));
            F<Button>("AskNo").Focus();
        }
        bool WithData { get { return F<CheckBox>("AskData").IsChecked == true; } }

        void AskRestore()
        {
            if (busy) return;
            F<TextBlock>("AskDataText").Text = "Xóa luôn số ODO và cài đặt đã chỉnh (không lấy lại được)";
            Question("Đưa game về như cũ?", "App sẽ gỡ hết mod của Bum và trả game về như trước khi cài. Bạn có thể cài lại bất cứ lúc nào.",
                "Khôi phục", true, async () => await RestoreAll(WithData));
        }

        async void CardClick(object sender, RoutedEventArgs e)
        {
            var b = e.OriginalSource as Button; var card = b == null ? null : b.DataContext as Card;
            if (card == null || busy) return;
            var p = catalog.Find(card.Id);
            if ((string)b.Tag == "install") { await InstallSome(new List<Package> { p }); return; }
            one = p.id; ShowOne(); Page("One");
        }

        void AskRemove(Package p)
        {
            if (busy) return;
            F<TextBlock>("AskDataText").Text = p.id == "vehiclehud" ? "Xóa luôn số ODO và cài đặt (không lấy lại được)" : "Xóa luôn cài đặt đã chỉnh";
            Question("Gỡ " + p.name + "?", "Mod sẽ biến mất khỏi game. Các mod khác vẫn giữ nguyên.", "Gỡ mod", p.data.Count > 0, async () => await RemoveSome(p, WithData));
        }

        // ---------------------------------------------------------------- showing it

        Action mainAction, secondAction;

        void Button_(Button b, string text, Action a)
        {
            b.Content = text; b.Visibility = text == null ? Visibility.Collapsed : Visibility.Visible;
            if (b == Main) mainAction = a; else secondAction = a;
        }

        void Hero(string head, string text, string main = null, Action a = null, string second = null, Action b = null)
        {
            Head.Text = head; Text.Text = text;
            Button_(Main, main, a); Button_(Second, second, b);
            Second.Margin = new Thickness(main == null ? 0 : 12, 0, 0, 0);
            F<StackPanel>("HeroButtons").Visibility = main == null && second == null ? Visibility.Collapsed : Visibility.Visible;
        }

        void Working(string head, string text, double part)
        {
            Hero(head, text);
            var t = F<Border>("Track"); t.Visibility = Visibility.Visible; W.UpdateLayout();
            F<Border>("Bar").BeginAnimation(FrameworkElement.WidthProperty, new DoubleAnimation(t.ActualWidth * part, TimeSpan.FromMilliseconds(350)) { EasingFunction = new QuadraticEase() });
        }

        static Brush Rgb(string s) { var b = (Brush)new BrushConverter().ConvertFromString(s); b.Freeze(); return b; }

        void Show()
        {
            ShowCards();
            var track = F<Border>("Track");
            if (searching)
            {
                Hero("Đang tìm game trên máy…", "Bạn không cần làm gì cả, việc này thường mất chưa tới một phút.");
                track.Visibility = Visibility.Visible; W.UpdateLayout();
                F<Border>("Bar").BeginAnimation(FrameworkElement.WidthProperty, new DoubleAnimation(0, track.ActualWidth, TimeSpan.FromSeconds(2.2)) { RepeatBehavior = RepeatBehavior.Forever, AutoReverse = true, EasingFunction = new SineEase() });
                return;
            }
            if (busy) return;
            track.Visibility = Visibility.Collapsed;
            F<Border>("Bar").BeginAnimation(FrameworkElement.WidthProperty, null);
            F<Border>("Bar").Width = 0;
            var outdated = Outdated; bool newVise = ViseTodo.Count > 0;
            if (error != null && needAdmin) Hero("Cần Windows cho phép", error, "CHO PHÉP VÀ LÀM TIẾP", AsAdmin);
            else if (error != null) Hero("Chưa xong", error, games.Count == 0 ? "CHỌN THƯ MỤC GAME" : "THỬ LẠI", async () => { if (games.Count == 0) PickGame(); else if (retry != null) await retry(); else { error = null; await Look(); } });
            else if (games.Count == 0) Hero("Chưa tìm thấy game", "Máy này chưa có Vodka hoặc Larp, hoặc game nằm ở chỗ lạ. Bạn hãy chỉ cho app thư mục hay mở game.", "CHỌN THƯ MỤC GAME", PickGame, "Tìm lại", async () => await Search());
            else if (waiting != null) Hero("Hãy tắt game trước", "Game đang mở nên chưa " + waitingFor + " được. Bạn chỉ cần tắt game, app sẽ tự làm tiếp.", null, null, "Để sau", () => { waiting = null; Show(); });
            else if (!HasMods) Hero(done ?? "Sẵn sàng cài mod", "App đã tìm thấy game. Bấm nút bên dưới, mọi thứ còn lại app tự lo.", "CÀI TẤT CẢ", async () => await InstallSome(catalog.Shown.ToList()));
            else if (outdated.Count > 0 || newVise)
            {
                string n = Names(outdated, newVise);
                Hero("Có bản cập nhật", char.ToUpper(n[0]) + n.Substring(1) + " có bản mới.", "CẬP NHẬT NGAY", async () => await Update(false));
            }
            else
            {
                var missing = catalog.Shown.Where(p => S(p) == State.None && games.Any(g => g.Clash(p) == null && g.BlockedBy(p) == null)).ToList();
                Hero("Mọi thứ đã sẵn sàng", (done ?? "Mod đang ở bản mới nhất. Vào game bấm F3 để mở bảng chỉnh.") + (online ? "" : "\nApp chưa kết nối được nơi chứa bản mới, lát nữa sẽ tự thử lại."),
                    missing.Count > 0 ? "CÀI MOD CÒN LẠI" : null, async () => await InstallSome(missing),
                    "Kiểm tra cập nhật", async () => { Head.Text = "Đang kiểm tra…"; done = null; viseBad = null; await Check(true); });
            }
        }

        static readonly Dictionary<string, string> Icons = new Dictionary<string, string> {
            { "gauge", "M3,20 A12,12 0 1 1 25,20 M14,17 L20,9 M12.5,17 A1.5,1.5 0 1 0 15.5,17 A1.5,1.5 0 1 0 12.5,17 M5.5,13 L7.5,14 M14,4.5 V7" },
            { "sun", "M9,14 A5,5 0 1 0 19,14 A5,5 0 1 0 9,14 M14,2 V5 M14,23 V26 M2,14 H5 M23,14 H26 M5.5,5.5 L7.6,7.6 M20.4,20.4 L22.5,22.5 M5.5,22.5 L7.6,20.4 M20.4,7.6 L22.5,5.5" },
            { "box", "M4,8 L14,3 L24,8 V20 L14,25 L4,20 Z M4,8 L14,13 L24,8 M14,13 V25" } };

        readonly Dictionary<string, ImageBrush> art = new Dictionary<string, ImageBrush>();
        static readonly Brush NoArt = new LinearGradientBrush(Color.FromRgb(0x6A, 0x21, 0x75), Color.FromRgb(0xC9, 0x3A, 0x7C), 45);

        Brush Art(Package p)
        {
            if (p.art == null) return NoArt;
            ImageBrush b;
            if (art.TryGetValue(p.art.sha256, out b)) return b ?? NoArt;
            art[p.art.sha256] = null;                         // comes in when it is there
            Task.Run(() =>
            {
                try
                {
                    var i = new ImageBrush(Picture(new MemoryStream(Pack.Content(p.art)))) { Stretch = Stretch.UniformToFill }; i.Freeze();
                    W.Dispatcher.BeginInvoke(new Action(() => { art[p.art.sha256] = i; ShowCards(); }));
                }
                catch (Exception e) { Config.Log("picture: " + e.Message); }
            });
            return NoArt;
        }

        Card Make(Package p)
        {
            var s = S(p);
            string note = string.Join("\n", games.Select(g => g.BlockedBy(p)).Where(x => x != null).Distinct());
            string stopped = games.Select(g => g.Stopped(p)).FirstOrDefault(x => x != null), clash = s == State.None ? games.Select(g => g.Clash(p)).FirstOrDefault(x => x != null) : null;
            if (note == "") note = stopped ?? clash ?? "";
            // A hint for one copy of the game says nothing when another is fine.
            if (note == "" && games.All(g => g.Warnings(p).Any())) note = string.Join("\n", games.SelectMany(g => g.Warnings(p)).Distinct());
            var a = Art(p);
            return new Card
            {
                Id = p.id, Name = p.name, Tagline = p.tagline, Category = p.category ?? "Khác", Now = s, Free = !busy && games.Count > 0, Note = note, Art = a,
                Icon = Geometry.Parse(Icons[Icons.ContainsKey(p.icon ?? "") ? p.icon : "box"]), IconShown = a == NoArt ? Visibility.Visible : Visibility.Collapsed,
                Status = stopped != null ? "Đã tự tắt" : s == State.None ? "Chưa cài" : s == State.Update ? "Có bản " + p.version : s == State.Paused ? "Tạm tắt" : "Đã cài " + (games.Select(g => g.InstalledVersion(p)).FirstOrDefault(v => v != null) ?? p.version),
                ChipBack = Rgb(s == State.Current ? "#E0124534" : s == State.None ? "#D0332A4A" : "#E65A3512"), ChipText = Rgb(s == State.Current ? "#8CF2C6" : s == State.None ? "#E2DDEC" : "#FFD09A"),
                Action = stopped != null ? "Bật lại" : s == State.Update ? "Cập nhật" : "Cài", ActionShown = stopped != null || s == State.None || s == State.Update ? Visibility.Visible : Visibility.Collapsed,
                OpenShown = stopped != null || s == State.None || s == State.Update ? Visibility.Collapsed : Visibility.Visible
            };
        }

        void ShowCards()
        {
            var all = catalog.Shown.Select(Make).ToList();
            int have = all.Count(c => c.Now != State.None), fresh = all.Count(c => c.Now == State.Update);
            F<RadioButton>("NavMods").Tag = all.Count.ToString(); F<RadioButton>("NavHave").Tag = have.ToString(); F<RadioButton>("NavNew").Tag = fresh.ToString();
            F<TextBlock>("Summary").Text = have == 0 ? "Chưa cài mod nào" : fresh > 0 ? fresh + " mod có bản mới" : have + " mod đang dùng";
            var cats = F<StackPanel>("Cats");
            foreach (var n in all.Select(c => c.Category).Distinct())
            {
                string name = n;
                var r = cats.Children.OfType<RadioButton>().FirstOrDefault(x => (string)x.Content == name);
                if (r == null)
                {
                    r = new RadioButton { Style = (Style)W.FindResource("Nav"), Content = name };
                    r.Checked += (s, e) => Filter(name, name);
                    cats.Children.Add(r);
                }
                r.Tag = all.Count(c => c.Category == name).ToString();
            }
            string find = F<TextBox>("Find").Text.Trim();
            F<TextBlock>("FindHint").Visibility = F<TextBox>("Find").Text == "" ? Visibility.Visible : Visibility.Collapsed;
            var list = all.Where(c => (filter == "" || (filter == "+have" ? c.Now != State.None : filter == "+new" ? c.Now == State.Update : c.Category == filter)) && Plain(c.Name + " " + c.Tagline).Contains(Plain(find))).ToList();
            F<ItemsControl>("Mods").ItemsSource = list;
            F<TextBlock>("Result").Text = "Kết quả: " + list.Count + " mod";
            F<TextBlock>("Empty").Visibility = list.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
            if (page == "One") ShowOne();
        }

        // "đồng hồ" is found by typing "dong ho"
        static string Plain(string s)
        {
            return new string(s.ToLowerInvariant().Replace('đ', 'd').Normalize(System.Text.NormalizationForm.FormD)
                .Where(c => System.Globalization.CharUnicodeInfo.GetUnicodeCategory(c) != System.Globalization.UnicodeCategory.NonSpacingMark).ToArray());
        }

        void ShowOne()
        {
            var p = catalog.packages.FirstOrDefault(x => x.id == one); if (p == null) return;
            var c = Make(p);
            F<Border>("OneArt").Background = c.Art;
            F<TextBlock>("OneName").Text = c.Name; F<TextBlock>("OneTag").Text = c.Tagline;
            F<TextBlock>("OneStatus").Text = c.Status; F<TextBlock>("OneStatus").Foreground = c.ChipText; F<Border>("OneChip").Background = c.ChipBack;
            F<TextBlock>("OneNote").Text = c.Note; F<TextBlock>("OneNote").Visibility = c.Note == "" ? Visibility.Collapsed : Visibility.Visible;
            var i = F<Button>("OneInstall"); i.Content = c.Action; i.Visibility = c.ActionShown; i.IsEnabled = c.Free;
            F<Button>("OneRemove").Visibility = c.Now == State.None ? Visibility.Collapsed : Visibility.Visible;
            F<ItemsControl>("OneGroups").ItemsSource = p.features.Concat(new[] { new Group { title = "CÓ GÌ MỚI Ở BẢN " + p.version, items = p.changes } }).ToList();
        }

        void ShowGames()
        {
            var box = F<StackPanel>("Games"); box.Children.Clear();
            foreach (var d in config.games)
            {
                string dir = d;
                var t = new CheckBox { Style = (Style)W.FindResource("Toggle"), IsChecked = !config.skipped.Contains(dir, StringComparer.OrdinalIgnoreCase), Margin = new Thickness(0, 9, 0, 9) };
                t.Content = new TextBlock { Text = dir, TextWrapping = TextWrapping.Wrap };
                t.Click += async (s, e) =>
                {
                    if (busy) { t.IsChecked = !t.IsChecked; return; }
                    config.skipped.RemoveAll(x => string.Equals(x, dir, StringComparison.OrdinalIgnoreCase));
                    if (t.IsChecked != true) config.skipped.Add(dir);
                    config.Save(); UseGames(); await Look();
                };
                box.Children.Add(t);
            }
        }

        void BuildHelp()
        {
            var box = F<StackPanel>("Help");
            var all = new[] {
                new[] { "Mở game", "Bấm nút Mở game ở góc trên. App nhớ cách bạn hay mở game và dùng đúng cách đó." },
                new[] { "Cài mod", "Mở app, bấm nút CÀI TẤT CẢ. App tự tìm game và tự cài, bạn không cần mở thư mục nào." },
                new[] { "Chỉnh mod trong game", "Vào game bấm F3. Dùng phím mũi tên và Enter, hoặc bấm thẳng bằng chuột. Mọi mod của Bum đều nằm trong một bảng này." },
                new[] { "Cập nhật", "App tự kiểm tra mỗi khi mở. Có bản mới thì app tự cài khi game đang tắt." },
                new[] { "App báo hãy tắt game", "Windows không cho thay file khi game đang chạy. Bạn chỉ cần tắt game, app sẽ tự làm tiếp." },
                new[] { "Gỡ mod hoặc khôi phục", "Bấm vào thẻ mod rồi bấm Gỡ mod, hoặc vào Thiết lập rồi bấm Khôi phục về như cũ." },
                new[] { "Bộ màu", "Trong game bấm F12 để bật hoặc tắt, Shift+F12 để đổi kiểu. Muốn sáng hơn hay ấm hơn thì chỉnh trong bảng F3." },
                new[] { "VISE là gì", "Phần nền giúp mod chạy được trong game, do tác giả letilav0 làm. App tự cài và tự cập nhật. Nếu bản mới làm game lỗi, vào Thiết lập bấm Dùng lại bản cũ." },
                new[] { "Bấm F3 không thấy bảng", "Tắt hẳn game rồi mở lại. Nếu vẫn không có, mở app và bấm Kiểm tra cập nhật." } };
            foreach (var h in all)
            {
                var s = new StackPanel();
                s.Children.Add(new TextBlock { Text = h[0], FontSize = 16, FontWeight = FontWeights.Bold });
                s.Children.Add(new TextBlock { Text = h[1], Foreground = (Brush)W.FindResource("Dim"), TextWrapping = TextWrapping.Wrap, LineHeight = 22, Margin = new Thickness(0, 6, 0, 0) });
                box.Children.Add(new Border { Background = (Brush)W.FindResource("Card"), BorderBrush = (Brush)W.FindResource("Line"), BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(16), Padding = new Thickness(22, 18, 22, 18), Margin = new Thickness(0, 0, 0, 12), Child = s });
            }
        }

        void AsAdmin()
        {
            try
            {
                Program.Release();
                Process.Start(new ProcessStartInfo(SelfUpdate.Exe) { UseShellExecute = true, Verb = "runas" });
                quitting = true; tray.Visible = false; Application.Current.Shutdown();
            }
            catch { error = "Bạn chưa bấm Có (Yes). Hãy thử lại."; Show(); }
        }

        // For checking the look: draws the window into a picture.
        public void Shoot(string file, string page)
        {
            if (page.StartsWith("One")) { one = page.Length > 3 ? page.Substring(4) : "vehiclehud"; ShowOne(); Page("One"); } else F<RadioButton>("Nav" + (page == "Ask" ? "Settings" : page)).IsChecked = true;
            if (page == "Ask") AskRestore();
            var t = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1.2) };
            t.Tick += (s, e) =>
            {
                t.Stop();
                var root = (FrameworkElement)W.Content;
                var b = new RenderTargetBitmap((int)(root.ActualWidth * 1.5), (int)(root.ActualHeight * 1.5), 144, 144, PixelFormats.Pbgra32);
                var bg = new DrawingVisual(); using (var dc = bg.RenderOpen()) dc.DrawRectangle(W.Background, null, new Rect(root.RenderSize));
                b.Render(bg); b.Render(root);
                var png = new PngBitmapEncoder(); png.Frames.Add(BitmapFrame.Create(b)); using (var f = File.Create(file)) png.Save(f);
                Application.Current.Shutdown();
            };
            t.Start();
        }
        public bool Quiet { get { return !busy; } }
    }

    static class Program
    {
        static Mutex one;
        public static void Release() { if (one != null) { one.ReleaseMutex(); one.Dispose(); one = null; } }

        [STAThread]
        static int Main(string[] a)
        {
            if (a.Length > 0 && a[0] == "--do") return Command(a);
            bool test = a.Length > 0 && a[0] == "--shot", mine;
            EventWaitHandle show = null;
            if (!test)
            {
                one = new Mutex(true, "BumModsApp", out mine);
                show = new EventWaitHandle(false, EventResetMode.AutoReset, "BumModsAppShow");
                if (!mine) { one = null; show.Set(); return 0; }  // already running: bring that one to the front
            }
            var app = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
            app.DispatcherUnhandledException += (s, e) => { Config.Log(e.Exception.ToString()); e.Handled = true; };
            var shell = new Shell(a.Contains("--tray"));
            if (show != null)
                ThreadPool.RegisterWaitForSingleObject(show, (s, t) => app.Dispatcher.BeginInvoke(new Action(shell.Front)), null, -1, false);
            if (test)
            {
                var t = new DispatcherTimer { Interval = TimeSpan.FromSeconds(double.Parse(a[3])) };
                t.Tick += (s, e) => { t.Stop(); shell.Shoot(a[1], a[2]); };
                t.Start();
            }
            app.Run();
            Release();
            return 0;
        }

        // For trying it out without the window: --do install|remove|restore|status <folder> <ids,comma> [data]
        static int Command(string[] a)
        {
            var log = new List<string>(); int code = 0;
            try
            {
                bool online; var c = Pack.Newest(out online); var g = new Game(a[2]); bool data = a.Contains("data");
                var what = a.Length > 3 && a[3] != "all" ? a[3].Split(',').Select(c.Find).ToList() : c.Shown.ToList();
                if (a[1] == "install") foreach (var p in what) g.Install(c, p);
                else if (a[1] == "remove") foreach (var p in what) g.Remove(c, p, data);
                else if (a[1] == "restore") g.Restore(c, data);
                else if (a[1] == "vise")
                {
                    var r = ViseRelease.Latest(); var vp = c.Find("vise");
                    log.Add("newest VISE " + (r == null ? "?" : r.version) + ", here " + (g.ViseVersion(vp) ?? "not ours"));
                    if (r != null) g.SetVise(vp, r.version, r.Files(vp));
                }
                else if (a[1] == "viseback") { var vp = c.Find("vise"); g.SetVise(vp, vp.version, vp.files.ToDictionary(f => f.path, f => Pack.Content(f))); }
                log.Add("vise " + (g.ViseVersion(c.Find("vise")) ?? "not ours"));
                log.Add("starter " + (Finder.Starter(a[2]) ?? "?")); log.Add("serial " + c.serial + (online ? " online" : " offline"));
                foreach (var p in c.packages) log.Add(p.id + " " + g.StateOf(p) + " " + g.InstalledVersion(p) + (p.hidden ? "" : " warn:" + g.Warnings(p).Count() + " blocked:" + (g.BlockedBy(p) ?? "-") + " clash:" + (g.Clash(p) != null) + " stopped:" + (g.Stopped(p) != null)));
            }
            catch (Exception e) { code = e is GameOpenException ? 2 : e is NeedAdminException ? 3 : 1; log.Add(e.GetType().Name + " " + e.Message); }
            File.WriteAllLines(Path.Combine(Config.Folder, "do.txt"), log);
            return code;
        }
    }
}
