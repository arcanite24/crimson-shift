using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using CrimsonShift.Launcher.Setup;

namespace CrimsonShift.Launcher.Desktop;

public partial class MainWindow
{
    private void RefreshContentPanel()
    {
        if (_installation is null) return;
        var st = _installation.Status();
        ContentSummaryText.Text =
            $"Disc 1 (USA 1.0): {(st.Disc1Ready ? "Verified ✓" : "Missing")}  ·  " +
            $"Title Update v4: {(st.TitleUpdateReady ? "Verified ✓" : "Missing")}  ·  " +
            $"Disc 2 Car Packs: {st.Disc2PackCount}  ·  " +
            $"Marketplace DLC Packs: {st.DlcPackCount}";

        DlcListPanel.Children.Clear();
        var dlcs = GameInstaller.ListStagedDlc(st.DlcRoot);
        if (dlcs.Count == 0)
        {
            DlcListPanel.Children.Add(new TextBlock
            {
                Text = "No Marketplace DLC packs staged yet. Click \"Import Marketplace DLC Folder\" or drop a folder here.",
                FontSize = 12.5,
                Foreground = Brush("MutedBrush"),
                TextWrapping = Avalonia.Media.TextWrapping.Wrap,
            });
        }
        else
        {
            foreach (var pack in dlcs)
            {
                var mb = pack.SizeBytes / (1024.0 * 1024.0);
                DlcListPanel.Children.Add(new TextBlock
                {
                    Text = $"• {pack.DisplayName}  ({mb:0.0} MB · {pack.FileName})",
                    FontSize = 12.5,
                    Foreground = Brush("FogBrush"),
                    TextWrapping = Avalonia.Media.TextWrapping.Wrap,
                });
            }
        }
    }

    private async void ImportDisc2_Click(object? sender, RoutedEventArgs e)
    {
        var files = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "Choose Forza Motorsport 4 Disc 2 (Content Disc) ISO",
            AllowMultiple = false,
            FileTypeFilter = [new FilePickerFileType("Xbox 360 ISO") { Patterns = ["*.iso", "*.ISO"] }, FilePickerFileTypes.All],
        });
        if (files.Count > 0 && files[0].TryGetLocalPath() is { } path)
            await RunDisc2ImportAsync(path);
    }

    private async Task RunDisc2ImportAsync(string path)
    {
        if (_installation is null || _busy) return;
        SetBusy(true);
        ContentStatusText.Text = "Importing & verifying FM4 Disc 2 (MediaID 0F5C87F9)…";
        ProgressPanel.IsVisible = true;
        _cancel = new CancellationTokenSource();
        var progress = new Progress<InstallProgress>(p => Dispatcher.UIThread.Post(() =>
        {
            SetProgress(p.Percent, p.Message);
            ContentStatusText.Text = p.Message;
        }));
        try
        {
            var dst = GameInstaller.Disc2Root(_installation.DataRoot);
            await Task.Run(() => GameInstaller.InstallDisc(path, dst, expectedDiscNum: 2, progress, 0, 100, _cancel.Token));
            ContentStatusText.Text = "Disc 2 verified and staged. All 4 car packs will load automatically on next launch.";
            RefreshContentPanel();
            UpdateSummary();
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            ContentStatusText.Text = $"Disc 2 import failed: {ex.Message}";
        }
        finally
        {
            _cancel = null;
            ProgressPanel.IsVisible = false;
            SetBusy(false);
        }
    }

    private async void ImportDlcFolder_Click(object? sender, RoutedEventArgs e)
    {
        var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            { Title = "Choose folder containing FM4 Marketplace DLC STFS packages", AllowMultiple = false });
        if (folders.Count > 0 && folders[0].TryGetLocalPath() is { } path)
            await RunDlcImportAsync(path);
    }

    private async Task RunDlcImportAsync(string folder)
    {
        if (_installation is null || _busy) return;
        SetBusy(true);
        ContentStatusText.Text = "Scanning folder for verified FM4 (4D530910) Marketplace DLC packs…";
        ProgressPanel.IsVisible = true;
        _cancel = new CancellationTokenSource();
        var progress = new Progress<InstallProgress>(p => Dispatcher.UIThread.Post(() =>
        {
            SetProgress(p.Percent, p.Message);
            ContentStatusText.Text = p.Message;
        }));
        try
        {
            var dst = GameInstaller.DlcRawRoot(_installation.DataRoot);
            var total = await Task.Run(() => GameInstaller.StageDlcPacks(folder, dst, progress, 0, 100, _cancel.Token));
            ContentStatusText.Text = $"Staged {total} unique FM4 Marketplace DLC package(s) (SHA-256 deduplicated, Avatar Awards excluded).";
            RefreshContentPanel();
            UpdateSummary();
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            ContentStatusText.Text = $"DLC import failed: {ex.Message}";
        }
        finally
        {
            _cancel = null;
            ProgressPanel.IsVisible = false;
            SetBusy(false);
        }
    }

    private async void ReimportTu4_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null || _busy) return;
        var files = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "Choose FM4 Title Update v4 (tu00000008_00000000 or ZIP)",
            AllowMultiple = false,
            FileTypeFilter = [FilePickerFileTypes.All],
        });
        if (files.Count == 0 || files[0].TryGetLocalPath() is not { } path) return;
        SetBusy(true);
        ContentStatusText.Text = "Verifying SHA-256 and extracting Title Update v4…";
        ProgressPanel.IsVisible = true;
        _cancel = new CancellationTokenSource();
        var progress = new Progress<InstallProgress>(p => Dispatcher.UIThread.Post(() =>
        {
            SetProgress(p.Percent, p.Message);
            ContentStatusText.Text = p.Message;
        }));
        try
        {
            var dst = GameInstaller.TitleUpdateParent(_installation.DataRoot);
            await Task.Run(() => GameInstaller.InstallTitleUpdate(path, dst, progress, 0, 100, _cancel.Token));
            ContentStatusText.Text = "Title Update v4 verified and installed.";
            RefreshContentPanel();
            UpdateSummary();
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            ContentStatusText.Text = $"TU v4 import failed: {ex.Message}";
        }
        finally
        {
            _cancel = null;
            ProgressPanel.IsVisible = false;
            SetBusy(false);
        }
    }
}
