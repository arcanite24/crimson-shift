using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Platform.Storage;
using CrimsonShift.Launcher.Setup;

namespace CrimsonShift.Launcher.Desktop;

public partial class MainWindow
{
    private void RefreshSavesPanel()
    {
        if (_installation is null) return;
        var map = TomlConfig.ReadFlat(_installation.ConfigPath);
        map.TryGetValue("crimson_save_sync_folder", out var syncFolder);
        SaveSyncStatusText.Text = SaveSyncStatus.Describe(syncFolder ?? "", _installation.UserRoot);

        var backups = SaveSyncStatus.ListBackups(_installation.UserRoot);
        BackupsSummaryText.Text = backups.Count == 0
            ? "No save backups yet. Crimson Shift also creates automatic backups on launch."
            : $"{backups.Count} save backup(s) available under user/save_backups/:";

        BackupsListPanel.Children.Clear();
        foreach (var b in backups.Take(10))
        {
            var row = new DockPanel { LastChildFill = true };
            var restore = new Button { Content = "Restore", Margin = new Avalonia.Thickness(10, 0, 0, 0) };
            restore.Classes.Add("link");
            var backupPath = b.FullPath;
            var backupName = b.Name;
            restore.Click += async (_, _) => await RestoreBackupAsync(backupName, backupPath);
            DockPanel.SetDock(restore, Dock.Right);
            row.Children.Add(restore);
            row.Children.Add(new TextBlock
            {
                Text = $"{b.Name}  ({b.ModifiedUtc:u})",
                FontSize = 12.5,
                VerticalAlignment = VerticalAlignment.Center,
                Foreground = Brush("FogBrush"),
            });
            BackupsListPanel.Children.Add(row);
        }
    }

    private void CreateBackup_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null) return;
        try
        {
            var created = SaveSyncStatus.CreateManualBackup(_installation.UserRoot, "manual");
            SavesStatusText.Text = created is not null
                ? $"Backup created at {created}."
                : "No profile files found to back up yet.";
            RefreshSavesPanel();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            SavesStatusText.Text = $"Backup failed: {ex.Message}";
        }
    }

    private async Task RestoreBackupAsync(string backupName, string backupPath)
    {
        if (_installation is null) return;
        if (await Dialog.AskAsync(this, "Restore save backup",
                $"Restore save backup \"{backupName}\"? Your current profile will be backed up first.",
                "Restore", "Cancel") != "Restore")
            return;
        try
        {
            SaveSyncStatus.CreateManualBackup(_installation.UserRoot, "before-restore");
            SaveSyncStatus.CopyDirectory(backupPath, _installation.UserRoot);
            SavesStatusText.Text = $"Restored {backupName}. Previous save was backed up first.";
            RefreshSavesPanel();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            SavesStatusText.Text = $"Restore failed: {ex.Message}";
        }
    }

    private async void ChooseSyncFolder_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null) return;
        var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            { Title = "Choose folder for Save Sync (Syncthing, Dropbox, OneDrive, etc.)", AllowMultiple = false });
        if (folders.Count == 0 || folders[0].TryGetLocalPath() is not { } folder) return;
        try
        {
            TomlConfig.WriteUpdates(_installation.ConfigPath, new Dictionary<string, string>
            {
                ["crimson_save_sync_folder"] = TomlConfig.Quote(folder),
            });
            SavesStatusText.Text = $"Save Sync enabled using {folder}.";
            RefreshSavesPanel();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            SavesStatusText.Text = $"Could not enable Save Sync: {ex.Message}";
        }
    }

    private void DisableSync_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null) return;
        try
        {
            TomlConfig.WriteUpdates(_installation.ConfigPath, new Dictionary<string, string>
            {
                ["crimson_save_sync_folder"] = "\"\"",
            });
            SavesStatusText.Text = "Save Sync disabled.";
            RefreshSavesPanel();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            SavesStatusText.Text = $"Could not disable Save Sync: {ex.Message}";
        }
    }

    private async void ImportXeniaSave_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null) return;
        var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            { Title = "Choose Xenia save folder (content/<XUID>/4D530910)", AllowMultiple = false });
        if (folders.Count == 0 || folders[0].TryGetLocalPath() is not { } folder) return;
        try
        {
            SaveSyncStatus.CreateManualBackup(_installation.UserRoot, "before-xenia-import");
            var dst = Path.Combine(_installation.UserRoot, "content", "E000000000000001", Fm4Specs.TitleIdHex);
            SaveSyncStatus.CopyDirectory(folder, dst);
            SavesStatusText.Text = $"Imported Xenia save into {dst} (existing profile backed up first).";
            RefreshSavesPanel();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            SavesStatusText.Text = $"Xenia save import failed: {ex.Message}";
        }
    }
}
