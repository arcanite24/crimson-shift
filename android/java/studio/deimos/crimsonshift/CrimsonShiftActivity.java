package studio.deimos.crimsonshift;

import android.content.Intent;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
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
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLControllerManager;

/**
 * Crimson Shift (Forza Motorsport 4 TU4) SDL3 Android Activity.
 *
 * Hosts Native ForzaTech Vulkan 1.3 (Stage 4, 1080p SGSR2 75%, Medium, 1x MSAA, 60 fps)
 * and Native Audio on arm64-v8a handhelds (including Odin 2 Portal / Adreno 7xx-8xx with
 * bundled Mesa Turnip Gen8 v37).
 */
public class CrimsonShiftActivity extends SDLActivity {
    private static final String TAG = "CrimsonShift";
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
        String adreno = adrenoModel();
        if (adreno != null) {
            setDefaultEnvironment("CRIMSON_SHIFT_ADRENO_MODEL", adreno);
            String recommended = recommendedDriver(adreno);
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
        if (!new File(base, SetupActivity.GAME_FILE).isFile()) {
            Toast.makeText(this, "Crimson Shift: Disc 1 game files are missing. Open the app launcher "
                    + "to install Disc 1, Disc 2, TU v4, and DLC into "
                    + new File(base, "game").getAbsolutePath() + ".", Toast.LENGTH_LONG).show();
        }
    }

    @Override
    protected void onDestroy() {
        boolean relaunch = returnToLauncherOnFinish && isFinishing();
        super.onDestroy();
        if (relaunch) {
            Intent launcher = new Intent(this, SetupActivity.class);
            launcher.setAction(SetupActivity.SETUP_ACTION);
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
            // Unreadable: let libraries load.
        }
        return true;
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
        // Mobile handheld 60 fps defaults (hw.is_mobile = true: 1080p SGSR2 75% Stage 4 Medium 1x MSAA).
        arguments.add("--crimson_native_renderer=native");
        arguments.add("--crimson_native_renderer_bypass_stage=4");
        arguments.add("--crimson_native_renderer_quality=2");
        arguments.add("--crimson_native_renderer_msaa=1");
        arguments.add("--crimson_native_render_scale_pct=75");
        arguments.add("--crimson_upscaler=sgsr2");
        arguments.add("--host_present_fps_limit=60");
        arguments.add("--crimson_native_audio=true");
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
        java.util.LinkedHashMap<String, String> byName = new java.util.LinkedHashMap<>();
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

    private static String adrenoModel() {
        try (BufferedReader reader = new BufferedReader(
                new FileReader("/sys/class/kgsl/kgsl-3d0/gpu_model"))) {
            String line = reader.readLine();
            Matcher match = line != null ? Pattern.compile("Adreno(\\d{3})").matcher(line) : null;
            if (match != null && match.find()) {
                return match.group(1);
            }
        } catch (IOException ignored) {
            // Fall through to SOC_MODEL lookup.
        }
        if (Build.VERSION.SDK_INT >= 31) {
            switch (Build.SOC_MODEL) {
                case "SM8450": case "SM8475": return "730";
                case "SM8550": case "QCS8550": return "740";
                case "SM8635": return "735";
                case "SM8650": return "750";
                case "SM7475": return "725";
                case "SM7550": return "720";
                case "SM7675": return "732";
                case "SM8750": return "830";
                default: break;
            }
        }
        return null;
    }

    private static String recommendedDriver(String adreno) {
        return adreno.startsWith("7") || adreno.startsWith("8") ? "turnip-gen8-v37" : null;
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
