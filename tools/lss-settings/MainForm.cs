using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

namespace Lss
{
    // A window with no frame of its own: settings.html draws the title bar,
    // with its buttons, and tells the window what to do over WebView2's
    // messages. The window reads and writes Config\Config.txt, and passes
    // what the page shows on to LSS when it is plugged in (LiveLink).
    //
    // The exe is at the top of the LSS_VIDEO drive:
    //   LSS-Settings.exe, Readme.txt
    //   Config\Config.txt, Config\settings.html
    //   Videos\01_xxx.mp4 ...
    sealed class MainForm : Form
    {
        // The drive, as the page sees it: https://lss.drive/Config/settings.html,
        // https://lss.drive/Videos/01_xxx.mp4
        const string Host = "lss.drive";
        const string Page = "Config/settings.html";

        // Logical px around the page, to resize the window by
        const int EdgeLogical = 6;

        readonly WebView2 web = new WebView2();
        readonly string folder = Path.GetDirectoryName(Path.GetFullPath(Application.ExecutablePath));
        readonly JavaScriptSerializer json = new JavaScriptSerializer { MaxJsonLength = int.MaxValue };
        int edge = EdgeLogical;
        bool dirty;
        bool mayClose;
        LiveLink live;

        string ConfigDir => Path.Combine(folder, "Config");
        string ConfigPath => Path.Combine(ConfigDir, "Config.txt");
        string VideoDir => Path.Combine(folder, "Videos");

        static string DataRoot => Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "LSS", "Settings");

        static bool Windows11 => Environment.OSVersion.Version.Build >= 22000;

        public MainForm()
        {
            Text = "LSS 設定";
            Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
            FormBorderStyle = FormBorderStyle.None;
            BackColor = Color.FromArgb(4, 6, 10);
            StartPosition = FormStartPosition.Manual;
            AutoScaleMode = AutoScaleMode.None;

            web.Dock = DockStyle.Fill;
            web.DefaultBackgroundColor = BackColor;
            Controls.Add(web);

            PlaceWindow();
            Load += async (sender, e) => await StartAsync();
        }

        // 1440 x 900 (as the page is made for), or less on a small screen,
        // in the middle of the screen with the mouse
        void PlaceWindow()
        {
            var area = Screen.FromPoint(Cursor.Position).WorkingArea;
            float scale = 1;

            try
            {
                var monitor = MonitorFromPoint(new POINT { X = Cursor.Position.X, Y = Cursor.Position.Y }, MONITOR_DEFAULTTONEAREST);
                if (GetDpiForMonitor(monitor, 0, out uint dpi, out uint _) == 0)
                    scale = dpi / 96f;
            }
            catch (Exception)
            {
                // Before Windows 8.1: 100 %
            }

            int w = Math.Min((int)(1440 * scale), area.Width * 94 / 100);
            int h = Math.Min((int)(900 * scale), area.Height * 94 / 100);
            MinimumSize = new Size(Math.Min((int)(960 * scale), w), Math.Min((int)(620 * scale), h));
            Bounds = new Rectangle(area.X + (area.Width - w) / 2, area.Y + (area.Height - h) / 2, w, h);
            edge = Math.Max(4, (int)Math.Round(EdgeLogical * scale));
            Padding = new Padding(edge);
        }

        protected override CreateParams CreateParams
        {
            get
            {
                var cp = base.CreateParams;

                // A click on the taskbar button minimises, Alt+Space has
                // the window menu, Win+arrows snap
                cp.Style |= WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;

                // Windows 11 draws the shadow of a window with rounded
                // corners (OnHandleCreated)
                if (!Windows11)
                    cp.ClassStyle |= CS_DROPSHADOW;

                return cp;
            }
        }

        protected override void OnHandleCreated(EventArgs e)
        {
            base.OnHandleCreated(e);

            if (Windows11)
            {
                int round = DWMWCP_ROUND;
                DwmSetWindowAttribute(Handle, DWMWA_WINDOW_CORNER_PREFERENCE, ref round, sizeof(int));
                int border = 0x0030201A; // #1A2030, as COLORREF
                DwmSetWindowAttribute(Handle, DWMWA_BORDER_COLOR, ref border, sizeof(int));
            }
        }

