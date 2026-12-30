package studio.deimos.crimsonshift;

import android.os.Build;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Lightweight TOML reader/writer for user/config/crimson_shift.toml and
 * Android GPU/driver/60fps hardware preset configuration.
 */
final class LauncherConfig {
    static final String DRIVER_TURNIP_SHIFT_V1 = "turnip-shift-v1";
    static final String DRIVER_TURNIP_GEN8_V37 = "turnip-gen8-v37";

    private final File baseDir;
    private final File configFile;

    LauncherConfig(File baseDir) {
        this.baseDir = baseDir;
        this.configFile = new File(baseDir, SetupActivity.CONFIG_FILE);
    }

    boolean exists() {
        return configFile.isFile();
    }

    File configFile() {
        return configFile;
    }

    void ensureInitialized() {
        if (configFile.isFile()) return;
        applyRecommendedHardwareDefaults();
    }

    String get(String key, String fallback) {
        String val = getRaw(key);
        return (val == null || val.isEmpty()) ? fallback : val;
    }

    String getOrDefault(String key, String fallback) {
        String val = getRaw(key);
        return val != null ? val : fallback;
    }

    private String getRaw(String key) {
        if (!configFile.isFile()) return null;
        String text = readFileText(configFile);
        if (text == null) return null;
        Pattern p = Pattern.compile("^[ \\t]*" + Pattern.quote(key) + "[ \\t]*=[ \\t]*([^#\\r\\n]+)",
                Pattern.MULTILINE);
        Matcher m = p.matcher(text);
        if (!m.find()) return null;
        String val = m.group(1).trim();
        if (val.length() >= 2 && val.startsWith("\"") && val.endsWith("\"")) {
            val = val.substring(1, val.length() - 1);
        }
        return val;
    }

    boolean setBatch(String[][] keyLiterals) {
        String text = configFile.isFile() ? readFileText(configFile)
                : "# Crimson Shift (Forza Motorsport 4 TU4) settings\n";
        if (text == null) text = "# Crimson Shift (Forza Motorsport 4 TU4) settings\n";
        for (String[] pair : keyLiterals) {
            text = setKeyInText(text, pair[0], pair[1]);
        }
        return writeAtomically(configFile, text);
    }

    static String quote(String s) {
        return "\"" + s.replace("\"", "").replace("\\", "") + "\"";
    }

    private static String setKeyInText(String text, String key, String rawLiteral) {
        String line = key + " = " + rawLiteral;
        Pattern p = Pattern.compile("^[ \\t]*" + Pattern.quote(key) + "[ \\t]*=[^\\r\\n]*$",
                Pattern.MULTILINE);
        Matcher m = p.matcher(text);
        if (m.find()) {
            return text.substring(0, m.start()) + line + text.substring(m.end());
        }
        String nl = text.contains("\r\n") ? "\r\n" : "\n";
        String trimmed = text.replaceAll("[\\r\\n]+$", "");
        return trimmed + (trimmed.isEmpty() ? "" : nl) + line + nl;
    }

    List<String> installedDrivers() {
        Set<String> names = new LinkedHashSet<>();
        File dir = new File(baseDir, "user/drivers");
        File[] entries = dir.listFiles();
        if (entries != null) {
            Arrays.sort(entries);
            for (File entry : entries) {
                if (!entry.isDirectory()) continue;
                File[] files = entry.listFiles();
                if (files == null) continue;
                for (File f : files) {
                    if (f.isFile() && f.getName().endsWith(".so")) {
                        names.add(entry.getName());
                        break;
                    }
                }
            }
        }
        List<String> sorted = new ArrayList<>(names);
        Collections.sort(sorted);
        return sorted;
    }

