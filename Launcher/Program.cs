using System;
using System.Windows.Forms;

namespace HellLauncher
{
    internal static class Program
    {
        [STAThread]
        static void Main(string[] args)
        {
            // --no-self-update: fuer den Starttest im Cloud-Build
            MainForm.SelfUpdateEnabled = Array.IndexOf(args, "--no-self-update") < 0;
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new MainForm());
        }
    }
}
