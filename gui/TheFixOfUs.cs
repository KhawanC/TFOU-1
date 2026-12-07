// The Fix Of Us Part I - janela de instalacao (Inject / Remove).
//
// O exe carrega dentro de si o instalar.ps1, o d3d12.dll e o tlou-fix.ini (recursos embutidos).
// Ao injetar: extrai esses arquivos em %LOCALAPPDATA%\TheFixOfUs\app, baixa os pacotes de terceiros
// dos releases oficiais no GitHub (SHA-256 conferido), extrai com o tar.exe do Windows e roda o
// instalar.ps1. Ao remover: roda o instalar.ps1 -Remover. Toda a logica de instalacao (checagem
// da build, backups, restauracao) continua no instalar.ps1.
//
// Compilado pelo build.ps1 com o csc do .NET Framework 4.x (C# 5: sem $"" nem ?.).
using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Net;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Forms;

[assembly: AssemblyTitle("The Fix Of Us Part I")]
[assembly: AssemblyProduct("The Fix Of Us Part I")]
[assembly: AssemblyVersion("0.3.0.0")]

namespace TheFixOfUs
{
    class Pacote
    {
        public string Pasta, Url, Sha256, Confere;
        public Pacote(string pasta, string url, string sha, string confere) { Pasta = pasta; Url = url; Sha256 = sha; Confere = confere; }
        public string Arquivo { get { return Url.Substring(Url.LastIndexOf('/') + 1); } }
    }

    class Janela : Form
    {
        const string Versao = "0.3.0";
        const string AppId = "1888930";
        const string BuildSuportada = "18995818";
        const string PastaJogo = "The Last of Us Part I";

        static readonly Pacote Shadcomp = new Pacote("shadcomp-1.9.2",
            "https://github.com/ShyVortex/tlou-reduce-shadcomp/releases/download/v1.9.2/TLOU_reduce_shadcomp-1.9.2.zip",
            "1595dded4e6a53e2d0033350117dba6eec8a1e901a4e420b445db1ae7102947f", @"Windows\tlou-i.exe");
        static readonly Pacote OptiScaler = new Pacote("optiscaler-0.9.5",
            "https://github.com/optiscaler/OptiScaler/releases/download/v0.9.5/Optiscaler_0.9.5-final.20261116.7z",
            "77e3ed76bed04e1fb32bacb5a72799ff172f3da22ed5231c0cf3e84fe6761662", @"OptiScaler.dll");
        static readonly Pacote Dlss = new Pacote("dlss-310.9.16",
            "https://raw.githubusercontent.com/NVIDIA/DLSS/v310.9.16/lib/Windows_x86_64/rel/nvngx_dlss.dll",
            "d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e", @"nvngx_dlss.dll");
        const string CybBase = "https://github.com/zgauthier2000/fsr4-shader-performance-overrides/releases/download/dll-2026-11-22/";
        const string CybConfere = @"exact\amd_fidelityfx_upscaler_dx12.dll";
        static Pacote Cyboman(string placa)
        {
            switch (placa)
            {
                case "rx6000": return new Pacote("fsr4-cyboman-rx6000-2026-11-22", CybBase + "fsr4.1.2-cyboman-rx6000-2026-11-22.7z",
                    "4dfb9c0cec1267aae759ed787aaac70d5dd0ef1a8125fcb8cef259bcc24f0181", CybConfere);
                case "igpu-rdna3": return new Pacote("fsr4-cyboman-igpu-rdna3-2026-11-22", CybBase + "fsr4.1.2-igpu-cyboman-rdna3-2026-11-22.7z",
                    "0443047f44cbfb9670dbc719e069df77be37cabcde02b76176d59f682d79091d", CybConfere);
                case "igpu-rdna2": return new Pacote("fsr4-cyboman-igpu-rdna2-2026-11-22", CybBase + "fsr4.1.2-igpu-cyboman-rdna2-2026-11-22.7z",
                    "8dd65d22b20f968f0d6529716cbcd05b12ca93d8e543f1e878fc5e08bbb1099c", CybConfere);
                default: return new Pacote("fsr4-cyboman-2026-11-22", CybBase + "fsr4.1.2-cyboman-rx7000-2026-11-22.7z",
                    "bcd719dca0bfb791aec8987bad796eceb65fc887b3d1d45a4969d7b55e6f195d", CybConfere);
            }
        }

        // ---------- placa de video -> upscaler ----------
        class Escolha { public string Placa = "", Modo = "nativo", Variante = "", Descricao = "the game's own upscaler"; public int Nota; }