    static String detectAdrenoModel() {
        try (BufferedReader reader = new BufferedReader(
                new FileReader("/sys/class/kgsl/kgsl-3d0/gpu_model"))) {
            String line = reader.readLine();
            if (line != null) {
                Matcher match = Pattern.compile("Adreno(\\d{3})").matcher(line);
                if (match.find()) return match.group(1);
            }
        } catch (IOException ignored) {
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

    String recommendedDriver(String adreno) {
        if (adreno == null) return null;
        if (Build.MODEL != null && Build.MODEL.toLowerCase(Locale.ROOT).contains("thor")) {
            return null;
        }
        if (!(adreno.startsWith("7") || adreno.startsWith("8"))) return null;
        List<String> installed = installedDrivers();
        if (installed.contains(DRIVER_TURNIP_SHIFT_V1)) return DRIVER_TURNIP_SHIFT_V1;
        if (installed.contains(DRIVER_TURNIP_GEN8_V37)) return DRIVER_TURNIP_GEN8_V37;
        return DRIVER_TURNIP_SHIFT_V1;
    }

    static String recommendedDriverStatic(String adreno, File driversDir) {
        if (adreno == null) return null;
        if (Build.MODEL != null && Build.MODEL.toLowerCase(Locale.ROOT).contains("thor")) {
            return null;
        }
        if (!(adreno.startsWith("7") || adreno.startsWith("8"))) return null;
        if (driversDir != null && hasSoInDir(new File(driversDir, DRIVER_TURNIP_SHIFT_V1))) {
            return DRIVER_TURNIP_SHIFT_V1;
        }
        if (driversDir != null && hasSoInDir(new File(driversDir, DRIVER_TURNIP_GEN8_V37))) {
            return DRIVER_TURNIP_GEN8_V37;
        }
        return DRIVER_TURNIP_GEN8_V37;
    }

    private static boolean hasSoInDir(File dir) {
        File[] files = dir.listFiles();
        if (files == null) return false;
        for (File f : files) {
            if (f.isFile() && f.getName().endsWith(".so")) return true;
        }
        return false;
    }

    static String gpuLabel() {
        String adreno = detectAdrenoModel();
        if (adreno != null) return "Adreno " + adreno;
        return new File("/sys/class/kgsl/kgsl-3d0").exists() ? "Qualcomm Adreno" : "Non-Adreno GPU";
    }

    private static Boolean cachedAirCooled;

    static boolean isAirCooledDevice() {
        if (cachedAirCooled != null) return cachedAirCooled;
        boolean found = detectAirCooledDevice();
        cachedAirCooled = found;
        return found;
    }

    private static boolean detectAirCooledDevice() {
        for (int i = 0; i < 64; i++) {
            String type = readFirstLineLower(new File("/sys/class/thermal/cooling_device" + i + "/type"));
            if (type != null && type.contains("fan")) return true;
        }
        String id = ((Build.MANUFACTURER != null ? Build.MANUFACTURER : "") + " "
                + (Build.BRAND != null ? Build.BRAND : "") + " "
                + (Build.MODEL != null ? Build.MODEL : "") + " "
                + (Build.DEVICE != null ? Build.DEVICE : "")).toLowerCase(Locale.ROOT);
        String[] fanDevices = new String[] {
                "ayn", "odin", "thor", "retroid", "rp4", "rp5", "pocket 4", "pocket 5",
                "ayaneo", "redmagic", "razer edge", "onexplayer"
        };
        for (String needle : fanDevices) {
            if (id.contains(needle)) return true;
        }
        return false;
    }

    private static String readFirstLineLower(File file) {
        if (!file.isFile()) return null;
        try (BufferedReader reader = new BufferedReader(new FileReader(file))) {
            String line = reader.readLine();
            return line != null ? line.toLowerCase(Locale.ROOT) : null;
        } catch (IOException ignored) {
            return null;
        }
    }

    /**
     * Applies Crimson Shift's verified 60 fps Android handheld hardware preset:
     * SGSR2 75% Medium Stage 5 (1x MSAA, 1024px shadows, 60 fps cap, Native Audio).
     */
    boolean applyRecommendedHardwareDefaults() {
        String turboLit = isAirCooledDevice() ? "true" : "false";
        return setBatch(new String[][] {
                {"crimson_native_renderer", "\"native\""},
                {"crimson_native_renderer_bypass_stage", "5"},
                {"crimson_native_renderer_quality", "1"},
                {"crimson_native_renderer_msaa", "1"},
                {"crimson_native_target_width", "1920"},
                {"crimson_native_target_height", "1080"},
                {"crimson_native_render_scale_pct", "75"},
                {"crimson_native_renderer_shadow_size", "1024"},
                {"crimson_native_renderer_shadow_cascades", "2"},
                {"crimson_native_anisotropy", "8.0"},
                {"crimson_native_vrs", "1"},
                {"present_effect", "\"sgsr2\""},
                {"present_frame_generation", "\"off\""},
                {"host_present_fps_limit", "60"},
                {"crimson_native_audio", "true"},
                {"android_gpu_driver", "\"auto\""},
                {"android_gpu_turbo", turboLit}
        });
    }

    static String formatRenderer(String val) {
        return "xenos".equalsIgnoreCase(val) ? "Xenos (Compat)" : "Native ForzaTech";
    }

    static String formatQuality(String val) {
        if ("0".equals(val)) return "Low";
        if ("1".equals(val)) return "Medium";
        if ("2".equals(val)) return "High";
        if ("3".equals(val)) return "Ultra";
        if ("4".equals(val)) return "Retail Pure";
        return "Medium";
    }

    static String formatUpscaler(String val) {
        if (val == null) return "SGSR 2";
        switch (val.toLowerCase(Locale.ROOT)) {
            case "sgsr2": return "Qualcomm SGSR 2";
            case "fsr3": return "FSR 3";
            case "fsr2": return "FSR 2";
            case "taa": return "Native TAA";
            case "fsr": return "FSR 1";
            case "cas": return "CAS";
            case "none": case "bilinear": return "Off (Native)";
            default: return val.toUpperCase(Locale.ROOT);
        }
    }

    static String formatFpsCap(String val) {
        if ("0".equals(val) || val == null || val.isEmpty()) return "Unlocked";
        return val + " FPS";
    }

    String formatDriver(String val) {
        if (val == null || "auto".equalsIgnoreCase(val)) {
            String rec = recommendedDriver(detectAdrenoModel());
            return rec != null ? "Auto (" + rec + ")" : "Auto (System)";
        }
        if (val.isEmpty() || "system".equalsIgnoreCase(val)) return "System Adreno";
        return val;
    }

    private static String readFileText(File file) {
        try (InputStream in = new FileInputStream(file)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[16384];
            for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
            return new String(out.toByteArray(), StandardCharsets.UTF_8);
        } catch (IOException e) {
            return null;
        }
    }

    private static boolean writeAtomically(File file, String text) {
        try {
            File parent = file.getParentFile();
            if (parent != null) parent.mkdirs();
            File tmp = new File(file.getPath() + ".tmp");
            try (OutputStream out = new FileOutputStream(tmp)) {
                out.write(text.getBytes(StandardCharsets.UTF_8));
            }
            if (file.exists() && !file.delete()) return false;
            return tmp.renameTo(file);
        } catch (IOException e) {
            return false;
        }
    }
}
