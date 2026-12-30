package studio.deimos.crimsonshift;

import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import android.view.Display;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLControllerManager;

/**
 * Crimson Shift (Forza Motorsport 4 TU4) SDL3 Android Activity.
 *
 * Hosts Native ForzaTech Vulkan 1.3 with locked-60 fps Android hardware preset defaults
 * (SGSR2 75% · Medium · Stage 5 · 1x MSAA · 60 fps · Native Audio), bundled Mesa Turnip
 * driver selector (turnip-shift-v1 / turnip-gen8-v37 / system Adreno), immersive fullscreen
 * WindowInsetsController, clamped analog joystick forwarding, and Return-to-Launcher / Exit
 * integration from the in-game menu.
 */
public class CrimsonShiftActivity extends SDLActivity {
    private static final String TAG = "CrimsonShift";
    private static final int REQUEST_GPU_DRIVER_ZIP = 0x4354;
    static final String ARGUMENTS_FILE = "user/config/android-arguments.txt";

    private File base;
    private File driversDir;
    private boolean returnToLauncherOnFinish;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        base = gameBase();
        setDefaultEnvironment("HOME", getFilesDir().getAbsolutePath());
        driversDir = new File(base, "user/drivers");
        setDefaultEnvironment("REX_ANDROID_DRIVERS_DIR", driversDir.getAbsolutePath());
        installBundledDrivers();
        String adreno = LauncherConfig.detectAdrenoModel();
        if (adreno != null) {
            setDefaultEnvironment("CRIMSON_SHIFT_ADRENO_MODEL", adreno);
            String recommended = LauncherConfig.recommendedDriverStatic(adreno, driversDir);
            if (recommended != null) {
                setDefaultEnvironment("REX_ANDROID_RECOMMENDED_DRIVER", recommended);
            }
        }
        File manifest = new File(getFilesDir(), "crimson_shift_build.json");
        try (InputStream in = getAssets().open("crimson_shift_build.json");
             OutputStream out = new FileOutputStream(manifest)) {
            copy(in, out);
            setEnvironment("CRIMSON_SHIFT_BUILD_MANIFEST", manifest.getAbsolutePath());
        } catch (IOException error) {
            Log.w(TAG, "no build manifest in package", error);
        }
        Intent intent = getIntent();
        Bundle extras = intent != null ? intent.getExtras() : null;
        if (extras != null) {
            returnToLauncherOnFinish = extras.getBoolean("return_to_launcher", false);
            for (String key : extras.keySet()) {
                if (key.startsWith("env.")) {
                    Object value = extras.get(key);
                    if (value != null) {
                        setEnvironment(key.substring(4), value.toString());
                    }
                }
            }
        }
        recordDisplayEnvironment();
        super.onCreate(savedInstanceState);
        SDLActivity.setWindowStyle(true);
        applyImmersiveFullscreen();
        getWindow().getDecorView().post(new Runnable() {
            @Override
            public void run() {
                applyImmersiveFullscreen();
            }
        });
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (intent != null && intent.getBooleanExtra("show_when_locked", false)) {
            setShowWhenLocked(true);
            setTurnScreenOn(true);
        }
        if (!new File(base, SetupActivity.GAME_FILE).isFile()) {
            Toast.makeText(this, "Crimson Shift: FM4 Disc 1 files are missing. Open the launcher "
                    + "to import Disc 1, Disc 2, TU v4, and DLC.", Toast.LENGTH_LONG).show();
        }
    }

    @Override
    protected void onDestroy() {
        boolean relaunch = returnToLauncherOnFinish && isFinishing();
        super.onDestroy();
        if (relaunch) {
            Intent launcher = new Intent(this, SetupActivity.class);
            launcher.setAction(SetupActivity.SETUP_ACTION);
            launcher.putExtra("setup", true);
            launcher.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
            startActivity(launcher);
        }
    }

    private File gameBase() {
        File[] folders = getExternalFilesDirs(null);
        File first = null;
        if (folders != null) {
            for (File folder : folders) {
                if (folder == null) continue;
                if (first == null) first = folder;
                if (new File(folder, SetupActivity.GAME_FILE).isFile()) return folder;
            }
        }
        return first != null ? first : getFilesDir();
    }

    @Override
    protected void onResume() {
        super.onResume();
        SDLActivity.setWindowStyle(true);
        applyImmersiveFullscreen();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applyImmersiveFullscreen();
            if (mSurface != null) {
                mSurface.requestFocus();
            }
        }
    }

    @SuppressWarnings("deprecation")
    private void applyImmersiveFullscreen() {
        if (getWindow() == null) return;
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        getWindow().setStatusBarColor(Color.TRANSPARENT);
        getWindow().setNavigationBarColor(Color.TRANSPARENT);
        if (Build.VERSION.SDK_INT >= 30) {
            getWindow().setDecorFitsSystemWindows(false);
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode =
                    WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
            getWindow().setAttributes(lp);
            WindowInsetsController controller = getWindow().getInsetsController();
            if (controller != null) {
                controller.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        }
    }

    private void recordDisplayEnvironment() {
        if (Build.VERSION.SDK_INT < 30) return;
        Display display = getDisplay();
        if (display == null) return;
        Display.Mode mode = display.getMode();
        setEnvironment("REX_ANDROID_DISPLAY_DIAGNOSTICS", String.format(Locale.ROOT,
                "%s / Android %s; display=%d mode=%d %dx%d@%.2f rotation=%d; brightness=%d",
                Build.MODEL, Build.VERSION.RELEASE, display.getDisplayId(), mode.getModeId(),
                mode.getPhysicalWidth(), mode.getPhysicalHeight(), mode.getRefreshRate(),
                display.getRotation(),
                Settings.System.getInt(getContentResolver(), Settings.System.SCREEN_BRIGHTNESS, -1)));
    }

    // Clamp joystick motion events directly through SDLControllerManager so Android
    // handhelds never double-deliver or clip analog stick axes.
    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if ((event.getSource() & InputDevice.SOURCE_CLASS_JOYSTICK) != 0
                && event.getActionMasked() == MotionEvent.ACTION_MOVE) {
            if (SDLControllerManager.handleJoystickMotionEvent(event)) {
                return true;
            }
        }
        return super.dispatchGenericMotionEvent(event);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"c++_shared", "rexruntime", "main"};
    }

    @Override
    public void loadLibraries() {
        if (!cpuHasFeatures("atomics", "asimdrdm")) {
            throw new UnsatisfiedLinkError("Crimson Shift requires an ARMv8.2 CPU "
                    + "(Cortex-A55, Cortex-A75 or newer); this device's CPU is older.");
        }
        super.loadLibraries();
    }

    private static boolean cpuHasFeatures(String... features) {
        try (BufferedReader reader = new BufferedReader(new FileReader("/proc/cpuinfo"))) {
            for (String line; (line = reader.readLine()) != null; ) {
                if (!line.startsWith("Features")) continue;
                List<String> listed = java.util.Arrays.asList(
                        line.substring(line.indexOf(':') + 1).trim().split("\\s+"));
                for (String feature : features) {
                    if (!listed.contains(feature)) return false;
                }
                return true;
            }
        } catch (IOException ignored) {
        }
        return true;
    }

    @SuppressWarnings("deprecation")
    private File syncFolder() {
        File[] media = getExternalMediaDirs();
        if (media == null || media.length == 0 || media[0] == null) return null;
        File sync = new File(media[0], "sync");
        if (!sync.isDirectory() && !sync.mkdirs()) return null;
        return sync;
    }

    @Override
    protected String[] getArguments() {
        List<String> arguments = new ArrayList<>();
        arguments.add("--game_data_root=" + new File(base, "game/disc").getAbsolutePath());
        File updateDisc001 = new File(base, "game/update/disc001");
        File updateRoot = updateDisc001.isDirectory() ? updateDisc001 : new File(base, "game/update");
        arguments.add("--update_data_root=" + updateRoot.getAbsolutePath());
        arguments.add("--user_data_root=" + new File(base, "user").getAbsolutePath());
        arguments.add("--log_file=" + new File(base, "user/logs/runtime.log").getAbsolutePath());
        arguments.add("--xex_apply_patches=true");
        arguments.add("--gpu_backend=vulkan");
        arguments.add("--xam_xstudio_request_unsupported=true");
        arguments.add("--gpu_read_pointer_publish_dwords=1024");
        File sync = syncFolder();
        if (sync != null) {
            arguments.add("--crimson_save_sync_folder=" + sync.getAbsolutePath());
        }

        // 60 fps Android hardware preset defaults (SGSR2 75% · Medium · Stage 5 · 1x MSAA).
        // Settings written by ConsoleSettingsView into user/config/crimson_shift.toml override these.
        LauncherConfig cfg = new LauncherConfig(base);
        cfg.ensureInitialized();
        arguments.add("--crimson_native_renderer=" + cfg.get("crimson_native_renderer", "native"));
        arguments.add("--crimson_native_renderer_bypass_stage=" + cfg.get("crimson_native_renderer_bypass_stage", "5"));
        arguments.add("--crimson_native_renderer_quality=" + cfg.get("crimson_native_renderer_quality", "1"));
        arguments.add("--crimson_native_renderer_msaa=" + cfg.get("crimson_native_renderer_msaa", "1"));
        arguments.add("--crimson_native_render_scale_pct=" + cfg.get("crimson_native_render_scale_pct", "75"));
        arguments.add("--present_effect=" + cfg.get("present_effect", "sgsr2"));
        arguments.add("--host_present_fps_limit=" + cfg.get("host_present_fps_limit", "60"));
        arguments.add("--crimson_native_audio=" + cfg.get("crimson_native_audio", "true"));
        String driver = cfg.getOrDefault("android_gpu_driver", "auto");
        if (!"auto".equalsIgnoreCase(driver)) {
            arguments.add("--android_gpu_driver=" + driver);
        }

        File file = new File(base, ARGUMENTS_FILE);
        if (file.isFile()) {
            try (BufferedReader reader = new BufferedReader(new FileReader(file))) {
                for (String line; (line = reader.readLine()) != null; ) {
                    if (line.trim().startsWith("--")) arguments.add(line.trim());
                }
            } catch (IOException error) {
                Log.w(TAG, "launch arguments not read", error);
            }
        }
        Intent intent = getIntent();
        String[] given = intent != null ? intent.getStringArrayExtra("args") : null;
        if (given != null) Collections.addAll(arguments, given);
        return lastOfEach(arguments).toArray(new String[0]);
    }

    static List<String> lastOfEach(List<String> arguments) {
        LinkedHashMap<String, String> byName = new LinkedHashMap<>();
        List<String> others = new ArrayList<>();
        for (String argument : arguments) {
            int equals = argument.indexOf('=');
            if (!argument.startsWith("--") || equals < 0) {
                others.add(argument);
                continue;
            }
            String name = argument.substring(0, equals);
            byName.remove(name);
            byName.put(name, argument);
        }
        List<String> result = new ArrayList<>(byName.values());
        result.addAll(others);
        return result;
    }

    // In-game menu hook: returns cleanly to the console-style SetupActivity launcher.
    public void returnToLauncher() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                returnToLauncherOnFinish = false;
                Intent launcher = new Intent(CrimsonShiftActivity.this, SetupActivity.class);
                launcher.setAction(SetupActivity.SETUP_ACTION);
                launcher.putExtra("setup", true);
                launcher.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP);
                startActivity(launcher);
                finish();
                getWindow().getDecorView().postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        android.os.Process.killProcess(android.os.Process.myPid());
                    }
                }, 250);
            }
        });
    }

    // In-game menu hook: exits Crimson Shift cleanly and removes task from Recents.
    public void exitApp() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                returnToLauncherOnFinish = false;
                finishAndRemoveTask();
                getWindow().getDecorView().postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        android.os.Process.killProcess(android.os.Process.myPid());
                    }
                }, 250);
            }
        });
    }

    // In-game menu hook: imports a custom Mesa Turnip / AdrenoTools driver .zip into user/drivers/.
    public void importGpuDriver() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.setType("*/*");
                intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                        "application/zip", "application/x-zip-compressed", "application/octet-stream"});
                try {
                    startActivityForResult(intent, REQUEST_GPU_DRIVER_ZIP);
                } catch (Exception error) {
                    Log.e(TAG, "no document picker", error);
                    toast("No file picker available on this device");
                }
            }
        });
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode != REQUEST_GPU_DRIVER_ZIP) {
            super.onActivityResult(requestCode, resultCode, data);
            return;
        }
        if (resultCode != RESULT_OK || data == null || data.getData() == null) return;
        final Uri uri = data.getData();
        new Thread(new Runnable() {
            @Override
            public void run() {
                String message;
                try {
                    message = "GPU driver " + unpackDriver(uri) + " imported. Select it in Graphics settings.";
                } catch (IOException error) {
                    Log.e(TAG, "GPU driver import failed", error);
                    message = "GPU driver import failed: " + error.getMessage();
                }
                toast(message);
            }
        }, "GpuDriverImport").start();
    }

    private String unpackDriver(Uri uri) throws IOException {
        String display = "driver";
        try (Cursor cursor = getContentResolver().query(uri,
                new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) {
                display = cursor.getString(0);
            }
        }
        String name = display.replaceAll("(?i)\\.zip$", "")
                .replaceAll("[^A-Za-z0-9._-]+", "-").toLowerCase(Locale.ROOT);
        if (name.isEmpty() || name.startsWith(".")) name = "driver";
        File folder = new File(driversDir, name);
        File staging = new File(driversDir, "." + name + ".importing");
        deleteTree(staging);
        staging.mkdirs();
        boolean foundLibrary = false;
        try (InputStream in = getContentResolver().openInputStream(uri);
             ZipInputStream zip = new ZipInputStream(in)) {
            for (ZipEntry entry; (entry = zip.getNextEntry()) != null; ) {
                if (entry.isDirectory()) continue;
                String file = new File(entry.getName()).getName();
                if (file.isEmpty() || file.startsWith(".")) continue;
                foundLibrary |= file.endsWith(".so");
                try (OutputStream out = new FileOutputStream(new File(staging, file))) {
                    copy(zip, out);
                }
            }
        }
        if (!foundLibrary) {
            deleteTree(staging);
            throw new IOException("zip holds no Vulkan driver library (.so)");
        }
        deleteTree(folder);
        if (!staging.renameTo(folder)) {
            throw new IOException("cannot install driver into " + folder);
        }
        return name;
    }

    private void installBundledDrivers() {
        try {
            String[] names = getAssets().list("drivers");
            if (names == null) return;
            for (String name : names) {
                String[] files = getAssets().list("drivers/" + name);
                if (files == null || files.length == 0) continue;
                File folder = new File(driversDir, name);
                folder.mkdirs();
                for (String file : files) {
                    File target = new File(folder, file);
                    long size = 0;
                    try (InputStream in = getAssets().open("drivers/" + name + "/" + file)) {
                        byte[] buffer = new byte[65536];
                        for (int read; (read = in.read(buffer)) > 0; ) size += read;
                    }
                    if (target.length() == size) continue;
                    try (InputStream in = getAssets().open("drivers/" + name + "/" + file);
                         OutputStream out = new FileOutputStream(target)) {
                        copy(in, out);
                    }
                    Log.i(TAG, "bundled GPU driver " + name + ": " + file + " installed");
                }
            }
        } catch (IOException error) {
            Log.w(TAG, "bundled GPU drivers not installed", error);
        }
    }

    private static void deleteTree(File file) {
        File[] children = file.listFiles();
        if (children != null) {
            for (File child : children) deleteTree(child);
        }
        file.delete();
    }

    private void toast(final String text) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                Toast.makeText(CrimsonShiftActivity.this, text, Toast.LENGTH_LONG).show();
            }
        });
    }

    private static void copy(InputStream in, OutputStream out) throws IOException {
        byte[] buffer = new byte[65536];
        for (int read; (read = in.read(buffer)) > 0; ) {
            out.write(buffer, 0, read);
        }
    }

    private static void setDefaultEnvironment(String name, String value) {
        if (Os.getenv(name) == null) {
            setEnvironment(name, value);
        }
    }

    private static void setEnvironment(String name, String value) {
        try {
            Os.setenv(name, value, true);
        } catch (ErrnoException error) {
            Log.e(TAG, "setenv " + name + " failed", error);
        }
    }
}
