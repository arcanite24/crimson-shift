using System.Text;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using CrimsonShift.Launcher.Setup;

namespace CrimsonShift.Launcher.Desktop;

public partial class MainWindow : Window
{
    private enum Mode { Loading, Setup, Installing, Ready, Playing }
    private enum Panel { None, Settings, Wheel, Content, Saves, Android }

    private Installation? _installation;
    private string? _disc1Source;
    private string? _disc2Source;
    private string? _titleUpdateSource;
    private string? _dlcSourceDir;
    private Mode _mode = Mode.Loading;
    private Panel _panel = Panel.None;
    private CancellationTokenSource? _cancel;
    private readonly StringBuilder _log = new();
    private StreamWriter? _sessionLog;
    private bool _busy;
    private bool _updateChecked;
    private readonly List<string> _portableNotes = [];

    public MainWindow()
    {
        InitializeComponent();
        VersionText.Text = $"Crimson Shift {Installation.Version} · Forza Motorsport 4 TU4 · Independent clean-room project";
        AddHandler(DragDrop.DropEvent, OnDrop);
        AddHandler(DragDrop.DragOverEvent, OnDragOver);
        AddHandler(DragDrop.DragLeaveEvent, (_, _) => DropOverlay.IsVisible = false);
        Opened += async (_, _) => await LoadAsync();
    }

    private IBrush Brush(string key) => (IBrush)this.FindResource(key)!;

    private async Task LoadAsync(string? installRoot = null)
    {
        _busy = true;
        IsEnabled = false;
        try
        {
            if (Installation.PortableRequested) _portableNotes.AddRange(Installation.PreparePortable());
            _installation = await Installation.OpenAsync(installRoot);
        }
        catch (Exception error)
        {
            Headline.Text = Installation.PortableRequested && error is IOException
                ? "Portable folder is not writable" : "Setup error";
            Subhead.Text = error.Message;
            SetupPanel.IsVisible = false;
            PrimaryButton.IsVisible = false;
            return;
        }
        finally
        {
            _busy = false;
            IsEnabled = true;
        }

        StartSessionLog();
        foreach (var note in _portableNotes) AppendLog(note);
        _portableNotes.Clear();
        AppendLog($"Launcher root: {_installation.Root}");
        AppendLog($"Data root: {_installation.DataRoot}");
        AppendLog($"Game binary: {_installation.Executable}");

        if (!_updateChecked)
        {
            _updateChecked = true;
            _ = StartUpdateCheckAsync();
        }

        ShowInstallLocation();
        RefreshSetupChecks();
        ShowMode(_installation.IsReady() ? Mode.Ready : Mode.Setup);
    }

    private void RefreshSetupChecks()
    {
        if (_installation is null) return;
        var st = _installation.Status();
        if (st.Disc1Ready) Disc1Text.Text = "1. Disc 1 (USA 1.0, MediaID 26FF1101) verified ✓";
        if (st.TitleUpdateReady) Tu4Text.Text = "2. Title Update v4 (tu00000008_00000000) verified ✓";
        if (st.Disc2Ready || st.DlcPackCount > 0)
            Disc2Text.Text = $"3. Disc 2: {st.Disc2PackCount} pack(s) · Marketplace DLC: {st.DlcPackCount} pack(s) ✓";
    }

    private void ShowInstallLocation()
    {
        if (_installation is null) return;
        InstallText.Text = Installation.PortableRequested
            ? $"Portable mode: {Installation.PortableRoot} (everything stays in this folder)."
            : $"Installs FM4 game data to {_installation.DataRoot} (no compilers required).";
        ChooseInstallRootButton.IsVisible = _installation.CanChooseInstallRoot;
    }

