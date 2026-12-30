package studio.deimos.crimsonshift;

import android.content.Context;
import android.graphics.Typeface;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/**
 * 8-stepper (4x2) D-pad and left-stick navigable console settings grid that reads
 * and writes user/config/crimson_shift.toml directly.
 */
final class ConsoleSettingsView extends LinearLayout {
    interface Listener {
        void onSettingsChanged();
    }

    private static final class Option {
        final String label;
        final String[][] writes;

        Option(String label, String key, String literal) {
            this.label = label;
            this.writes = new String[][] {{key, literal}};
        }
    }

    private static final class Stepper {
        final LinearLayout root;
        final TextView valueText;
        final List<Option> options;
        int index;

        Stepper(LinearLayout root, TextView valueText, List<Option> options) {
            this.root = root;
            this.valueText = valueText;
            this.options = options;
        }
    }

    private final LauncherConfig config;
    private final Listener listener;
    private final TextView summaryLine;
    private final TextView statusLine;
    private final Button recommendedButton;
    private final List<Stepper> steppers = new ArrayList<>();

    private final Stepper rendererStepper;
    private final Stepper qualityStepper;
    private final Stepper scaleStepper;
    private final Stepper upscalerStepper;
    private final Stepper msaaStepper;
    private final Stepper bypassStepper;
    private final Stepper fpsStepper;
    private final Stepper driverStepper;

    ConsoleSettingsView(Context context, LauncherConfig config, Listener listener) {
        super(context);
        this.config = config;
        this.listener = listener;
        setOrientation(VERTICAL);
        setBackground(LauncherTheme.cardBackground(context));
        int padH = LauncherTheme.dp(context, 20);
        int padV = LauncherTheme.dp(context, 16);
        setPadding(padH, padV, padH, padV);

        // 8-stepper D-pad/stick-navigable 4x2 console grid
        LinearLayout row1 = makePairRow(context);
        rendererStepper = addStepper(row1, "Renderer", buildRendererOptions(), true);
        qualityStepper = addStepper(row1, "Quality Preset", buildQualityOptions(), false);
        addView(row1);

        LinearLayout row2 = makePairRow(context);
        scaleStepper = addStepper(row2, "Render Scale", buildScaleOptions(), true);
        upscalerStepper = addStepper(row2, "Upscaler", buildUpscalerOptions(), false);
        addView(row2);

        LinearLayout row3 = makePairRow(context);
        msaaStepper = addStepper(row3, "MSAA", buildMsaaOptions(), true);
        bypassStepper = addStepper(row3, "Bypass Stage", buildBypassOptions(), false);
        addView(row3);

        LinearLayout row4 = makePairRow(context);
        fpsStepper = addStepper(row4, "FPS Limit", buildFpsOptions(), true);
        driverStepper = addStepper(row4, "GPU Driver", buildDriverOptions(), false);
        addView(row4);

        addView(LauncherTheme.divider(context, 12, 10));

        LinearLayout footer = new LinearLayout(context);
        footer.setOrientation(HORIZONTAL);
        footer.setGravity(Gravity.CENTER_VERTICAL);
        addView(footer, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        LinearLayout infoCol = new LinearLayout(context);
        infoCol.setOrientation(VERTICAL);
        footer.addView(infoCol, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        summaryLine = new TextView(context);
        summaryLine.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        summaryLine.setTypeface(Typeface.DEFAULT_BOLD);
        summaryLine.setTextColor(LauncherTheme.FOG);
        infoCol.addView(summaryLine);

        statusLine = new TextView(context);
        statusLine.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        statusLine.setTextColor(LauncherTheme.MUTED);
        LayoutParams statusLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        statusLp.topMargin = LauncherTheme.dp(context, 2);
        infoCol.addView(statusLine, statusLp);

        recommendedButton = LauncherTheme.styleQuietButton(context, new Button(context), false);
        recommendedButton.setText("Recommended (60 FPS)");
        recommendedButton.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                if (ConsoleSettingsView.this.config.applyRecommendedHardwareDefaults()) {
                    reload();
                    statusLine.setText("Applied 60 FPS preset: SGSR2 75% · Medium · Stage 5.");
                    statusLine.setTextColor(LauncherTheme.GREEN);
                    if (ConsoleSettingsView.this.listener != null) {
                        ConsoleSettingsView.this.listener.onSettingsChanged();
                    }
                }
            }
        });
        LayoutParams recLp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        recLp.leftMargin = LauncherTheme.dp(context, 14);
        footer.addView(recommendedButton, recLp);