        async Task StartAsync()
        {
            if (!File.Exists(Path.Combine(folder, Page.Replace('/', '\\'))))
            {
                MessageBox.Show(this,
                    "Config フォルダの settings.html が見つかりません。\nLSS_VIDEO ドライブの中の LSS-Settings.exe から起動してください。",
                    Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
                Close();
                return;
            }

            try
            {
                CoreWebView2Environment.SetLoaderDllFolderPath(LoaderFolder());
                var env = await CoreWebView2Environment.CreateAsync(null, Path.Combine(DataRoot, "WebView2"));
                await web.EnsureCoreWebView2Async(env);
            }
            catch (WebView2RuntimeNotFoundException)
            {
                MessageBox.Show(this,
                    "この画面には Microsoft Edge WebView2 ランタイムが必要です。\nブラウザで設定画面を開きます。",
                    Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
                OpenInBrowser();
                Close();
                return;
            }
            catch (Exception ex)
            {
                MessageBox.Show(this,
                    "設定画面を開けませんでした。ブラウザで開きます。\n\n" + ex.Message,
                    Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
                OpenInBrowser();
                Close();
                return;
            }

            var core = web.CoreWebView2;
            var settings = core.Settings;

            // A window of its own, not a browser: no browser menus, keys,
            // zoom, status bar or developer tools
            settings.AreDefaultContextMenusEnabled = false;
            settings.AreDevToolsEnabled = false;
            settings.AreBrowserAcceleratorKeysEnabled = false;
            settings.IsStatusBarEnabled = false;
            settings.IsZoomControlEnabled = false;
            web.AllowExternalDrop = false;

            // The page's title bar (CSS app-region: drag) moves the window.
            // Older WebView2 runtimes do not have it: the page then asks
            // over a message ("drag").
            try
            {
                settings.IsNonClientRegionSupportEnabled = true;
            }
            catch (Exception)
            {
            }

            core.SetVirtualHostNameToFolderMapping(Host, folder, CoreWebView2HostResourceAccessKind.Allow);
            core.WebMessageReceived += OnMessage;
            core.NewWindowRequested += (sender, e) => e.Handled = true;
            core.NavigationStarting += (sender, e) =>
            {
                if (!e.Uri.StartsWith("https://" + Host + "/", StringComparison.OrdinalIgnoreCase))
                    e.Cancel = true;
            };
            core.Navigate("https://" + Host + "/" + Page);

            live = new LiveLink(
                (state, port) => OnUi(() => PostLive(state, port)),
                line => OnUi(() => Post(new { type = "live-reply", line })));
        }

        // From another thread, on the window's
        void OnUi(Action action)
        {
            try
            {
                if (IsHandleCreated && !IsDisposed)
                    BeginInvoke(action);
            }
            catch (Exception)
            {
                // Closing
            }
        }

        void PostLive(LiveLink.State state, string port)
        {
            Post(new { type = "live-state", state = state.ToString().ToLowerInvariant(), port });
        }

        // One line to LSS: no line ends or other control characters
        static string OneLine(string s)
        {
            var b = new StringBuilder(s.Length);
            foreach (var c in s)
                b.Append(c < ' ' || c == '\x7f' ? ' ' : c);
            return b.ToString().Trim();
        }

        // WebView2Loader.dll, for this process, out of the exe into
        // %LOCALAPPDATA%\LSS\Settings: a folder per build of it, so that one
        // in use is never written over
        static string LoaderFolder()
        {
            string arch;
            switch (RuntimeInformation.ProcessArchitecture)
            {
                case Architecture.X86: arch = "x86"; break;
                case Architecture.Arm64: arch = "arm64"; break;
                default: arch = "x64"; break;
            }

            var bytes = Program.Resource("loader." + arch + ".WebView2Loader.dll");
            string id;
            using (var sha = SHA1.Create())
                id = string.Concat(sha.ComputeHash(bytes).Take(6).Select(b => b.ToString("x2")));

            var dir = Path.Combine(DataRoot, "loader", arch + "-" + id);
            var path = Path.Combine(dir, "WebView2Loader.dll");

            if (!File.Exists(path) || new FileInfo(path).Length != bytes.Length)
            {
                Directory.CreateDirectory(dir);
                var tmp = path + "." + Process.GetCurrentProcess().Id + ".tmp";
                File.WriteAllBytes(tmp, bytes);
                try
                {
                    if (File.Exists(path))
                        File.Delete(path);
                    File.Move(tmp, path);
                }
                catch (IOException)
                {
                    // Another instance put it there meanwhile
                    File.Delete(tmp);
                }
            }

            return dir;
        }

        void OpenInBrowser()
        {
            try
            {
                Process.Start(new ProcessStartInfo(Path.Combine(folder, Page.Replace('/', '\\'))) { UseShellExecute = true });
            }
            catch (Exception)
            {
            }
        }

        void Post(object message)
        {
            if (web.CoreWebView2 != null)
                web.CoreWebView2.PostWebMessageAsJson(json.Serialize(message));
        }

        // Messages from settings.html: { type: ..., ... }
        void OnMessage(object sender, CoreWebView2WebMessageReceivedEventArgs e)
        {
            Dictionary<string, object> m;
            try
            {
                m = json.Deserialize<Dictionary<string, object>>(e.WebMessageAsJson);
            }
            catch (Exception)
            {
                return;
            }

            if (m == null || !m.TryGetValue("type", out object type))
                return;

            switch (type as string)
            {
                case "ready":
                    SendHello();
                    break;
                case "save":
                    Save(m.TryGetValue("text", out object text) ? text as string : null);
                    break;
                case "dirty":
                    dirty = m.TryGetValue("value", out object value) && value is bool b && b;
                    break;
                case "drag":
                    ReleaseCapture();
                    SendMessage(Handle, WM_NCLBUTTONDOWN, (IntPtr)HTCAPTION, IntPtr.Zero);
                    break;
                case "minimize":
                    WindowState = FormWindowState.Minimized;
                    break;
                case "maximize":
                    ToggleMaximize();
                    break;
                case "close":
                    mayClose = m.TryGetValue("force", out object force) && force is bool f && f;
                    Close();
                    break;
                case "list-videos":
                    Post(new { type = "videos", videos = Videos() });
                    break;

                // What the page shows, on LSS too
                case "live-config":
                    if (live != null && m.TryGetValue("settings", out object settingsLine) && settingsLine is string sl)
                        live.Send("config " + OneLine(sl));
                    break;
                case "live-source":
                    if (live != null)
                    {
                        var name = m.TryGetValue("name", out object n) ? n as string : null;
                        live.Send(string.IsNullOrEmpty(name) ? "source demo" : "source video " + OneLine(name));
                    }
                    break;
                case "live-stop":
                    if (live != null)
                        live.Send("stop");
                    break;
            }
        }

        // What the page needs: Config.txt (as bytes: the page finds its
        // encoding), where it is, and the videos in Videos
        void SendHello()
        {
            string config = null, error = null;

            try
            {
                if (File.Exists(ConfigPath))
                    config = Convert.ToBase64String(File.ReadAllBytes(ConfigPath));
            }
            catch (Exception ex)
            {
                error = ex.Message;
            }

            Post(new
            {
                type = "hello",
                config,
                error,
                place = Place(),
                videos = Videos(),
                maximized = WindowState == FormWindowState.Maximized,
            });

            if (live != null)
                PostLive(live.Current, live.PortName);
        }

        // "LSS_VIDEO (E:)", or the folder
        string Place()
        {
            try
            {
                var root = Path.GetPathRoot(folder);
                var label = new DriveInfo(root).VolumeLabel;
                var drive = root.TrimEnd('\\');
                var name = string.IsNullOrEmpty(label) ? drive : label + " (" + drive + ")";
                return folder.Length > root.Length ? name + "\\" + folder.Substring(root.Length) : name;
            }
            catch (Exception)
            {
                return folder;
            }
        }

        string[] Videos()
        {
            try
            {
                return Directory.EnumerateFiles(VideoDir)
                    .Select(Path.GetFileName)
                    .Where(n => n.EndsWith(".mp4", StringComparison.OrdinalIgnoreCase))
                    .ToArray();
            }
            catch (Exception)
            {
                return new string[0];
            }
        }

        // UTF-8, through to the drive: the Pi may be unplugged right after.
        // Written beside it first, so that a failed write leaves the old
        // config.txt as it was.
        void Save(string text)
        {
            if (text == null)
                return;

            var tmp = ConfigPath + ".new";
            try
            {
                Directory.CreateDirectory(ConfigDir);
                var bytes = new UTF8Encoding(false).GetBytes(text);
                using (var fs = new FileStream(tmp, FileMode.Create, FileAccess.Write, FileShare.None, 4096, FileOptions.WriteThrough))
                {
                    fs.Write(bytes, 0, bytes.Length);
                    fs.Flush(true);
                }

                if (File.Exists(ConfigPath))
                    File.Replace(tmp, ConfigPath, null);
                else
                    File.Move(tmp, ConfigPath);

                dirty = false;
                Post(new { type = "saved", ok = true });
            }
            catch (Exception ex)
            {
                try
                {
                    if (File.Exists(tmp))
                        File.Delete(tmp);
                }
                catch (Exception)
                {
                }

                Post(new { type = "saved", ok = false, error = ex.Message });
            }
        }

        void ToggleMaximize()
        {
            if (WindowState == FormWindowState.Maximized)
            {
                WindowState = FormWindowState.Normal;
                return;
            }

            // Up to the taskbar, not over it: relative to the screen
            var s = Screen.FromHandle(Handle);
            MaximizedBounds = new Rectangle(
                s.WorkingArea.X - s.Bounds.X, s.WorkingArea.Y - s.Bounds.Y,
                s.WorkingArea.Width, s.WorkingArea.Height);
            WindowState = FormWindowState.Maximized;
        }

        protected override void OnResize(EventArgs e)
        {
            base.OnResize(e);

            if (WindowState == FormWindowState.Minimized)
                return;

            Padding = WindowState == FormWindowState.Maximized ? Padding.Empty : new Padding(edge);
            Post(new { type = "state", maximized = WindowState == FormWindowState.Maximized });
        }

        // Unsaved changes: the page asks what to do, then closes with force
        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            if (dirty && !mayClose && e.CloseReason == CloseReason.UserClosing && web.CoreWebView2 != null)
            {
                e.Cancel = true;
                if (WindowState == FormWindowState.Minimized)
                    WindowState = FormWindowState.Normal;
                Activate();
                Post(new { type = "confirm-close" });
                return;
            }

            base.OnFormClosing(e);
        }

        // LSS stops showing what the page showed
        protected override void OnFormClosed(FormClosedEventArgs e)
        {
            if (live != null)
            {
                live.Dispose();
                live = null;
            }

            base.OnFormClosed(e);
        }

        // The edges, around the page, resize the window
        protected override void WndProc(ref Message m)
        {
            if (m.Msg == WM_NCHITTEST && WindowState == FormWindowState.Normal)
            {
                base.WndProc(ref m);

                long lp = (long)m.LParam;
                var p = PointToClient(new Point((short)(lp & 0xFFFF), (short)((lp >> 16) & 0xFFFF)));
                bool left = p.X < edge, right = p.X >= ClientSize.Width - edge;
                bool top = p.Y < edge, bottom = p.Y >= ClientSize.Height - edge;

                if (top && left) m.Result = (IntPtr)HTTOPLEFT;
                else if (top && right) m.Result = (IntPtr)HTTOPRIGHT;
                else if (bottom && left) m.Result = (IntPtr)HTBOTTOMLEFT;
                else if (bottom && right) m.Result = (IntPtr)HTBOTTOMRIGHT;
                else if (left) m.Result = (IntPtr)HTLEFT;
                else if (right) m.Result = (IntPtr)HTRIGHT;
                else if (top) m.Result = (IntPtr)HTTOP;
                else if (bottom) m.Result = (IntPtr)HTBOTTOM;
                return;
            }

            // A USB device came or went: LSS, maybe
            if (m.Msg == WM_DEVICECHANGE && live != null)
                live.Rescan();

            base.WndProc(ref m);
        }

        const int WM_DEVICECHANGE = 0x219;
        const int WS_MAXIMIZEBOX = 0x10000;
        const int WS_MINIMIZEBOX = 0x20000;
        const int WS_SYSMENU = 0x80000;
        const int CS_DROPSHADOW = 0x20000;
        const int WM_NCHITTEST = 0x84;
        const int WM_NCLBUTTONDOWN = 0xA1;
        const int HTCAPTION = 2;
        const int HTLEFT = 10, HTRIGHT = 11, HTTOP = 12, HTTOPLEFT = 13, HTTOPRIGHT = 14;
        const int HTBOTTOM = 15, HTBOTTOMLEFT = 16, HTBOTTOMRIGHT = 17;
        const int DWMWA_WINDOW_CORNER_PREFERENCE = 33;
        const int DWMWA_BORDER_COLOR = 34;
        const int DWMWCP_ROUND = 2;
        const uint MONITOR_DEFAULTTONEAREST = 2;

        struct POINT
        {
            public int X, Y;
        }

        [DllImport("user32.dll")]
        static extern bool ReleaseCapture();

        [DllImport("user32.dll")]
        static extern IntPtr SendMessage(IntPtr hWnd, int msg, IntPtr wParam, IntPtr lParam);

        [DllImport("user32.dll")]
        static extern IntPtr MonitorFromPoint(POINT pt, uint flags);

        [DllImport("shcore.dll")]
        static extern int GetDpiForMonitor(IntPtr monitor, int type, out uint dpiX, out uint dpiY);

        [DllImport("dwmapi.dll")]
        static extern int DwmSetWindowAttribute(IntPtr hwnd, int attribute, ref int value, int size);
    }
}