        static Escolha Classificar(string nome)
        {
            var e = new Escolha { Placa = nome };
            Match m;
            if (Regex.IsMatch(nome, "NVIDIA", RegexOptions.IgnoreCase))
            {
                e.Nota = 3;
                if (Regex.IsMatch(nome, @"\bRTX\b", RegexOptions.IgnoreCase)) { e.Modo = "dlss"; e.Descricao = "DLSS 4 (newest DLSS, transformer model)"; }
            }
            else if (Regex.IsMatch(nome, "AMD|Radeon", RegexOptions.IgnoreCase))
            {
                e.Nota = 1;
                if ((m = Regex.Match(nome, @"\b(?:RX|W)\s*(\d)\d{2,3}", RegexOptions.IgnoreCase)).Success)
                {
                    e.Nota = 3;
                    switch (m.Groups[1].Value)
                    {
                        case "9": e.Modo = "fsr4"; e.Descricao = "FSR 4 (AMD official)"; break;
                        case "7": e.Modo = "cyboman"; e.Variante = "rx7000"; e.Descricao = "FSR 4.1.2 (RX 7000 build)"; break;
                        case "6": e.Modo = "cyboman"; e.Variante = "rx6000"; e.Descricao = "FSR 4.1.2 (RX 6000 build)"; break;
                    }
                }
                else if ((m = Regex.Match(nome, @"Radeon\D*(\d)\d0M|Radeon\D*80[46]0S", RegexOptions.IgnoreCase)).Success)
                {
                    e.Nota = 2;
                    string d = m.Groups[1].Success ? m.Groups[1].Value : "8";
                    if (d == "7" || d == "8") { e.Modo = "cyboman"; e.Variante = "igpu-rdna3"; e.Descricao = "FSR 4.1.2 (integrated RDNA 3 build)"; }
                    else if (d == "6") { e.Modo = "cyboman"; e.Variante = "igpu-rdna2"; e.Descricao = "FSR 4.1.2 (integrated RDNA 2 build)"; }
                }
            }
            return e;
        }

        // A placa dedicada ganha da integrada quando ha mais de uma.
        static Escolha DetectarPlaca()
        {
            Escolha melhor = new Escolha { Placa = "unknown GPU" };
            try
            {
                using (var s = new System.Management.ManagementObjectSearcher("SELECT Name FROM Win32_VideoController"))
                    foreach (System.Management.ManagementBaseObject o in s.Get())
                    {
                        string nome = Convert.ToString(o["Name"]);
                        if (string.IsNullOrEmpty(nome)) continue;
                        Escolha e = Classificar(nome);
                        if (e.Nota > melhor.Nota || melhor.Placa == "unknown GPU") melhor = e;
                    }
            }
            catch { }
            return melhor;
        }

        readonly Escolha placa = DetectarPlaca();

        readonly string dados = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "TheFixOfUs");
        TextBox caminho, log;
        Label estado;
        Button injetar, remover, procurar;
        ProgressBar barra;

