using System;
using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Windows.Forms;

namespace Lss
{
    static class Program
    {
        [STAThread]
        static void Main()
        {
            // The WebView2 libraries are inside the exe (LssSettings.csproj)
            AppDomain.CurrentDomain.AssemblyResolve += (sender, e) =>
            {
                var name = new AssemblyName(e.Name).Name;
                var bytes = Resource("lib." + name + ".dll");
                return bytes == null ? null : Assembly.Load(bytes);
            };

            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Run();
        }

        // Apart from Main, so that the WebView2 types are looked for only
        // once Main has set where to find them
        [MethodImpl(MethodImplOptions.NoInlining)]
        static void Run()
        {
            Application.Run(new MainForm());
        }

        // A resource of the exe, or null
        public static byte[] Resource(string name)
        {
            using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(name))
            {
                if (stream == null)
                    return null;

                using (var copy = new MemoryStream())
                {
                    stream.CopyTo(copy);
                    return copy.ToArray();
                }
            }
        }
    }
}