    private void ShowMode(Mode mode)
    {
        _mode = mode;
        SetupPanel.IsVisible = mode == Mode.Setup;
        PrimaryButton.IsVisible = true;
        NavPanel.IsVisible = mode == Mode.Ready;
        if (mode != Mode.Ready) ShowPanel(Panel.None);
        CancelButton.IsVisible = mode is Mode.Installing or Mode.Playing;
        if (mode is Mode.Installing or Mode.Playing) ProgressPanel.IsVisible = true;
        StatusText.Foreground = Brush("MutedBrush");

        switch (mode)
        {
            case Mode.Setup:
                Headline.Text = "Set up Forza Motorsport 4";
                Subhead.Text = "1-Click import for Disc 1 (USA 1.0), Title Update v4, Disc 2, and Marketplace DLC. Prebuilt binaries — no compilers needed.";
                if (_installation is { } inst)
                {
                    var st = inst.Status();
                    if (st.Disc1Ready && !st.TitleUpdateReady)
                    {
                        Headline.Text = "Import Title Update v4";
                        Subhead.Text = "Disc 1 is verified. Select tu00000008_00000000 (or its ZIP/folder) to finish setup.";
                    }
                    else if (!File.Exists(inst.Executable))
                    {
                        Headline.Text = "Game binary missing";
                        Subhead.Text = $"Expected {Path.GetFileName(inst.Executable)} beside the launcher. Re-extract the Crimson Shift release archive.";
                    }
                }
                PrimaryButton.Content = "Install and Play";
                break;
            case Mode.Installing:
                Headline.Text = "Importing Forza Motorsport 4";
                Subhead.Text = "Verifying SHA-256 hashes and extracting Disc 1, Title Update v4, Disc 2, and DLC.";
                PrimaryButton.Content = "Installing…";
                break;
            case Mode.Ready:
                Headline.Text = "Ready to Race";
                UpdateSummary();
                PrimaryButton.Content = "▶  Play Forza Motorsport 4";
                ProgressPanel.IsVisible = false;
                break;
            case Mode.Playing:
                Headline.Text = "Racing";
                Subhead.Text = "Crimson Shift is running in its own window (press F6 in-game for live settings).";
                PrimaryButton.Content = "Running…";
                break;
        }
        UpdateActions();
    }

    private void ShowPanel(Panel panel)
    {
        if (_panel == Panel.Android && panel != Panel.Android) StopAndroidShare();
        _panel = panel;
        SettingsPanel.IsVisible = panel == Panel.Settings;
        WheelPanel.IsVisible = panel == Panel.Wheel;
        ContentPanel.IsVisible = panel == Panel.Content;
        SavesPanel.IsVisible = panel == Panel.Saves;
        AndroidPanel.IsVisible = panel == Panel.Android;

        SetSelected(SettingsButton, panel == Panel.Settings);
        SetSelected(WheelButton, panel == Panel.Wheel);
        SetSelected(ContentButton, panel == Panel.Content);
        SetSelected(SavesButton, panel == Panel.Saves);
        SetSelected(AndroidButton, panel == Panel.Android);
    }

    private static void SetSelected(Button button, bool selected)
    {
        if (selected) button.Classes.Add("selected");
        else button.Classes.Remove("selected");
    }

    private void ClosePanel_Click(object? sender, RoutedEventArgs e) => ShowPanel(Panel.None);

    private async void SettingsButton_Click(object? sender, RoutedEventArgs e)
    {
        if (_panel == Panel.Settings) { ShowPanel(Panel.None); return; }
        ShowPanel(Panel.Settings);
        await LoadSettingsAsync();
    }

    private void WheelButton_Click(object? sender, RoutedEventArgs e)
    {
        if (_panel == Panel.Wheel) { ShowPanel(Panel.None); return; }
        ShowPanel(Panel.Wheel);
        LoadWheelSettings();
    }

    private void ContentButton_Click(object? sender, RoutedEventArgs e)
    {
        if (_panel == Panel.Content) { ShowPanel(Panel.None); return; }
        ShowPanel(Panel.Content);
        RefreshContentPanel();
    }

    private void SavesButton_Click(object? sender, RoutedEventArgs e)
    {
        if (_panel == Panel.Saves) { ShowPanel(Panel.None); return; }
        ShowPanel(Panel.Saves);
        RefreshSavesPanel();
    }

    private async void AndroidButton_Click(object? sender, RoutedEventArgs e)
    {
        if (_panel == Panel.Android) { ShowPanel(Panel.None); return; }
        ShowPanel(Panel.Android);
        await LoadAndroidPanelAsync();
    }

    private void UpdateActions()
    {
        var canInstall = false;
        if (_installation is { } inst && File.Exists(inst.Executable))
        {
            var st = inst.Status();
            var needDisc1 = !st.Disc1Ready;
            var needTu4 = !st.TitleUpdateReady;
            canInstall = (!needDisc1 || _disc1Source is not null)
                         && (!needTu4 || _titleUpdateSource is not null)
                         && OwnershipCheck.IsChecked == true;
        }
        PrimaryButton.IsEnabled = !_busy && _mode switch
        {
            Mode.Setup => canInstall,
            Mode.Ready => true,
            _ => false,
        };
        NavPanel.IsEnabled = !_busy;
        BrowseDisc1Button.IsEnabled = BrowseAllFolderButton.IsEnabled =
            BrowseTu4Button.IsEnabled = BrowseTu4FolderButton.IsEnabled =
            BrowseDisc2Button.IsEnabled = BrowseDlcDirButton.IsEnabled =
            ChooseInstallRootButton.IsEnabled = !_busy;
    }