        this.config.ensureInitialized();
        reload();
    }

    View primaryFocusable() {
        return rendererStepper.root;
    }

    List<View> focusableViews() {
        List<View> views = new ArrayList<>();
        for (Stepper s : steppers) {
            if (s.root.isShown() && s.root.isEnabled()) views.add(s.root);
        }
        if (recommendedButton.isShown() && recommendedButton.isEnabled()) {
            views.add(recommendedButton);
        }
        return views;
    }

    boolean cycleBackward(View view) {
        for (Stepper s : steppers) {
            if (s.root == view) {
                cycle(s, -1);
                return true;
            }
        }
        return false;
    }

    private LinearLayout makePairRow(Context ctx) {
        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(HORIZONTAL);
        LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = LauncherTheme.dp(ctx, 8);
        row.setLayoutParams(lp);
        return row;
    }

    private Stepper addStepper(LinearLayout row, String title, List<Option> options, boolean leftCol) {
        Context ctx = getContext();
        LinearLayout tile = new LinearLayout(ctx);
        tile.setOrientation(HORIZONTAL);
        tile.setGravity(Gravity.CENTER_VERTICAL);
        tile.setBackground(LauncherTheme.stepperRowBg(ctx));
        tile.setPadding(LauncherTheme.dp(ctx, 14), LauncherTheme.dp(ctx, 10),
                LauncherTheme.dp(ctx, 14), LauncherTheme.dp(ctx, 10));
        tile.setFocusable(true);
        tile.setClickable(true);
        LauncherTheme.attachFocusMotion(tile, 1.015f);

        TextView label = new TextView(ctx);
        label.setText(title);
        label.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        label.setTextColor(LauncherTheme.MUTED);
        tile.addView(label, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        TextView value = new TextView(ctx);
        value.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        value.setTypeface(Typeface.DEFAULT_BOLD);
        value.setTextColor(LauncherTheme.FOG);
        value.setGravity(Gravity.END);
        tile.addView(value, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));

        LayoutParams lp = new LayoutParams(0, LauncherTheme.dp(ctx, 46), 1f);
        if (leftCol) lp.rightMargin = LauncherTheme.dp(ctx, 6);
        else lp.leftMargin = LauncherTheme.dp(ctx, 6);
        row.addView(tile, lp);

        final Stepper stepper = new Stepper(tile, value, options);
        tile.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                cycle(stepper, 1);
            }
        });
        tile.setOnKeyListener(new OnKeyListener() {
            @Override
            public boolean onKey(View v, int keyCode, KeyEvent event) {
                if (event.getAction() == KeyEvent.ACTION_DOWN
                        && (keyCode == KeyEvent.KEYCODE_BUTTON_X || keyCode == KeyEvent.KEYCODE_BUTTON_Y)) {
                    cycle(stepper, -1);
                    return true;
                }
                return false;
            }
        });
        steppers.add(stepper);
        return stepper;
    }

    private void cycle(Stepper stepper, int delta) {
        if (stepper.options.isEmpty()) return;
        int next = (stepper.index + delta + stepper.options.size()) % stepper.options.size();
        stepper.index = next;
        Option chosen = stepper.options.get(next);
        if (config.setBatch(chosen.writes)) {
            stepper.valueText.setText(chosen.label);
            updateSummary();
            statusLine.setText("Saved to user/config/crimson_shift.toml");
            statusLine.setTextColor(LauncherTheme.GREEN);
            if (listener != null) listener.onSettingsChanged();
        }
    }

    void reload() {
        config.ensureInitialized();
        driverStepper.options.clear();
        driverStepper.options.addAll(buildDriverOptions());

        selectMatching(rendererStepper, config.get("crimson_native_renderer", "native"));
        selectMatching(qualityStepper, config.get("crimson_native_renderer_quality", "1"));
        selectMatching(scaleStepper, config.get("crimson_native_render_scale_pct", "75"));
        String upscalerRaw = config.get("present_effect", "sgsr2");
        if ("none".equalsIgnoreCase(upscalerRaw)) upscalerRaw = "bilinear";
        selectMatching(upscalerStepper, upscalerRaw);
        selectMatching(msaaStepper, config.get("crimson_native_renderer_msaa", "1"));
        selectMatching(bypassStepper, config.get("crimson_native_renderer_bypass_stage", "5"));
        selectMatching(fpsStepper, config.get("host_present_fps_limit", "60"));
        String driverRaw = config.getOrDefault("android_gpu_driver", "auto");
        if ("system".equalsIgnoreCase(driverRaw)) driverRaw = "";
        selectMatching(driverStepper, driverRaw);

        updateSummary();
        statusLine.setText("D-pad / Stick to move · A to cycle · X/Y previous · Saved to crimson_shift.toml.");
        statusLine.setTextColor(LauncherTheme.MUTED);
    }

    private void updateSummary() {
        int outW = parseInt(config.get("crimson_native_target_width", "1920"), 1920);
        int outH = parseInt(config.get("crimson_native_target_height", "1080"), 1080);
        int pct = parseInt(config.get("crimson_native_render_scale_pct", "75"), 75);
        int msaa = parseInt(config.get("crimson_native_renderer_msaa", "1"), 1);
        String stage = config.get("crimson_native_renderer_bypass_stage", "5");
        int inW = Math.max(320, Math.round(outW * (pct / 100f) / 2f) * 2);
        int inH = Math.max(180, Math.round(outH * (pct / 100f) / 2f) * 2);
        String renderer = LauncherConfig.formatRenderer(config.get("crimson_native_renderer", "native"));
        String upscaler = LauncherConfig.formatUpscaler(config.get("present_effect", "sgsr2"));
        String fps = LauncherConfig.formatFpsCap(config.get("host_present_fps_limit", "60"));
        String msaaLabel = msaa <= 1 ? "1x MSAA" : (msaa + "x MSAA");
        if ("Xenos (Compat)".equals(renderer)) {
            summaryLine.setText("Xenos Compatibility · " + outW + " × " + outH + " · " + fps);
        } else {
            summaryLine.setText(String.format(Locale.ROOT,
                    "Stage %s · %d × %d (%d%%) · %s · %s · %s",
                    stage, inW, inH, pct, msaaLabel, upscaler, fps));
        }
    }

    private static int parseInt(String value, int fallback) {
        try {
            return Integer.parseInt(value.trim());
        } catch (Exception e) {
            return fallback;
        }
    }

    private void selectMatching(Stepper stepper, String rawValue) {
        String needle = rawValue == null ? "" : rawValue.trim();
        for (int i = 0; i < stepper.options.size(); i++) {
            String lit = stepper.options.get(i).writes[0][1];
            String unquoted = lit.length() >= 2 && lit.startsWith("\"") && lit.endsWith("\"")
                    ? lit.substring(1, lit.length() - 1) : lit;
            if (unquoted.equalsIgnoreCase(needle)) {
                stepper.index = i;
                stepper.valueText.setText(stepper.options.get(i).label);
                return;
            }
        }
        stepper.index = 0;
        stepper.valueText.setText(stepper.options.isEmpty() ? "" : stepper.options.get(0).label);
    }

    private static List<Option> buildRendererOptions() {
        List<Option> list = new ArrayList<>();
        list.add(new Option("Native ForzaTech", "crimson_native_renderer", "\"native\""));
        list.add(new Option("Xenos (Compat)", "crimson_native_renderer", "\"xenos\""));
        return list;
    }

    private static List<Option> buildQualityOptions() {
        List<Option> list = new ArrayList<>();
        list.add(new Option("Low", "crimson_native_renderer_quality", "0"));
        list.add(new Option("Medium (60 FPS)", "crimson_native_renderer_quality", "1"));
        list.add(new Option("High", "crimson_native_renderer_quality", "2"));
        list.add(new Option("Ultra", "crimson_native_renderer_quality", "3"));
        list.add(new Option("Retail Pure", "crimson_native_renderer_quality", "4"));
        return list;
    }

    private static List<Option> buildScaleOptions() {
        List<Option> list = new ArrayList<>();
        list.add(new Option("65%", "crimson_native_render_scale_pct", "65"));
        list.add(new Option("75% (60 FPS)", "crimson_native_render_scale_pct", "75"));
        list.add(new Option("85%", "crimson_native_render_scale_pct", "85"));
        list.add(new Option("100%", "crimson_native_render_scale_pct", "100"));
        return list;
    }

    private static List<Option> buildUpscalerOptions() {
        List<Option> list = new ArrayList<>();
        list.add(new Option("Qualcomm SGSR 2", "present_effect", "\"sgsr2\""));
        list.add(new Option("Off (Native)", "present_effect", "\"bilinear\""));
        list.add(new Option("FSR 3", "present_effect", "\"fsr3\""));
        list.add(new Option("FSR 2", "present_effect", "\"fsr2\""));
        list.add(new Option("Native TAA", "present_effect", "\"taa\""));
        list.add(new Option("FSR 1", "present_effect", "\"fsr\""));
        return list;
    }

    private static List<Option> buildMsaaOptions() {
        List<Option> list = new ArrayList<>();
        list.add(new Option("Off (1x)", "crimson_native_renderer_msaa", "1"));
        list.add(new Option("2x MSAA", "crimson_native_renderer_msaa", "2"));
        list.add(new Option("4x MSAA", "crimson_native_renderer_msaa", "4"));
        return list;
    }

    private static List<Option> buildBypassOptions() {
        List<Option> list = new ArrayList<>();
        list.add(new Option("Stage 5 (Full Zero)", "crimson_native_renderer_bypass_stage", "5"));
        list.add(new Option("Stage 4 (Race Zero)", "crimson_native_renderer_bypass_stage", "4"));
        list.add(new Option("Stage 3 (Hybrid)", "crimson_native_renderer_bypass_stage", "3"));
        return list;
    }

    private static List<Option> buildFpsOptions() {
        List<Option> list = new ArrayList<>();
        list.add(new Option("60 FPS", "host_present_fps_limit", "60"));
        list.add(new Option("90 FPS", "host_present_fps_limit", "90"));
        list.add(new Option("120 FPS", "host_present_fps_limit", "120"));
        list.add(new Option("Unlocked", "host_present_fps_limit", "0"));
        return list;
    }

    private List<Option> buildDriverOptions() {
        List<Option> list = new ArrayList<>();
        String rec = config.recommendedDriver(LauncherConfig.detectAdrenoModel());
        list.add(new Option(rec != null ? "Auto (" + rec + ")" : "Auto", "android_gpu_driver", "\"auto\""));
        list.add(new Option("System Adreno", "android_gpu_driver", "\"\""));

        Set<String> drivers = new LinkedHashSet<>();
        drivers.add(LauncherConfig.DRIVER_TURNIP_SHIFT_V1);
        drivers.add(LauncherConfig.DRIVER_TURNIP_GEN8_V37);
        drivers.addAll(config.installedDrivers());
        for (String name : drivers) {
            list.add(new Option(name, "android_gpu_driver", LauncherConfig.quote(name)));
        }
        return list;
    }
}