        Janela()
        {
            Text = "The Fix Of Us Part I " + Versao;
            AutoScaleMode = AutoScaleMode.Dpi;
            AutoScaleDimensions = new SizeF(96F, 96F);
            ClientSize = new Size(560, 420);
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            Font = new Font("Segoe UI", 9F);
            try { Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch { }

            var titulo = new Label { Text = "The Fix Of Us Part I", Font = new Font("Segoe UI Semibold", 15F), AutoSize = true, Location = new Point(16, 12) };
            ClientSize = new Size(560, 440);
            var sub = new Label { Text = "Stutter and performance fix for The Last of Us Part I (Steam).", AutoSize = true, ForeColor = SystemColors.GrayText, Location = new Point(18, 44) };
            var rotulo = new Label { Text = "Game folder:", AutoSize = true, Location = new Point(18, 76) };
            caminho = new TextBox { Location = new Point(18, 96), Width = 432 };
            procurar = new Button { Text = "Browse...", Location = new Point(458, 94), Width = 84, Height = 26 };
            estado = new Label { Location = new Point(18, 128), Size = new Size(524, 54) };
            injetar = new Button { Text = "Inject", Location = new Point(18, 188), Size = new Size(258, 44), Font = new Font("Segoe UI Semibold", 11F) };
            remover = new Button { Text = "Remove", Location = new Point(284, 188), Size = new Size(258, 44), Font = new Font("Segoe UI Semibold", 11F) };
            barra = new ProgressBar { Location = new Point(18, 242), Size = new Size(524, 10), Visible = false };
            log = new TextBox { Location = new Point(18, 260), Size = new Size(524, 164), Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, Font = new Font("Consolas", 8.5F), BackColor = SystemColors.Window };
            Controls.AddRange(new Control[] { titulo, sub, rotulo, caminho, procurar, estado, injetar, remover, barra, log });

            procurar.Click += delegate { Procurar(); };
            caminho.TextChanged += delegate { AtualizarEstado(); };
            injetar.Click += delegate { Executar(true); };
            remover.Click += delegate { Executar(false); };

            caminho.Text = AcharJogo() ?? "";
            ActiveControl = injetar;
            if (caminho.Text == "") Escrever("Game not found automatically. Click Browse and pick the game folder.");
        }

        // ---------- caminho do jogo ----------
        static string AcharJogo()
        {
            try
            {
                string steam = Microsoft.Win32.Registry.GetValue(@"HKEY_CURRENT_USER\Software\Valve\Steam", "SteamPath", null) as string;
                if (string.IsNullOrEmpty(steam)) return null;
                steam = steam.Replace('/', '\\');
                var bibliotecas = new System.Collections.Generic.List<string> { steam };
                string vdf = Path.Combine(steam, @"steamapps\libraryfolders.vdf");
                if (File.Exists(vdf))
                    foreach (Match m in Regex.Matches(File.ReadAllText(vdf), "\"path\"\\s+\"([^\"]+)\""))
                        bibliotecas.Add(m.Groups[1].Value.Replace(@"\\", @"\"));
                foreach (string b in bibliotecas)
                {
                    string jogo = Path.Combine(b, @"steamapps\common\" + PastaJogo);
                    if (File.Exists(Path.Combine(jogo, "tlou-i.exe"))) return jogo;
                }
            }
            catch { }
            return null;
        }

        void Procurar()
        {
            using (var d = new FolderBrowserDialog { Description = "Select the \"" + PastaJogo + "\" folder (the one with tlou-i.exe)", ShowNewFolderButton = false })
            {
                if (Directory.Exists(caminho.Text)) d.SelectedPath = caminho.Text;
                if (d.ShowDialog(this) == DialogResult.OK) caminho.Text = d.SelectedPath;
            }
        }

        static string LerBuild(string jogo)
        {
            try
            {
                string acf = Path.GetFullPath(Path.Combine(jogo, @"..\..\appmanifest_" + AppId + ".acf"));
                if (!File.Exists(acf)) return null;
                Match m = Regex.Match(File.ReadAllText(acf), "\"buildid\"\\s+\"(\\d+)\"");
                return m.Success ? m.Groups[1].Value : null;
            }
            catch { return null; }
        }

        static bool Contem(string arq, string marca)
        {
            try { return File.Exists(arq) && Encoding.ASCII.GetString(File.ReadAllBytes(arq)).Contains(marca); }
            catch { return false; }
        }

        bool JogoValido { get { return File.Exists(Path.Combine(caminho.Text.Trim(), "tlou-i.exe")); } }

        void AtualizarEstado()
        {
            string jogo = caminho.Text.Trim();
            if (!JogoValido)
            {
                estado.ForeColor = Color.Firebrick;
                estado.Text = "tlou-i.exe not found in this folder.";
            }
            else
            {
                string build = LerBuild(jogo);
                bool instalado = Contem(Path.Combine(jogo, "d3d12.dll"), "TlouFixVersion");
                string b = build == null ? "Steam build unknown" :
                           build == BuildSuportada ? "Steam build " + build + " (supported)" :
                           "Steam build " + build + " - NOT supported (needs " + BuildSuportada + ")";
                estado.ForeColor = build == null || build == BuildSuportada ? SystemColors.ControlText : Color.Firebrick;
                estado.Text = b + "\r\nGPU: " + placa.Placa + "  ->  upscaler: " + placa.Descricao +
                              "\r\nFix: " + (instalado ? "INSTALLED" : "not installed");
            }
            bool livre = !barra.Visible;
            injetar.Enabled = remover.Enabled = livre && JogoValido;
        }

        // ---------- log / interface ----------
        void Escrever(string t)
        {
            if (InvokeRequired) { BeginInvoke(new Action<string>(Escrever), t); return; }
            log.AppendText(t + "\r\n");
        }

        void Progresso(int pct)
        {
            if (InvokeRequired) { BeginInvoke(new Action<int>(Progresso), pct); return; }
            barra.Style = pct < 0 ? ProgressBarStyle.Marquee : ProgressBarStyle.Continuous;
            if (pct >= 0) barra.Value = Math.Min(100, pct);
        }

        void Ocupado(bool sim)
        {
            if (InvokeRequired) { BeginInvoke(new Action<bool>(Ocupado), sim); return; }
            barra.Visible = sim;
            procurar.Enabled = caminho.Enabled = !sim;
            UseWaitCursor = sim;
            AtualizarEstado();
        }

        void Executar(bool instalar)
        {
            string jogo = caminho.Text.Trim();
            if (Process.GetProcessesByName("tlou-i").Length > 0 || Process.GetProcessesByName("tlou-i-l").Length > 0)
            {
                MessageBox.Show(this, "Close the game first.", Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return;
            }
            if (instalar)
            {
                string build = LerBuild(jogo);
                if (build != null && build != BuildSuportada)
                {
                    MessageBox.Show(this, "This game version (build " + build + ") is not supported.\nThe fix only works on Steam build " + BuildSuportada + ".", Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
                    return;
                }
            }
            log.Clear();
            Ocupado(true);
            new Thread(delegate ()
            {
                bool ok = false;
                try { ok = instalar ? Injetar(jogo) : Remover(jogo); }
                catch (Exception e) { Escrever("ERROR: " + e.Message); }
                Ocupado(false);
                BeginInvoke(new Action(delegate
                {
                    if (ok && instalar)
                        MessageBox.Show(this, "Done! Start the game from Steam.\n\n" + DicaUpscaler() +
                            "The first load of each act takes longer while shaders are compiled.", Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
                    else if (ok)
                        MessageBox.Show(this, "The game is back to its original files.", Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
                    else
                        MessageBox.Show(this, "Something went wrong. See the log in the window.\nNothing is left half-installed: original files are only replaced after the checks pass.", Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
                }));
            }) { IsBackground = true }.Start();
        }

        // ---------- injetar / remover ----------
        string DicaUpscaler()
        {
            switch (placa.Modo)
            {
                case "dlss": return "In the game settings, set the upscaler to NVIDIA DLSS. It now runs the newest DLSS model (press Insert in game to open the OptiScaler menu).\n\n";
                case "nativo": return "Use the upscaler in the game settings as usual.\n\n";
                default: return "In the game settings, set the upscaler to AMD FSR. OptiScaler turns it into FSR 4 (press Insert in game to open its menu).\n\n";
            }
        }

        bool Injetar(string jogo)
        {
            string app = ExtrairApp();
            string terceiros = Path.Combine(dados, "terceiros");
            Escrever("GPU: " + placa.Placa + " -> " + placa.Descricao);
            var pacotes = new System.Collections.Generic.List<Pacote> { Shadcomp };
            if (placa.Modo != "nativo") pacotes.Add(OptiScaler);
            if (placa.Modo == "cyboman") pacotes.Add(Cyboman(placa.Variante));
            if (placa.Modo == "dlss") pacotes.Add(Dlss);
            foreach (Pacote p in pacotes) PrepararPacote(p, terceiros);
            Escrever("Installing...");
            string args = "-Upscaler " + placa.Modo + (placa.Modo == "cyboman" ? " -Placa " + placa.Variante + " -Fsr4 exact" : "");
            return RodarInstalador(app, args + " -Terceiros \"" + terceiros + "\" -Jogo \"" + jogo + "\"");
        }

        bool Remover(string jogo)
        {
            string app = ExtrairApp();
            Escrever("Removing...");
            return RodarInstalador(app, "-Remover -Jogo \"" + jogo + "\"");
        }

        // Copia os recursos embutidos para a estrutura que o instalar.ps1 espera.
        string ExtrairApp()
        {
            string app = Path.Combine(dados, "app");
            Directory.CreateDirectory(Path.Combine(app, "bin"));
            string[,] mapa = { { "instalar.ps1", "instalar.ps1" }, { "tlou-fix.ini", "tlou-fix.ini" }, { "d3d12.dll", @"bin\d3d12.dll" } };
            Assembly a = Assembly.GetExecutingAssembly();
            for (int i = 0; i < mapa.GetLength(0); i++)
                using (Stream s = a.GetManifestResourceStream(mapa[i, 0]))
                using (FileStream f = File.Create(Path.Combine(app, mapa[i, 1])))
                    s.CopyTo(f);
            return app;
        }

        void PrepararPacote(Pacote p, string terceiros)
        {
            string pasta = Path.Combine(terceiros, p.Pasta);
            string extraido = Path.Combine(pasta, "extraido");
            if (File.Exists(Path.Combine(extraido, p.Confere))) { Escrever(p.Arquivo + ": already downloaded"); return; }
            Directory.CreateDirectory(pasta);
            bool soDll = p.Arquivo.EndsWith(".dll", StringComparison.OrdinalIgnoreCase);   // DLL avulso: nada a extrair
            if (soDll) Directory.CreateDirectory(extraido);
            string arq = soDll ? Path.Combine(extraido, p.Arquivo) : Path.Combine(pasta, p.Arquivo);
            if (!File.Exists(arq) || Sha256(arq) != p.Sha256)
            {
                Escrever("Downloading " + p.Arquivo + "...");
                Baixar(p.Url, arq);
                string h = Sha256(arq);
                if (h != p.Sha256)
                {
                    File.Delete(arq);
                    throw new Exception(p.Arquivo + ": SHA-256 does not match (got " + h + "). Download deleted.");
                }
            }
            if (soDll) return;
            Escrever("Extracting " + p.Arquivo + "...");
            Progresso(-1);
            if (Directory.Exists(extraido)) Directory.Delete(extraido, true);
            Directory.CreateDirectory(extraido);
            string tar = Path.Combine(Environment.SystemDirectory, "tar.exe");
            int codigo = Rodar(tar, "-xf \"" + arq + "\" -C \"" + extraido + "\"", null);
            if (codigo != 0 || !File.Exists(Path.Combine(extraido, p.Confere)))
                throw new Exception("could not extract " + p.Arquivo + " (tar exit code " + codigo + ").");
        }

        void Baixar(string url, string destino)
        {
            ServicePointManager.SecurityProtocol = (SecurityProtocolType)3072; // TLS 1.2
            var req = (HttpWebRequest)WebRequest.Create(url);
            req.UserAgent = "TheFixOfUs/" + Versao;
            string tmp = destino + ".part";
            using (var resp = (HttpWebResponse)req.GetResponse())
            using (Stream s = resp.GetResponseStream())
            using (FileStream f = File.Create(tmp))
            {
                long total = resp.ContentLength, lido = 0;
                byte[] buf = new byte[1 << 16];
                int n, ultimo = -1;
                while ((n = s.Read(buf, 0, buf.Length)) > 0)
                {
                    f.Write(buf, 0, n);
                    lido += n;
                    if (total > 0)
                    {
                        int pct = (int)(lido * 100 / total);
                        if (pct != ultimo) { Progresso(pct); ultimo = pct; }
                    }
                }
            }
            if (File.Exists(destino)) File.Delete(destino);
            File.Move(tmp, destino);
        }

        static string Sha256(string arq)
        {
            using (var sha = SHA256.Create())
            using (FileStream f = File.OpenRead(arq))
                return BitConverter.ToString(sha.ComputeHash(f)).Replace("-", "").ToLowerInvariant();
        }

        bool RodarInstalador(string app, string args)
        {
            Progresso(-1);
            string ps = Path.Combine(Environment.SystemDirectory, @"WindowsPowerShell\v1.0\powershell.exe");
            int codigo = Rodar(ps, "-NoProfile -ExecutionPolicy Bypass -File \"" + Path.Combine(app, "instalar.ps1") + "\" " + args, Escrever);
            return codigo == 0;
        }

        static int Rodar(string exe, string args, Action<string> saida)
        {
            var psi = new ProcessStartInfo(exe, args)
            {
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
            };
            Encoding oem = Encoding.GetEncoding(System.Globalization.CultureInfo.CurrentCulture.TextInfo.OEMCodePage);
            psi.StandardOutputEncoding = oem;
            psi.StandardErrorEncoding = oem;
            using (Process p = Process.Start(psi))
            {
                p.OutputDataReceived += delegate (object o, DataReceivedEventArgs e) { if (e.Data != null && saida != null) saida(e.Data); };
                p.ErrorDataReceived += delegate (object o, DataReceivedEventArgs e) { if (e.Data != null && saida != null && e.Data.Trim() != "") saida(e.Data); };
                p.BeginOutputReadLine();
                p.BeginErrorReadLine();
                p.WaitForExit();
                return p.ExitCode;
            }
        }

        [DllImport("user32.dll")] static extern bool SetProcessDPIAware();

        [STAThread]
        static void Main()
        {
            try { SetProcessDPIAware(); } catch { }
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new Janela());
        }
    }
}