    private void SetBusy(bool busy)
    {
        _busy = busy;
        UpdateActions();
    }

    private void UpdateSummary()
    {
        if (_installation is null) return;
        var map = TomlConfig.ReadFlat(_installation.ConfigPath);
        var st = _installation.Status();
        var renderer = map.TryGetValue("crimson_native_renderer", out var r) &&
                       string.Equals(r, "xenos", StringComparison.OrdinalIgnoreCase)
            ? "Xenos" : "Native ForzaTech";
        var stage = map.TryGetValue("crimson_native_renderer_bypass_stage", out var s) ? $"Stage {s}" : "Stage 5";
        var quality = map.TryGetValue("crimson_native_renderer_quality", out var q) ? q switch
        {
            "0" => "Low", "1" => "Medium", "2" => "High", "3" => "Ultra", "6" => "Next-Gen", _ => "Retail Pure",
        } : "Retail Pure";
        var upscaler = map.TryGetValue("present_effect", out var u) && !string.IsNullOrEmpty(u) ? u.ToUpperInvariant() : "NATIVE";
        Subhead.Text = $"{renderer} · {stage} · {quality} · {upscaler} · TU4 · Disc 2: {st.Disc2PackCount} packs · DLC: {st.DlcPackCount} packs";
    }

    private void ApplyScannedPath(string path)
    {
        if (Directory.Exists(path))
        {
            var scan = GameInstaller.ScanFolder(path);
            if (scan.Disc1Source is not null)
            {
                _disc1Source = scan.Disc1Source;
                Disc1Text.Text = $"1. Disc 1: {Path.GetFileName(Path.TrimEndingDirectorySeparator(scan.Disc1Source))}";
            }
            if (scan.TitleUpdateSource is not null)
            {
                _titleUpdateSource = scan.TitleUpdateSource;
                Tu4Text.Text = $"2. TU v4: {Path.GetFileName(Path.TrimEndingDirectorySeparator(scan.TitleUpdateSource))}";
            }
            if (scan.Disc2Source is not null) _disc2Source = scan.Disc2Source;
            if (scan.DlcDirectory is not null) _dlcSourceDir = scan.DlcDirectory;
            if (_disc2Source is not null || _dlcSourceDir is not null)
            {
                Disc2Text.Text = $"3. Disc 2: {(_disc2Source is not null ? Path.GetFileName(Path.TrimEndingDirectorySeparator(_disc2Source)) : "none")}" +
                                 $" · DLC: {(scan.DlcCount > 0 ? $"{scan.DlcCount} pack(s)" : "none")}";
            }
            foreach (var note in scan.Notes) AppendLog(note);
        }
        else if (File.Exists(path))
        {
            if (GameInstaller.IsTitleUpdateFile(path))
            {
                _titleUpdateSource = path;
                Tu4Text.Text = $"2. TU v4: {Path.GetFileName(path)}";
            }
            else if (GameInstaller.IsIsoFile(path))
            {
                var discNum = GameInstaller.DetectDiscNumberFromIso(path);
                if (discNum == 2)
                {
                    _disc2Source = path;
                    Disc2Text.Text = $"3. Disc 2 ISO: {Path.GetFileName(path)}";
                }
                else
                {
                    _disc1Source = path;
                    Disc1Text.Text = $"1. Disc 1 ISO: {Path.GetFileName(path)}";
                    if (Path.GetDirectoryName(path) is { } parent)
                    {
                        var scan = GameInstaller.ScanFolder(parent);
                        if (_titleUpdateSource is null && scan.TitleUpdateSource is not null)
                        {
                            _titleUpdateSource = scan.TitleUpdateSource;
                            Tu4Text.Text = $"2. TU v4 (auto-detected): {Path.GetFileName(scan.TitleUpdateSource)}";
                        }
                        if (_disc2Source is null && scan.Disc2Source is not null)
                        {
                            _disc2Source = scan.Disc2Source;
                            Disc2Text.Text = $"3. Disc 2 (auto-detected): {Path.GetFileName(scan.Disc2Source)}";
                        }
                    }
                }
            }
        }
        UpdateActions();
    }

    private async void BrowseDisc1_Click(object? sender, RoutedEventArgs e)
    {
        var files = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "Choose Forza Motorsport 4 (USA 1.0) Disc 1 ISO",
            AllowMultiple = false,
            FileTypeFilter = [new FilePickerFileType("Xbox 360 ISO") { Patterns = ["*.iso", "*.ISO"] }, FilePickerFileTypes.All],
        });
        if (files.Count > 0 && files[0].TryGetLocalPath() is { } path) ApplyScannedPath(path);
    }

    private async void BrowseAllFolder_Click(object? sender, RoutedEventArgs e)
    {
        var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            { Title = "Choose folder containing FM4 Disc 1, Disc 2, TU v4, and/or DLC", AllowMultiple = false });
        if (folders.Count > 0 && folders[0].TryGetLocalPath() is { } path) ApplyScannedPath(path);
    }

    private async void BrowseTu4_Click(object? sender, RoutedEventArgs e)
    {
        var files = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "Choose FM4 Title Update v4 (tu00000008_00000000 or ZIP)",
            AllowMultiple = false,
            FileTypeFilter = [FilePickerFileTypes.All],
        });
        if (files.Count > 0 && files[0].TryGetLocalPath() is { } path)
        {
            _titleUpdateSource = path;
            Tu4Text.Text = $"2. TU v4: {Path.GetFileName(path)}";
            UpdateActions();
        }
    }

    private async void BrowseTu4Folder_Click(object? sender, RoutedEventArgs e)
    {
        var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            { Title = "Choose folder containing FM4 Title Update v4", AllowMultiple = false });
        if (folders.Count > 0 && folders[0].TryGetLocalPath() is { } path)
        {
            _titleUpdateSource = path;
            Tu4Text.Text = $"2. TU v4 folder: {Path.GetFileName(Path.TrimEndingDirectorySeparator(path))}";
            UpdateActions();
        }
    }

    private async void BrowseDisc2_Click(object? sender, RoutedEventArgs e)
    {
        var files = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "Choose Forza Motorsport 4 Disc 2 (Content Disc) ISO",
            AllowMultiple = false,
            FileTypeFilter = [new FilePickerFileType("Xbox 360 ISO") { Patterns = ["*.iso", "*.ISO"] }, FilePickerFileTypes.All],
        });
        if (files.Count > 0 && files[0].TryGetLocalPath() is { } path)
        {
            _disc2Source = path;
            Disc2Text.Text = $"3. Disc 2 ISO: {Path.GetFileName(path)}" + (_dlcSourceDir is not null ? " · DLC folder selected" : "");
            UpdateActions();
        }
    }

    private async void BrowseDlcDir_Click(object? sender, RoutedEventArgs e)
    {
        var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            { Title = "Choose folder containing FM4 Marketplace DLC STFS packages", AllowMultiple = false });
        if (folders.Count > 0 && folders[0].TryGetLocalPath() is { } path)
        {
            _dlcSourceDir = path;
            Disc2Text.Text = $"3. Disc 2: {(_disc2Source is not null ? Path.GetFileName(_disc2Source) : "optional")} · DLC folder: {Path.GetFileName(Path.TrimEndingDirectorySeparator(path))}";
            UpdateActions();
        }
    }

    private List<string>? DroppedPaths(DragEventArgs e)
    {
        var paths = e.DataTransfer.TryGetFiles()?.Select(item => item.TryGetLocalPath()).OfType<string>()
            .Where(path => File.Exists(path) || Directory.Exists(path)).ToList();
        return paths is { Count: > 0 } ? paths : null;
    }

    private bool AcceptsDrop => !_busy && (_mode == Mode.Setup || (_mode == Mode.Ready && _panel == Panel.Content));

    private void OnDragOver(object? sender, DragEventArgs e)
    {
        var accepted = AcceptsDrop && DroppedPaths(e) is not null;
        e.DragEffects = accepted ? DragDropEffects.Copy : DragDropEffects.None;
        DropOverlayText.Text = _mode == Mode.Setup
            ? "Drop FM4 Disc 1, Disc 2, TU v4, or a folder holding all of them"
            : "Drop FM4 Disc 2 ISO or Marketplace DLC folder";
        DropOverlay.IsVisible = accepted;
    }

    private async void OnDrop(object? sender, DragEventArgs e)
    {
        DropOverlay.IsVisible = false;
        if (!AcceptsDrop || DroppedPaths(e) is not { } paths) return;
        if (_mode == Mode.Setup)
        {
            foreach (var p in paths) ApplyScannedPath(p);
        }
        else if (_panel == Panel.Content)
        {
            foreach (var p in paths)
            {
                if (GameInstaller.IsIsoFile(p)) await RunDisc2ImportAsync(p);
                else if (Directory.Exists(p)) await RunDlcImportAsync(p);
            }
        }
    }

    private void Ownership_Changed(object? sender, RoutedEventArgs e) => UpdateActions();

    private async void ChooseInstallRoot_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is not { CanChooseInstallRoot: true } || _busy) return;
        var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            { Title = "Choose the Crimson Shift data folder", AllowMultiple = false });
        if (folders.Count == 0 || folders[0].TryGetLocalPath() is not { } folder) return;
        AppendLog($"Installing game data to {folder}.");
        await LoadAsync(folder);
    }

    private async void Primary_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null || _busy) return;
        if (_mode == Mode.Setup) await InstallGameAsync();
        else if (_mode == Mode.Ready) await PlayAsync();
    }

    private async Task InstallGameAsync()
    {
        if (_installation is null) return;
        _log.Clear();
        LogBox.Text = "";
        StatusText.Text = "";
        SetProgress(0, "Starting Forza Motorsport 4 TU4 verification & import…");
        ShowMode(Mode.Installing);
        _cancel = new CancellationTokenSource();
        var progress = new Progress<InstallProgress>(p => Dispatcher.UIThread.Post(() =>
        {
            SetProgress(p.Percent, p.Message);
            AppendLog(p.Message);
        }));
        try
        {
            await GameInstaller.InstallAsync(
                _disc1Source,
                _disc2Source,
                _titleUpdateSource,
                _dlcSourceDir,
                _installation.DataRoot,
                progress,
                _cancel.Token);
            _cancel = null;
            RefreshSetupChecks();
            ShowMode(Mode.Ready);
            StatusText.Text = "Forza Motorsport 4 TU4 verified and ready. Click Play to race!";
        }
        catch (OperationCanceledException)
        {
            _cancel = null;
            ShowMode(Mode.Setup);
            StatusText.Text = "Installation cancelled.";
        }
        catch (Exception error)
        {
            _cancel = null;
            ShowFailure("Setup stopped", error.Message, Mode.Setup);
        }
    }

    private void AppendLog(string line) => Dispatcher.UIThread.Post(() =>
    {
        _log.AppendLine(line);
        if (_log.Length > 200_000) _log.Remove(0, _log.Length - 150_000);
        try { _sessionLog?.WriteLine($"[{DateTime.Now:HH:mm:ss}] {line}"); }
        catch (IOException) { _sessionLog = null; }
        if (LogBox.IsVisible)
        {
            LogBox.Text = _log.ToString();
            LogBox.CaretIndex = LogBox.Text.Length;
        }
    });

    private void StartSessionLog()
    {
        if (_installation is null) return;
        try
        {
            _sessionLog?.Dispose();
            Directory.CreateDirectory(_installation.Logs);
            _sessionLog = new StreamWriter(Path.Combine(_installation.Logs, "launcher.log"), append: false)
                { AutoFlush = true };
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { _sessionLog = null; }
    }

    private void SetProgress(double percent, string? message)
    {
        Progress.IsVisible = true;
        Progress.IsIndeterminate = percent < 0;
        if (percent >= 0)
        {
            Progress.Value = percent;
            PercentText.Text = $"{percent:0}%";
        }
        else PercentText.Text = "";
        if (!string.IsNullOrWhiteSpace(message)) ProgressMessage.Text = message;
    }

    private void ShowFailure(string headline, string message, Mode mode = Mode.Ready)
    {
        ShowMode(mode);
        Headline.Text = headline;
        Subhead.Text = message;
        ProgressPanel.IsVisible = true;
        CancelButton.IsVisible = false;
        Progress.IsVisible = false;
        ProgressMessage.Text = "";
        PercentText.Text = "";
        if (mode == Mode.Ready) PrimaryButton.Content = "▶  Retry Launch";
        AppendLog($"ERROR: {message}");
    }

    private void Details_Click(object? sender, RoutedEventArgs e)
    {
        LogBox.IsVisible = !LogBox.IsVisible;
        DetailsButton.Content = LogBox.IsVisible ? "Hide details" : "Show details";
        if (LogBox.IsVisible)
        {
            LogBox.Text = _log.ToString();
            LogBox.CaretIndex = LogBox.Text.Length;
        }
    }

    private void Cancel_Click(object? sender, RoutedEventArgs e) => _cancel?.Cancel();

    private void Saves_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null) return;
        Directory.CreateDirectory(_installation.UserRoot);
        Installation.Open(_installation.UserRoot);
    }

    private void Logs_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null) return;
        Directory.CreateDirectory(_installation.Logs);
        Installation.Open(_installation.Logs);
    }

    protected override void OnClosing(WindowClosingEventArgs e)
    {
        _cancel?.Cancel();
        StopAndroidShare();
        _sessionLog?.Dispose();
        base.OnClosing(e);
    }
}
