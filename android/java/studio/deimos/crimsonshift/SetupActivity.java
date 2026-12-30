package studio.deimos.crimsonshift;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.text.InputFilter;
import android.text.InputType;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Date;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Unified console-style Android launcher and installer for Crimson Shift (Forza Motorsport 4 TU4).
 *
 * Features:
 *  - Racing-carbon &amp; crimson backdrop matching the Avalonia desktop launcher
 *  - Controller-first navigation (D-pad, Left Stick, LB/RB tabs, A/B/X/Y/START)
 *  - 8-stepper ConsoleSettingsView for Graphics, Upscaler, Bypass Stage, FPS, and GPU Driver
 *  - Pure-Java on-device XDVDFS/STFS/ZIP Disc 1 + Disc 2 + TU v4 + Marketplace DLC importer
 *  - PC Wi-Fi pairing &amp; Range-resumed transfer + Wi-Fi APK self-update via PackageInstaller
 */
public class SetupActivity extends Activity implements View.OnClickListener {
    private static final String TAG = "CrimsonShiftSetup";
    private static final int HTTP_PORT = 47635;
    private static final int DISCOVERY_PORT = 47636;
    private static final String DISCOVER = "CRIMSON-SHIFT-DISCOVER 1";
    private static final String HERE = "CRIMSON-SHIFT-HERE";
    private static final String API = "/crimson/v1/";
    private static final String CODE_HEADER = "X-Crimson-Code";
    private static final int REQUEST_FOLDER = 0x4353;
    private static final int REQUEST_FILES = 0x4355;

    private static final int TAB_PLAY = 0;
    private static final int TAB_GRAPHICS = 1;
    private static final int TAB_FILES = 2;
    private static final int TAB_SYSTEM = 3;
    private static final String[] TAB_LABELS = {"Play", "Graphics", "Files & Wi-Fi", "System"};

    static final String GAME_FILE = "game/disc/default.xex";
    static final String UPDATE_DIR = "game/update/disc001";
    static final String DISC2_RAW_PACKS = "game/disc2-raw/Content/0000000000000000/4D530910/00000002";
    static final String DISC2_RAW_PACKS_LOWER = "game/disc2-raw/content/0000000000000000/4D530910/00000002";
    static final String DLC_RAW_DIR = "game/dlc-raw";
    static final String CONTENT_DIR = "game/content/0000000000000000/4D530910/00000002";
    static final String INCOMPLETE = "game/.copy-incomplete";
    static final String TU4_INCOMPLETE = "game/update/.copy-incomplete";
    static final String SETUP_ACTION = "studio.deimos.crimsonshift.SETUP";
    static final String CONFIG_FILE = "user/config/crimson_shift.toml";
    private static final String INSTALL_STATUS = "studio.deimos.crimsonshift.INSTALL_STATUS";
    private static final String[] VERTEX_STORES_FALLBACK = {
            "--vulkan_require_vertex_pipeline_stores_and_atomics=false"};

    private File base;
    private LauncherConfig config;
    private int currentTab = TAB_PLAY;
    private final TextView[] tabButtons = new TextView[TAB_LABELS.length];
    private final View[] tabPages = new View[TAB_LABELS.length];

    // Play tab views
    private TextView heroHeadline;
    private TextView heroSubhead;
    private LinearLayout pillDisc1;
    private LinearLayout pillTu4;
    private LinearLayout pillExtra;
    private Button playButton;
    private Button quickSetupButton;
    private Button quickGraphicsButton;
    private Button exitButton;
    private LinearLayout playUpdateBanner;
    private TextView playUpdateBannerText;
    private Button playUpdateButton;
    private TextView summaryRenderer;
    private TextView summaryDisplay;
    private TextView summaryDriver;
    private TextView summaryContent;
    private TextView summaryStorage;
    private TextView nonAdrenoWarning;

    // Graphics tab
    private ConsoleSettingsView settingsView;

    // Files & Wi-Fi tab
    private LinearLayout discoveryPill;
    private EditText addressField;
    private EditText codeField;
    private Button connectButton;
    private LinearLayout updateCard;
    private TextView updateText;
    private Button updateButton;
    private LinearLayout groupsBox;
    private TextView spaceText;
    private Button copyButton;
    private ProgressBar progress;
    private TextView progressText;
    private Button filesButton;
    private Button folderButton;
    private TextView fileCheckDisc1;
    private TextView fileCheckTu4;
    private TextView fileCheckDisc2;
    private TextView fileCheckDlc;

    // System tab
    private CheckBox vertexStoresCheck;
    private Button refreshDiscoveryButton;
    private Button systemExitButton;

    // Bottom bar
    private TextView footerStatusText;
    private LinearLayout footerLegendBox;

    // Runtime state
    private BroadcastReceiver installReceiver;
    private final Map<String, CheckBox> groupChecks = new LinkedHashMap<>();
    private JSONObject manifest;
    private String server;
    private volatile boolean busy;
    private volatile boolean discovering;
    private String installedVersionName = "";
    private String installedBuildTime = "";

    // Touch-mode-proof console focus cursor
    private View selectedView;
    private long lastStickMoveMs;
    private int lastStickDir;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        base = chooseBase();
        config = new LauncherConfig(base);
        config.ensureInitialized();
        Intent intent = getIntent();
        if (gameReady() && intent != null && intent.getBooleanExtra("autostart", false)) {
            startGame(true);
            return;
        }
        if (intent != null && intent.getBooleanExtra("show_when_locked", false)) {
            setShowWhenLocked(true);
            setTurnScreenOn(true);
        }
        readPackageMetadata();
        buildLayout();
        int initialTab = intent != null ? intent.getIntExtra("tab", TAB_PLAY) : TAB_PLAY;
        selectTab(initialTab, false);
        refresh();
        startDiscovery();
        installReceiver = new BroadcastReceiver() {
            @Override
            public void onReceive(Context context, Intent status) {
                installStatus(status);
            }
        };
        if (Build.VERSION.SDK_INT >= 33) {
            registerReceiver(installReceiver, new IntentFilter(INSTALL_STATUS), Context.RECEIVER_NOT_EXPORTED);
        } else {
            registerReceiver(installReceiver, new IntentFilter(INSTALL_STATUS));
        }
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        if (playButton == null) {
            readPackageMetadata();
            buildLayout();
            startDiscovery();
        }
        int requestedTab = intent != null ? intent.getIntExtra("tab", -1) : -1;
        selectTab(requestedTab >= 0 && requestedTab < TAB_LABELS.length ? requestedTab : TAB_PLAY, true);
        if (settingsView != null) settingsView.reload();
        refresh();
    }

    @Override
    protected void onResume() {
        super.onResume();
        applyImmersiveFullscreen();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) applyImmersiveFullscreen();
    }

    @SuppressWarnings("deprecation")
    private void applyImmersiveFullscreen() {
        if (getWindow() == null) return;
        getWindow().setStatusBarColor(Color.TRANSPARENT);
        getWindow().setNavigationBarColor(Color.TRANSPARENT);
        if (Build.VERSION.SDK_INT >= 30) {
            getWindow().setDecorFitsSystemWindows(false);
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
                            | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
        }
    }

    @Override
    protected void onDestroy() {
        discovering = false;
        if (installReceiver != null) {
            try { unregisterReceiver(installReceiver); } catch (IllegalArgumentException ignored) {}
        }
        super.onDestroy();
    }

    private File chooseBase() {
        File[] folders = getExternalFilesDirs(null);
        File first = null;
        if (folders != null) {
            for (File folder : folders) {
                if (folder == null) continue;
                if (first == null) first = folder;
                if (new File(folder, GAME_FILE).isFile()) return folder;
            }
        }
        return first != null ? first : getFilesDir();
    }

    private void readPackageMetadata() {
        try {
            PackageInfo info = Build.VERSION.SDK_INT >= 33
                    ? getPackageManager().getPackageInfo(getPackageName(), PackageManager.PackageInfoFlags.of(0))
                    : getPackageManager().getPackageInfo(getPackageName(), 0);
            installedVersionName = info.versionName != null ? info.versionName : "";
        } catch (PackageManager.NameNotFoundException ignored) {
            installedVersionName = "";
        }
        try (InputStream in = getAssets().open("crimson_shift_build.json")) {
            JSONObject own = new JSONObject(readAll(in));
            installedBuildTime = own.optString("built_utc", "")
                    .replaceFirst("\\..*$", "").replace('T', ' ');
        } catch (IOException | JSONException ignored) {
            installedBuildTime = "";
        }
    }

    private boolean disc1Ready() {
        return new File(base, GAME_FILE).isFile() && !new File(base, INCOMPLETE).exists();
    }

    private boolean tu4Ready() {
        if (new File(base, TU4_INCOMPLETE).exists()) return false;
        for (String req : GameArchiveImporter.TU4_DISC1_REQUIRED_FILES) {
            if (!new File(base, UPDATE_DIR + "/" + req).isFile()) return false;
        }
        return true;
    }

    private int countDisc2Packs() {
        int count = countFilesIn(new File(base, DISC2_RAW_PACKS));
        if (count == 0) count = countFilesIn(new File(base, DISC2_RAW_PACKS_LOWER));
        return count;
    }

    private int countDlcPacks() {
        File dir = new File(base, DLC_RAW_DIR);
        File[] files = dir.listFiles();
        if (files == null) return 0;
        int n = 0;
        for (File f : files) {
            if (f.isFile() && !f.getName().endsWith(".json")) n++;
        }
        return n;
    }

    private static int countFilesIn(File dir) {
        File[] files = dir.listFiles();
        if (files == null) return 0;
        int n = 0;
        for (File f : files) if (f.isFile()) n++;
        return n;
    }

    private boolean gameReady() {
        return disc1Ready() && tu4Ready();
    }

    private void startGame(boolean returnToLauncher) {
        Intent game = new Intent(this, CrimsonShiftActivity.class);
        Intent intent = getIntent();
        if (intent != null && intent.getExtras() != null) {
            game.putExtras(intent.getExtras());
            game.removeExtra("setup");
            game.removeExtra("tab");
        }
        game.putExtra("return_to_launcher", returnToLauncher);
        startActivity(game);
        finish();
    }

    // ---- Controller-First D-Pad + Left-Stick Navigation -----------------

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int code = event.getKeyCode();
        View focused = getCurrentFocus();
        boolean editingText = currentTab == TAB_FILES
                && focused instanceof EditText
                && focused.hasFocus()
                && focused.isShown();

        if (event.getAction() == KeyEvent.ACTION_DOWN) {
            if (code == KeyEvent.KEYCODE_BUTTON_L1) {
                clearTextFocus();
                selectTab((currentTab + TAB_LABELS.length - 1) % TAB_LABELS.length, true);
                return true;
            }
            if (code == KeyEvent.KEYCODE_BUTTON_R1) {
                clearTextFocus();
                selectTab((currentTab + 1) % TAB_LABELS.length, true);
                return true;
            }
            if (code == KeyEvent.KEYCODE_BUTTON_START && gameReady() && !busy) {
                startGame(true);
                return true;
            }
            if (code == KeyEvent.KEYCODE_BUTTON_B) {
                if (editingText) {
                    clearTextFocus();
                    return true;
                }
                if (currentTab != TAB_PLAY) {
                    selectTab(TAB_PLAY, true);
                    return true;
                }
                if (exitButton != null && selectedView != exitButton) {
                    setSelectedView(exitButton);
                    return true;
                }
                return super.dispatchKeyEvent(event);
            }
            if (!editingText) {
                if (code == KeyEvent.KEYCODE_DPAD_LEFT) { moveSelection(View.FOCUS_LEFT); return true; }
                if (code == KeyEvent.KEYCODE_DPAD_RIGHT) { moveSelection(View.FOCUS_RIGHT); return true; }
                if (code == KeyEvent.KEYCODE_DPAD_UP) { moveSelection(View.FOCUS_UP); return true; }
                if (code == KeyEvent.KEYCODE_DPAD_DOWN) { moveSelection(View.FOCUS_DOWN); return true; }
                if (code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_DPAD_CENTER
                        || code == KeyEvent.KEYCODE_ENTER) {
                    activateSelection();
                    return true;
                }
                if (currentTab == TAB_GRAPHICS && settingsView != null
                        && (code == KeyEvent.KEYCODE_BUTTON_X || code == KeyEvent.KEYCODE_BUTTON_Y)) {
                    if (settingsView.cycleBackward(selectedView)) return true;
                }
            }
        } else if (event.getAction() == KeyEvent.ACTION_UP && !editingText) {
            if (code == KeyEvent.KEYCODE_DPAD_LEFT || code == KeyEvent.KEYCODE_DPAD_RIGHT
                    || code == KeyEvent.KEYCODE_DPAD_UP || code == KeyEvent.KEYCODE_DPAD_DOWN
                    || code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_DPAD_CENTER
                    || code == KeyEvent.KEYCODE_BUTTON_L1 || code == KeyEvent.KEYCODE_BUTTON_R1
                    || code == KeyEvent.KEYCODE_BUTTON_X || code == KeyEvent.KEYCODE_BUTTON_Y) {
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        int src = event.getSource();
        boolean isPadMotion = (src & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                || (src & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                || (src & InputDevice.SOURCE_DPAD) == InputDevice.SOURCE_DPAD;
        if (isPadMotion && event.getActionMasked() == MotionEvent.ACTION_MOVE) {
            float x = dominantAxis(event.getAxisValue(MotionEvent.AXIS_X),
                    event.getAxisValue(MotionEvent.AXIS_HAT_X));
            float y = dominantAxis(event.getAxisValue(MotionEvent.AXIS_Y),
                    event.getAxisValue(MotionEvent.AXIS_HAT_Y));
            int dir = 0;
            if (Math.abs(x) > Math.abs(y)) {
                if (x < -0.50f) dir = View.FOCUS_LEFT;
                else if (x > 0.50f) dir = View.FOCUS_RIGHT;
            } else {
                if (y < -0.50f) dir = View.FOCUS_UP;
                else if (y > 0.50f) dir = View.FOCUS_DOWN;
            }
            if (dir == 0) {
                if (Math.abs(x) < 0.22f && Math.abs(y) < 0.22f) lastStickDir = 0;
                return true;
            }
            long now = SystemClock.uptimeMillis();
            if (dir != lastStickDir || now - lastStickMoveMs >= 180L) {
                lastStickDir = dir;
                lastStickMoveMs = now;
                clearTextFocus();
                moveSelection(dir);
            }
            return true;
        }
        return super.dispatchGenericMotionEvent(event);
    }

    private static float dominantAxis(float primary, float secondary) {
        return Math.abs(secondary) > Math.abs(primary) ? secondary : primary;
    }

    private void clearTextFocus() {
        View focused = getCurrentFocus();
        if (focused instanceof EditText) {
            focused.clearFocus();
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm != null) imm.hideSoftInputFromWindow(focused.getWindowToken(), 0);
        }
    }

    private List<View> navigableViewsForTab(int tab) {
        List<View> list = new ArrayList<>();
        if (tab == TAB_PLAY) {
            addIfNavigable(list, playButton);
            addIfNavigable(list, quickSetupButton);
            addIfNavigable(list, quickGraphicsButton);
            addIfNavigable(list, exitButton);
            addIfNavigable(list, playUpdateButton);
        } else if (tab == TAB_GRAPHICS && settingsView != null) {
            list.addAll(settingsView.focusableViews());
        } else if (tab == TAB_FILES) {
            addIfNavigable(list, addressField);
            addIfNavigable(list, codeField);
            addIfNavigable(list, connectButton);
            addIfNavigable(list, filesButton);
            addIfNavigable(list, folderButton);
            addIfNavigable(list, updateButton);
            for (CheckBox cb : groupChecks.values()) addIfNavigable(list, cb);
            addIfNavigable(list, copyButton);
        } else if (tab == TAB_SYSTEM) {
            addIfNavigable(list, vertexStoresCheck);
            addIfNavigable(list, refreshDiscoveryButton);
            addIfNavigable(list, systemExitButton);
        }
        return list;
    }

    private static void addIfNavigable(List<View> list, View view) {
        if (view != null && view.getVisibility() == View.VISIBLE && view.isEnabled()) {
            list.add(view);
        }
    }

    private void setSelectedView(View target) {
        if (selectedView == target) {
            if (selectedView != null) selectedView.setSelected(true);
            return;
        }
        if (selectedView != null) {
            selectedView.setSelected(false);
            float prevScale = selectedView.getTag() instanceof Float ? (Float) selectedView.getTag() : 1.025f;
            LauncherTheme.animateHighlight(selectedView, false, prevScale);
        }
        selectedView = target;
        if (selectedView != null) {
            selectedView.setSelected(true);
            float nextScale = selectedView.getTag() instanceof Float ? (Float) selectedView.getTag() : 1.025f;
            LauncherTheme.animateHighlight(selectedView, true, nextScale);
            selectedView.requestRectangleOnScreen(
                    new Rect(0, 0, selectedView.getWidth(), selectedView.getHeight()), false);
        }
    }

    private void moveSelection(int direction) {
        List<View> candidates = navigableViewsForTab(currentTab);
        if (candidates.isEmpty()) return;
        if (selectedView == null || !candidates.contains(selectedView)) {
            setSelectedView(candidates.get(0));
            return;
        }
        int[] curPos = new int[2];
        selectedView.getLocationOnScreen(curPos);
        float curX = curPos[0] + selectedView.getWidth() * 0.5f;
        float curY = curPos[1] + selectedView.getHeight() * 0.5f;

        View best = null;
        double bestScore = Double.MAX_VALUE;
        int[] candPos = new int[2];
        for (View cand : candidates) {
            if (cand == selectedView) continue;
            cand.getLocationOnScreen(candPos);
            float cx = candPos[0] + cand.getWidth() * 0.5f;
            float cy = candPos[1] + cand.getHeight() * 0.5f;
            float dx = cx - curX;
            float dy = cy - curY;
            boolean matches;
            double primary;
            double cross;
            if (direction == View.FOCUS_LEFT) {
                matches = dx < -8f; primary = -dx; cross = Math.abs(dy);
            } else if (direction == View.FOCUS_RIGHT) {
                matches = dx > 8f; primary = dx; cross = Math.abs(dy);
            } else if (direction == View.FOCUS_UP) {
                matches = dy < -8f; primary = -dy; cross = Math.abs(dx);
            } else {
                matches = dy > 8f; primary = dy; cross = Math.abs(dx);
            }
            if (!matches) continue;
            double score = primary + cross * 2.5;
            if (score < bestScore) {
                bestScore = score;
                best = cand;
            }
        }
        if (best != null) setSelectedView(best);
    }

    private void activateSelection() {
        List<View> candidates = navigableViewsForTab(currentTab);
        if (selectedView == null || !candidates.contains(selectedView)) {
            if (!candidates.isEmpty()) setSelectedView(candidates.get(0));
            return;
        }
        if (selectedView instanceof EditText) {
            selectedView.requestFocus();
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm != null) imm.showSoftInput(selectedView, InputMethodManager.SHOW_IMPLICIT);
            return;
        }
        selectedView.performClick();
    }

    // ---- Layout ---------------------------------------------------------

    private int dp(float value) {
        return LauncherTheme.dp(this, value);
    }

    private void buildLayout() {
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN);

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(LauncherTheme.INK);
        root.setFocusable(true);
        root.setFocusableInTouchMode(true);

        root.addView(new CrimsonBackdropView(this), new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        LinearLayout shell = new LinearLayout(this);
        shell.setOrientation(LinearLayout.VERTICAL);
        shell.setClipChildren(false);
        root.addView(shell, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        shell.addView(buildTopBar());

        FrameLayout stage = new FrameLayout(this);
        stage.setClipChildren(false);
        shell.addView(stage, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        tabPages[TAB_PLAY] = buildPlayTab();
        tabPages[TAB_GRAPHICS] = buildGraphicsTab();
        tabPages[TAB_FILES] = buildFilesTab();
        tabPages[TAB_SYSTEM] = buildSystemTab();
        for (View page : tabPages) {
            page.setVisibility(View.GONE);
            stage.addView(page, new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }

        shell.addView(buildBottomBar());
        setContentView(root);
        root.requestFocus();
        applyImmersiveFullscreen();
    }

    private View buildTopBar() {
        LinearLayout bar = new LinearLayout(this);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setPadding(dp(28), dp(12), dp(28), dp(8));
        bar.setClipChildren(false);

        View badge = new View(this);
        badge.setBackground(LauncherTheme.roundRect(this, LauncherTheme.ACCENT, Color.TRANSPARENT, 0f, 3f));
        LinearLayout.LayoutParams badgeLp = new LinearLayout.LayoutParams(dp(8), dp(20));
        badgeLp.rightMargin = dp(10);
        bar.addView(badge, badgeLp);

        TextView brand = new TextView(this);
        brand.setText("CRIMSON SHIFT");
        brand.setTextSize(TypedValue.COMPLEX_UNIT_SP, 17);
        brand.setTypeface(Typeface.DEFAULT_BOLD);
        brand.setLetterSpacing(0.12f);
        brand.setTextColor(LauncherTheme.FOG);
        bar.addView(brand);

        bar.addView(new View(this), new LinearLayout.LayoutParams(0, 1, 1f));

        LinearLayout nav = new LinearLayout(this);
        nav.setOrientation(LinearLayout.HORIZONTAL);
        nav.setGravity(Gravity.CENTER_VERTICAL);

        TextView lb = LauncherTheme.makeKeycap(this, "LB");
        LinearLayout.LayoutParams lbLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lbLp.rightMargin = dp(8);
        nav.addView(lb, lbLp);

        for (int i = 0; i < TAB_LABELS.length; i++) {
            final int index = i;
            TextView tab = new TextView(this);
            tab.setText(TAB_LABELS[i]);
            tab.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
            tab.setTypeface(Typeface.DEFAULT_BOLD);
            tab.setPadding(dp(14), dp(7), dp(14), dp(7));
            tab.setGravity(Gravity.CENTER);
            tab.setFocusable(false);
            tab.setClickable(true);
            tab.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    selectTab(index, true);
                }
            });
            LinearLayout.LayoutParams tabLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            if (i > 0) tabLp.leftMargin = dp(6);
            nav.addView(tab, tabLp);
            tabButtons[i] = tab;
        }

        TextView rb = LauncherTheme.makeKeycap(this, "RB");
        LinearLayout.LayoutParams rbLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        rbLp.leftMargin = dp(8);
        nav.addView(rb, rbLp);

        bar.addView(nav);
        return bar;
    }

    private View buildPlayTab() {
        ScrollView scroll = makeStageScroll();
        LinearLayout columns = new LinearLayout(this);
        columns.setOrientation(LinearLayout.HORIZONTAL);
        columns.setGravity(Gravity.CENTER_VERTICAL);
        columns.setPadding(dp(32), dp(16), dp(32), dp(18));
        columns.setClipChildren(false);
        scroll.addView(columns, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout left = new LinearLayout(this);
        left.setOrientation(LinearLayout.VERTICAL);
        left.setClipChildren(false);
        LinearLayout.LayoutParams leftLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.25f);
        leftLp.rightMargin = dp(28);
        columns.addView(left, leftLp);

        heroHeadline = new TextView(this);
        heroHeadline.setText("Forza Motorsport 4");
        heroHeadline.setTextSize(TypedValue.COMPLEX_UNIT_SP, 34);
        heroHeadline.setTypeface(Typeface.DEFAULT_BOLD);
        heroHeadline.setTextColor(LauncherTheme.FOG);
        left.addView(heroHeadline);

        heroSubhead = new TextView(this);
        heroSubhead.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        heroSubhead.setTextColor(LauncherTheme.MUTED);
        heroSubhead.setLineSpacing(0, 1.25f);
        LinearLayout.LayoutParams subLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        subLp.topMargin = dp(8);
        left.addView(heroSubhead, subLp);

        LinearLayout pillsRow = new LinearLayout(this);
        pillsRow.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams pillsLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        pillsLp.topMargin = dp(16);
        left.addView(pillsRow, pillsLp);

        pillDisc1 = LauncherTheme.makeStatusPill(this, "Disc 1", LauncherTheme.GREEN);
        pillsRow.addView(pillDisc1);

        pillTu4 = LauncherTheme.makeStatusPill(this, "TU v4", LauncherTheme.GREEN);
        LinearLayout.LayoutParams p2 = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        p2.leftMargin = dp(8);
        pillsRow.addView(pillTu4, p2);

        pillExtra = LauncherTheme.makeStatusPill(this, "Disc 2 · DLC", LauncherTheme.ACCENT);
        LinearLayout.LayoutParams p3 = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        p3.leftMargin = dp(8);
        pillsRow.addView(pillExtra, p3);

        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.setGravity(Gravity.CENTER_VERTICAL);
        actions.setClipChildren(false);
        LinearLayout.LayoutParams actLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        actLp.topMargin = dp(24);
        left.addView(actions, actLp);

        playButton = LauncherTheme.stylePrimaryButton(this, new Button(this));
        playButton.setText("Play");
        playButton.setMinimumWidth(dp(188));
        playButton.setOnClickListener(this);
        actions.addView(playButton);

        quickSetupButton = LauncherTheme.stylePrimaryButton(this, new Button(this));
        quickSetupButton.setText("Get Game Files");
        quickSetupButton.setMinimumWidth(dp(188));
        quickSetupButton.setVisibility(View.GONE);
        quickSetupButton.setOnClickListener(this);
        actions.addView(quickSetupButton);

        quickGraphicsButton = LauncherTheme.styleQuietButton(this, new Button(this), false);
        quickGraphicsButton.setText("Graphics");
        quickGraphicsButton.setOnClickListener(this);
        LinearLayout.LayoutParams gfxLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        gfxLp.leftMargin = dp(10);
        actions.addView(quickGraphicsButton, gfxLp);

        exitButton = LauncherTheme.styleQuietButton(this, new Button(this), true);
        exitButton.setText("Exit");
        exitButton.setOnClickListener(this);
        LinearLayout.LayoutParams exLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        exLp.leftMargin = dp(10);
        actions.addView(exitButton, exLp);

        playUpdateBanner = new LinearLayout(this);
        playUpdateBanner.setOrientation(LinearLayout.HORIZONTAL);
        playUpdateBanner.setGravity(Gravity.CENTER_VERTICAL);
        playUpdateBanner.setBackground(LauncherTheme.warningBannerBackground(this));
        playUpdateBanner.setPadding(dp(14), dp(10), dp(14), dp(10));
        playUpdateBanner.setVisibility(View.GONE);
        LinearLayout.LayoutParams updLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        updLp.topMargin = dp(16);
        left.addView(playUpdateBanner, updLp);

        playUpdateBannerText = new TextView(this);
        playUpdateBannerText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        playUpdateBannerText.setTextColor(LauncherTheme.FOG);
        playUpdateBanner.addView(playUpdateBannerText, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        playUpdateButton = LauncherTheme.styleQuietButton(this, new Button(this), false);
        playUpdateButton.setText("Update APK");
        playUpdateButton.setOnClickListener(this);
        LinearLayout.LayoutParams pubLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        pubLp.leftMargin = dp(10);
        playUpdateBanner.addView(playUpdateButton, pubLp);

        LinearLayout summaryCard = new LinearLayout(this);
        summaryCard.setOrientation(LinearLayout.VERTICAL);
        summaryCard.setBackground(LauncherTheme.cardBackground(this));
        summaryCard.setPadding(dp(20), dp(16), dp(20), dp(16));
        columns.addView(summaryCard, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 0.92f));

        summaryRenderer = addSummaryRow(summaryCard, "Renderer & Preset", false);
        summaryDisplay = addSummaryRow(summaryCard, "Upscaling & Frame Rate", true);
        summaryDriver = addSummaryRow(summaryCard, "GPU & Driver", true);
        summaryContent = addSummaryRow(summaryCard, "Disc 2 & Marketplace DLC", true);
        summaryStorage = addSummaryRow(summaryCard, "Free Storage", true);

        nonAdrenoWarning = new TextView(this);
        nonAdrenoWarning.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        nonAdrenoWarning.setTextColor(LauncherTheme.GOLD);
        nonAdrenoWarning.setText("Non-Adreno GPU detected. If the game exits on startup, enable the vertex-stores fallback under System.");
        nonAdrenoWarning.setVisibility(View.GONE);
        LinearLayout.LayoutParams warnLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        warnLp.topMargin = dp(10);
        summaryCard.addView(nonAdrenoWarning, warnLp);

        return scroll;
    }

    private TextView addSummaryRow(LinearLayout parent, String label, boolean withDivider) {
        if (withDivider) parent.addView(LauncherTheme.divider(this, 9, 9));
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.VERTICAL);
        parent.addView(row);

        TextView k = new TextView(this);
        k.setText(label);
        k.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f);
        k.setTextColor(LauncherTheme.MUTED);
        row.addView(k);

        TextView v = new TextView(this);
        v.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        v.setTypeface(Typeface.DEFAULT_BOLD);
        v.setTextColor(LauncherTheme.FOG);
        LinearLayout.LayoutParams vlp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        vlp.topMargin = dp(2);
        row.addView(v, vlp);
        return v;
    }

    private View buildGraphicsTab() {
        ScrollView scroll = makeStageScroll();
        LinearLayout wrap = new LinearLayout(this);
        wrap.setOrientation(LinearLayout.VERTICAL);
        wrap.setPadding(dp(32), dp(12), dp(32), dp(18));
        wrap.setClipChildren(false);
        scroll.addView(wrap, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        settingsView = new ConsoleSettingsView(this, config, new ConsoleSettingsView.Listener() {
            @Override
            public void onSettingsChanged() {
                refreshSummary();
            }
        });
        wrap.addView(settingsView, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return scroll;
    }

    private View buildFilesTab() {
        ScrollView scroll = makeStageScroll();
        LinearLayout columns = new LinearLayout(this);
        columns.setOrientation(LinearLayout.HORIZONTAL);
        columns.setPadding(dp(32), dp(12), dp(32), dp(22));
        columns.setClipChildren(false);
        scroll.addView(columns, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        // Left card: PC Wi-Fi pairing + APK self-update
        LinearLayout wifiCard = new LinearLayout(this);
        wifiCard.setOrientation(LinearLayout.VERTICAL);
        wifiCard.setBackground(LauncherTheme.cardBackground(this));
        wifiCard.setPadding(dp(20), dp(16), dp(20), dp(16));
        wifiCard.setClipChildren(false);
        LinearLayout.LayoutParams leftLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.35f);
        leftLp.rightMargin = dp(14);
        columns.addView(wifiCard, leftLp);

        TextView wifiTitle = new TextView(this);
        wifiTitle.setText("Transfer from PC over Wi-Fi");
        wifiTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        wifiTitle.setTypeface(Typeface.DEFAULT_BOLD);
        wifiTitle.setTextColor(LauncherTheme.FOG);
        wifiCard.addView(wifiTitle);

        TextView wifiHint = new TextView(this);
        wifiHint.setText("Open Crimson Shift Launcher → Android Wi-Fi / QR on your PC and enter the 6-digit pairing code.");
        wifiHint.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        wifiHint.setTextColor(LauncherTheme.MUTED);
        LinearLayout.LayoutParams whLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        whLp.topMargin = dp(4);
        wifiCard.addView(wifiHint, whLp);

        discoveryPill = LauncherTheme.makeStatusPill(this, "Looking for PC on local network…", LauncherTheme.GOLD);
        LinearLayout.LayoutParams dpLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        dpLp.topMargin = dp(10);
        wifiCard.addView(discoveryPill, dpLp);

        LinearLayout inputsRow = new LinearLayout(this);
        inputsRow.setOrientation(LinearLayout.HORIZONTAL);
        inputsRow.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams irLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        irLp.topMargin = dp(12);
        wifiCard.addView(inputsRow, irLp);

        addressField = LauncherTheme.styleInputField(this, new EditText(this));
        addressField.setHint("PC IP (192.168.x.x)");
        addressField.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        addressField.setSingleLine(true);
        LinearLayout.LayoutParams afLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.25f);
        afLp.rightMargin = dp(8);
        inputsRow.addView(addressField, afLp);

        codeField = LauncherTheme.styleInputField(this, new EditText(this));
        codeField.setHint("6-digit code");
        codeField.setInputType(InputType.TYPE_CLASS_NUMBER);
        codeField.setSingleLine(true);
        codeField.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        codeField.setTextColor(LauncherTheme.GOLD);
        codeField.setFilters(new InputFilter[] {new InputFilter.LengthFilter(6)});
        LinearLayout.LayoutParams cfLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f);
        cfLp.rightMargin = dp(8);
        inputsRow.addView(codeField, cfLp);

        connectButton = LauncherTheme.styleQuietButton(this, new Button(this), false);
        connectButton.setText("Connect");
        connectButton.setOnClickListener(this);
        inputsRow.addView(connectButton);

        updateCard = new LinearLayout(this);
        updateCard.setOrientation(LinearLayout.VERTICAL);
        updateCard.setBackground(LauncherTheme.warningBannerBackground(this));
        updateCard.setPadding(dp(12), dp(10), dp(12), dp(10));
        updateCard.setVisibility(View.GONE);
        LinearLayout.LayoutParams ucLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        ucLp.topMargin = dp(10);
        wifiCard.addView(updateCard, ucLp);

        updateText = new TextView(this);
        updateText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        updateText.setTextColor(LauncherTheme.FOG);
        updateCard.addView(updateText);

        updateButton = LauncherTheme.stylePrimaryButton(this, new Button(this));
        updateButton.setText("Install APK Update");
        updateButton.setVisibility(View.GONE);
        updateButton.setOnClickListener(this);
        LinearLayout.LayoutParams ubLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        ubLp.topMargin = dp(8);
        updateCard.addView(updateButton, ubLp);

        groupsBox = new LinearLayout(this);
        groupsBox.setOrientation(LinearLayout.VERTICAL);
        LinearLayout.LayoutParams gbLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        gbLp.topMargin = dp(8);
        wifiCard.addView(groupsBox, gbLp);

        spaceText = new TextView(this);
        spaceText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        spaceText.setTextColor(LauncherTheme.MUTED);
        spaceText.setVisibility(View.GONE);
        LinearLayout.LayoutParams stLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        stLp.topMargin = dp(6);
        wifiCard.addView(spaceText, stLp);

        copyButton = LauncherTheme.stylePrimaryButton(this, new Button(this));
        copyButton.setText("Copy to Device");
        copyButton.setVisibility(View.GONE);
        copyButton.setOnClickListener(this);
        LinearLayout.LayoutParams cbLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        cbLp.topMargin = dp(10);
        wifiCard.addView(copyButton, cbLp);

        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(1000);
        progress.setProgressDrawable(LauncherTheme.progressBarDrawable(this));
        progress.setVisibility(View.GONE);
        LinearLayout.LayoutParams prLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(6));
        prLp.topMargin = dp(12);
        wifiCard.addView(progress, prLp);

        progressText = new TextView(this);
        progressText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        progressText.setTextColor(LauncherTheme.FOG);
        LinearLayout.LayoutParams ptLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        ptLp.topMargin = dp(6);
        wifiCard.addView(progressText, ptLp);

        // Right card: On-device ISO / STFS / ZIP / Folder importer + checklist
        LinearLayout folderCard = new LinearLayout(this);
        folderCard.setOrientation(LinearLayout.VERTICAL);
        folderCard.setBackground(LauncherTheme.cardBackground(this));
        folderCard.setPadding(dp(20), dp(16), dp(20), dp(16));
        folderCard.setClipChildren(false);
        columns.addView(folderCard, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 0.92f));

        TextView folderTitle = new TextView(this);
        folderTitle.setText("On-Device Import (ISO / STFS / ZIP)");
        folderTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        folderTitle.setTypeface(Typeface.DEFAULT_BOLD);
        folderTitle.setTextColor(LauncherTheme.FOG);
        folderCard.addView(folderTitle);

        TextView folderDesc = new TextView(this);
        folderDesc.setText("Import FM4 Disc 1 ISO, Disc 2 ISO, Title Update v4 (tu00000008_00000000 / ZIP), and Marketplace DLC STFS packs directly on-device.");
        folderDesc.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        folderDesc.setTextColor(LauncherTheme.MUTED);
        folderDesc.setLineSpacing(0, 1.2f);
        LinearLayout.LayoutParams fdLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        fdLp.topMargin = dp(6);
        folderCard.addView(folderDesc, fdLp);

        LinearLayout importButtons = new LinearLayout(this);
        importButtons.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams ibLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        ibLp.topMargin = dp(12);
        folderCard.addView(importButtons, ibLp);

        filesButton = LauncherTheme.styleQuietButton(this, new Button(this), false);
        filesButton.setText("Choose Files…");
        filesButton.setOnClickListener(this);
        importButtons.addView(filesButton);

        folderButton = LauncherTheme.styleQuietButton(this, new Button(this), false);
        folderButton.setText("Choose Folder…");
        folderButton.setOnClickListener(this);
        LinearLayout.LayoutParams fbLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        fbLp.leftMargin = dp(10);
        importButtons.addView(folderButton, fbLp);

        folderCard.addView(LauncherTheme.divider(this, 14, 10));

        TextView checkHeader = new TextView(this);
        checkHeader.setText("Installed FM4 Content");
        checkHeader.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        checkHeader.setTypeface(Typeface.DEFAULT_BOLD);
        checkHeader.setTextColor(LauncherTheme.MUTED);
        folderCard.addView(checkHeader);

        fileCheckDisc1 = addChecklistLine(folderCard);
        fileCheckTu4 = addChecklistLine(folderCard);
        fileCheckDisc2 = addChecklistLine(folderCard);
        fileCheckDlc = addChecklistLine(folderCard);

        return scroll;
    }

    private TextView addChecklistLine(LinearLayout parent) {
        TextView tv = new TextView(this);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        tv.setTypeface(Typeface.MONOSPACE);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(5);
        parent.addView(tv, lp);
        return tv;
    }

    private View buildSystemTab() {
        ScrollView scroll = makeStageScroll();
        LinearLayout columns = new LinearLayout(this);
        columns.setOrientation(LinearLayout.HORIZONTAL);
        columns.setPadding(dp(32), dp(12), dp(32), dp(22));
        columns.setClipChildren(false);
        scroll.addView(columns, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout infoCard = new LinearLayout(this);
        infoCard.setOrientation(LinearLayout.VERTICAL);
        infoCard.setBackground(LauncherTheme.cardBackground(this));
        infoCard.setPadding(dp(20), dp(16), dp(20), dp(16));
        LinearLayout.LayoutParams leftLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.05f);
        leftLp.rightMargin = dp(14);
        columns.addView(infoCard, leftLp);

        TextView devTitle = new TextView(this);
        devTitle.setText("Device & Build");
        devTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        devTitle.setTypeface(Typeface.DEFAULT_BOLD);
        devTitle.setTextColor(LauncherTheme.FOG);
        infoCard.addView(devTitle);

        TextView r1 = addSummaryRow(infoCard, "Device", true);
        r1.setText(Build.MODEL + " · Android " + Build.VERSION.RELEASE);

        TextView r2 = addSummaryRow(infoCard, "GPU & Recommended Driver", true);
        String rec = config.recommendedDriver(LauncherConfig.detectAdrenoModel());
        r2.setText(LauncherConfig.gpuLabel() + " · " + (rec != null ? rec : "System Adreno"));

        TextView r3 = addSummaryRow(infoCard, "Crimson Shift Build", true);
        String verText = installedVersionName.isEmpty() ? "Android Build" : "v" + installedVersionName;
        if (!installedBuildTime.isEmpty()) verText += " · " + installedBuildTime + " UTC";
        r3.setText(verText);

        TextView r4 = addSummaryRow(infoCard, "Data Directory", true);
        r4.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f);
        r4.setTypeface(Typeface.MONOSPACE);
        r4.setTextColor(LauncherTheme.MUTED);
        r4.setText(base.getAbsolutePath());

        LinearLayout compatCard = new LinearLayout(this);
        compatCard.setOrientation(LinearLayout.VERTICAL);
        compatCard.setBackground(LauncherTheme.cardBackground(this));
        compatCard.setPadding(dp(20), dp(16), dp(20), dp(16));
        columns.addView(compatCard, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

        TextView expTitle = new TextView(this);
        expTitle.setText("Compatibility");
        expTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        expTitle.setTypeface(Typeface.DEFAULT_BOLD);
        expTitle.setTextColor(LauncherTheme.FOG);
        compatCard.addView(expTitle);

        TextView expDesc = new TextView(this);
        expDesc.setText("For Mali GPUs (Tensor, Exynos, Dimensity) where the title closes at startup. Leave off on Snapdragon / Adreno.");
        expDesc.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        expDesc.setTextColor(LauncherTheme.MUTED);
        LinearLayout.LayoutParams edLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        edLp.topMargin = dp(6);
        compatCard.addView(expDesc, edLp);

        vertexStoresCheck = new CheckBox(this);
        vertexStoresCheck.setText("Allow GPUs without vertex shader stores");
        vertexStoresCheck.setTextColor(LauncherTheme.FOG);
        vertexStoresCheck.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        vertexStoresCheck.setButtonTintList(ColorStateList.valueOf(LauncherTheme.ACCENT));
        vertexStoresCheck.setChecked(hasArguments(VERTEX_STORES_FALLBACK));
        vertexStoresCheck.setFocusable(true);
        vertexStoresCheck.setBackground(LauncherTheme.stepperRowBg(this));
        vertexStoresCheck.setPadding(dp(10), dp(10), dp(12), dp(10));
        vertexStoresCheck.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override
            public void onCheckedChanged(CompoundButton view, boolean checked) {
                try {
                    setArguments(VERTEX_STORES_FALLBACK, checked);
                    refreshSummary();
                } catch (IOException error) {
                    Log.w(TAG, "launch arguments not written", error);
                }
            }
        });
        LinearLayout.LayoutParams vcLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        vcLp.topMargin = dp(12);
        compatCard.addView(vertexStoresCheck, vcLp);

        compatCard.addView(LauncherTheme.divider(this, 16, 14));

        LinearLayout sysActions = new LinearLayout(this);
        sysActions.setOrientation(LinearLayout.HORIZONTAL);
        compatCard.addView(sysActions);

        refreshDiscoveryButton = LauncherTheme.styleQuietButton(this, new Button(this), false);
        refreshDiscoveryButton.setText("Retry PC Discovery");
        refreshDiscoveryButton.setOnClickListener(this);
        sysActions.addView(refreshDiscoveryButton);

        systemExitButton = LauncherTheme.styleQuietButton(this, new Button(this), true);
        systemExitButton.setText("Exit App");
        systemExitButton.setOnClickListener(this);
        LinearLayout.LayoutParams seLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        seLp.leftMargin = dp(10);
        sysActions.addView(systemExitButton, seLp);

        return scroll;
    }

    private View buildBottomBar() {
        LinearLayout container = new LinearLayout(this);
        container.setOrientation(LinearLayout.VERTICAL);

        View topHairline = new View(this);
        topHairline.setBackgroundColor(LauncherTheme.LINE);
        container.addView(topHairline, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(1)));

        LinearLayout bar = new LinearLayout(this);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setBackgroundColor(LauncherTheme.BAR_BG);
        bar.setPadding(dp(28), dp(7), dp(28), dp(7));
        container.addView(bar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(38)));

        footerStatusText = new TextView(this);
        footerStatusText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        footerStatusText.setTextColor(LauncherTheme.MUTED);
        bar.addView(footerStatusText, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        footerLegendBox = new LinearLayout(this);
        footerLegendBox.setOrientation(LinearLayout.HORIZONTAL);
        footerLegendBox.setGravity(Gravity.CENTER_VERTICAL);
        bar.addView(footerLegendBox);

        return container;
    }

    private ScrollView makeStageScroll() {
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setVerticalScrollBarEnabled(false);
        scroll.setClipChildren(false);
        return scroll;
    }

    private void selectTab(int index, boolean focusContent) {
        if (index < 0 || index >= TAB_LABELS.length) index = TAB_PLAY;
        currentTab = index;
        for (int i = 0; i < TAB_LABELS.length; i++) {
            boolean selected = (i == currentTab);
            tabPages[i].setVisibility(selected ? View.VISIBLE : View.GONE);
            tabButtons[i].setBackground(LauncherTheme.tabPillBg(this, selected));
            tabButtons[i].setTextColor(selected ? LauncherTheme.FOG : LauncherTheme.MUTED);
        }
        if (currentTab == TAB_GRAPHICS && settingsView != null) settingsView.reload();
        updateFooterLegend();
        if (focusContent) {
            focusPrimaryForTab(currentTab);
        } else {
            tabPages[currentTab].post(new Runnable() {
                @Override
                public void run() {
                    focusPrimaryForTab(currentTab);
                }
            });
        }
    }

    private void focusPrimaryForTab(int tab) {
        View target = null;
        if (tab == TAB_PLAY) target = gameReady() ? playButton : quickSetupButton;
        else if (tab == TAB_GRAPHICS && settingsView != null) target = settingsView.primaryFocusable();
        else if (tab == TAB_FILES) target = copyButton != null && copyButton.getVisibility() == View.VISIBLE ? copyButton : connectButton;
        else if (tab == TAB_SYSTEM) target = vertexStoresCheck;
        if (target != null && target.getVisibility() == View.VISIBLE) setSelectedView(target);
    }

    private void updateFooterLegend() {
        if (footerLegendBox == null) return;
        footerLegendBox.removeAllViews();
        addLegendItem("LB / RB", "Tabs");
        if (currentTab == TAB_GRAPHICS) {
            addLegendItem("A", "Cycle");
            addLegendItem("X", "Previous");
        } else {
            addLegendItem("A", "Select");
        }
        if (currentTab == TAB_PLAY && gameReady()) addLegendItem("START", "Launch");
        addLegendItem("B", currentTab == TAB_PLAY ? "Exit" : "Back");
    }

    private void addLegendItem(String key, String label) {
        LinearLayout item = new LinearLayout(this);
        item.setOrientation(LinearLayout.HORIZONTAL);
        item.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.leftMargin = dp(12);
        footerLegendBox.addView(item, lp);

        item.addView(LauncherTheme.makeKeycap(this, key));
        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f);
        tv.setTextColor(LauncherTheme.MUTED);
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        tlp.leftMargin = dp(5);
        item.addView(tv, tlp);
    }

    @Override
    public void onClick(View view) {
        if (view == connectButton) connect();
        else if (view == copyButton) startCopy();
        else if (view == filesButton) chooseFiles();
        else if (view == folderButton) chooseFolder();
        else if (view == playButton) startGame(true);
        else if (view == quickSetupButton) selectTab(TAB_FILES, true);
        else if (view == quickGraphicsButton) selectTab(TAB_GRAPHICS, true);
        else if (view == exitButton || view == systemExitButton) finishAndRemoveTask();
        else if (view == updateButton || view == playUpdateButton) installUpdate();
        else if (view == refreshDiscoveryButton) {
            discovering = false;
            LauncherTheme.updateStatusPill(discoveryPill, "Looking for PC on local network…", LauncherTheme.GOLD);
            startDiscovery();
            selectTab(TAB_FILES, true);
        }
    }

    private void later(final TextView view, final String text) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                view.setText(text);
            }
        });
    }

    private void refreshLater() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                refresh();
            }
        });
    }

    private void refresh() {
        boolean haveDisc1 = disc1Ready();
        boolean haveTu4 = tu4Ready();
        boolean ready = haveDisc1 && haveTu4;
        int disc2Count = countDisc2Packs();
        int dlcCount = countDlcPacks();

        if (ready) {
            heroHeadline.setText("Forza Motorsport 4");
            heroSubhead.setText("USA Retail 1.0 + Title Update v4 are verified. Press Play (A/START) to race at 60 fps, or tune Graphics and Drivers above.");
        } else if (haveDisc1) {
            heroHeadline.setText("Title Update v4 needed");
            heroSubhead.setText("Disc 1 is installed. Import tu00000008_00000000 (.zip or STFS) or transfer from your PC over Wi-Fi.");
        } else {
            heroHeadline.setText("Set up Forza Motorsport 4");
            heroSubhead.setText("Import FM4 USA 1.0 Disc 1, Disc 2, Title Update v4, and Marketplace DLC directly on-device or over Wi-Fi from your PC.");
        }

        LauncherTheme.updateStatusPill(pillDisc1,
                haveDisc1 ? "Disc 1 Ready" : "Disc 1 Missing",
                haveDisc1 ? LauncherTheme.GREEN : LauncherTheme.GOLD);
        LauncherTheme.updateStatusPill(pillTu4,
                haveTu4 ? "TU v4 Ready" : "TU v4 Missing",
                haveTu4 ? LauncherTheme.GREEN : LauncherTheme.GOLD);
        LauncherTheme.updateStatusPill(pillExtra,
                String.format(Locale.ROOT, "D2: %d · DLC: %d", disc2Count, dlcCount),
                (disc2Count > 0 || dlcCount > 0) ? LauncherTheme.GREEN : LauncherTheme.MUTED);

        playButton.setVisibility(ready ? View.VISIBLE : View.GONE);
        playButton.setEnabled(ready && !busy);
        quickSetupButton.setVisibility(ready ? View.GONE : View.VISIBLE);
        quickSetupButton.setEnabled(!busy);
        quickGraphicsButton.setEnabled(!busy);
        exitButton.setEnabled(!busy);
        if (systemExitButton != null) systemExitButton.setEnabled(!busy);
        connectButton.setEnabled(!busy);
        if (filesButton != null) filesButton.setEnabled(!busy);
        folderButton.setEnabled(!busy);
        copyButton.setEnabled(!busy);
        updateButton.setEnabled(!busy);
        playUpdateButton.setEnabled(!busy);

        updateFileCheck(fileCheckDisc1, "Disc 1 (USA 1.0 default.xex)", haveDisc1);
        updateFileCheck(fileCheckTu4, "Title Update v4 (disc001/*.xexp + media.zip)", haveTu4);
        updateFileCheck(fileCheckDisc2, "Disc 2 Car Packs (" + disc2Count + " pack(s))", disc2Count > 0);
        updateFileCheck(fileCheckDlc, "Marketplace DLC (" + dlcCount + " pack(s))", dlcCount > 0);

        refreshSummary();
        updateFooterLegend();
    }

    private void updateFileCheck(TextView tv, String label, boolean ok) {
        if (tv == null) return;
        tv.setText((ok ? "[OK] " : "[--] ") + label);
        tv.setTextColor(ok ? LauncherTheme.GREEN : LauncherTheme.MUTED);
    }

    private void refreshSummary() {
        String rendererRaw = config.get("crimson_native_renderer", "native");
        String bypass = config.get("crimson_native_renderer_bypass_stage", "5");
        String qualityRaw = config.get("crimson_native_renderer_quality", "1");
        String scale = config.get("crimson_native_render_scale_pct", "75");
        String msaa = config.get("crimson_native_renderer_msaa", "1");
        String upscaler = LauncherConfig.formatUpscaler(config.get("present_effect", "sgsr2"));
        String fps = LauncherConfig.formatFpsCap(config.get("host_present_fps_limit", "60"));
        String driver = config.formatDriver(config.getOrDefault("android_gpu_driver", "auto"));

        summaryRenderer.setText(LauncherConfig.formatRenderer(rendererRaw)
                + " · Stage " + bypass + " · " + LauncherConfig.formatQuality(qualityRaw));
        summaryDisplay.setText(upscaler + " (" + scale + "%) · " + msaa + "x MSAA · " + fps);
        summaryDriver.setText(LauncherConfig.gpuLabel() + " · " + driver);
        summaryContent.setText("Disc 2: " + countDisc2Packs() + " packs · DLC: " + countDlcPacks() + " packs");
        summaryStorage.setText(size(base.getUsableSpace()) + " available");

        boolean nonAdreno = !new File("/sys/class/kgsl/kgsl-3d0").exists() && !hasArguments(VERTEX_STORES_FALLBACK);
        nonAdrenoWarning.setVisibility(nonAdreno ? View.VISIBLE : View.GONE);

        String ver = installedVersionName.isEmpty() ? "" : " · v" + installedVersionName;
        footerStatusText.setText(Build.MODEL + " · " + LauncherConfig.gpuLabel() + ver);
    }

    // ---- Wi-Fi Discovery, Pairing & APK Self-Update ---------------------

    private void startDiscovery() {
        discovering = true;
        new Thread(new Runnable() {
            @Override
            public void run() {
                discover();
            }
        }, "PcDiscovery").start();
    }

    private void discover() {
        byte[] request = DISCOVER.getBytes(StandardCharsets.US_ASCII);
        try (DatagramSocket socket = new DatagramSocket()) {
            socket.setBroadcast(true);
            socket.setSoTimeout(1500);
            long until = System.currentTimeMillis() + 60_000;
            while (discovering && System.currentTimeMillis() < until) {
                for (InetAddress target : broadcastAddresses()) {
                    try {
                        socket.send(new DatagramPacket(request, request.length, target, DISCOVERY_PORT));
                    } catch (IOException ignored) {
                    }
                }
                try {
                    byte[] buffer = new byte[256];
                    DatagramPacket reply = new DatagramPacket(buffer, buffer.length);
                    socket.receive(reply);
                    String[] parts = new String(buffer, 0, reply.getLength(), StandardCharsets.US_ASCII)
                            .trim().split(" ", 4);
                    if (parts.length >= 3 && parts[0].equals(HERE)) {
                        final String address = reply.getAddress().getHostAddress() + ":" + parts[2];
                        final String name = parts.length > 3 ? parts[3] : "PC";
                        runOnUiThread(new Runnable() {
                            @Override
                            public void run() {
                                LauncherTheme.updateStatusPill(discoveryPill,
                                        "Found " + name + " at " + address, LauncherTheme.GREEN);
                                if (addressField.getText().length() == 0) addressField.setText(address);
                            }
                        });
                        return;
                    }
                } catch (SocketTimeoutException ignored) {
                }
            }
            runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    LauncherTheme.updateStatusPill(discoveryPill,
                            "PC not found automatically — enter address manually", LauncherTheme.MUTED);
                }
            });
        } catch (IOException error) {
            Log.w(TAG, "discovery failed", error);
        }
    }

    private static List<InetAddress> broadcastAddresses() {
        List<InetAddress> result = new ArrayList<>();
        try {
            for (NetworkInterface adapter : Collections.list(NetworkInterface.getNetworkInterfaces())) {
                if (!adapter.isUp() || adapter.isLoopback()) continue;
                for (InterfaceAddress address : adapter.getInterfaceAddresses()) {
                    if (address.getBroadcast() != null) result.add(address.getBroadcast());
                }
            }
            result.add(InetAddress.getByName("255.255.255.255"));
        } catch (IOException ignored) {
        }
        return result;
    }

    private void connect() {
        String address = addressField.getText().toString().trim()
                .replaceFirst("^https?://", "").replaceAll("/.*$", "");
        final String code = codeField.getText().toString().trim();
        if (address.isEmpty() || code.length() != 6) {
            progressText.setText("Enter the PC's address and six-digit pairing code.");
            progressText.setTextColor(LauncherTheme.GOLD);
            return;
        }
        final String host = address.contains(":") ? address : address + ":" + HTTP_PORT;
        busy = true;
        refresh();
        progressText.setText("Connecting to " + host + "…");
        progressText.setTextColor(LauncherTheme.FOG);
        new Thread(new Runnable() {
            @Override
            public void run() {
                fetchManifest(host, code);
            }
        }, "PcConnect").start();
    }

    private void fetchManifest(final String host, String code) {
        try {
            HttpURLConnection connection = open("http://" + host + API + "manifest", code, 0);
            int status = connection.getResponseCode();
            if (status == 403) throw new IOException("refused by PC (check pairing code)");
            if (status != 200) throw new IOException("PC answered HTTP " + status);
            final JSONObject result = new JSONObject(readAll(connection.getInputStream()));
            discovering = false;
            runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    server = host;
                    manifest = result;
                    showGroups();
                    showUpdate();
                    LauncherTheme.updateStatusPill(discoveryPill,
                            "Connected to " + result.optString("name", host), LauncherTheme.GREEN);
                    progressText.setText("Connected to " + result.optString("name", host) + ".");
                    progressText.setTextColor(LauncherTheme.GREEN);
                }
            });
        } catch (IOException | JSONException error) {
            runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    progressText.setText("Could not connect: " + error.getMessage());
                    progressText.setTextColor(LauncherTheme.RED);
                }
            });
        } finally {
            busy = false;
            refreshLater();
        }
    }

    private HttpURLConnection open(String url, String code, long offset) throws IOException {
        HttpURLConnection connection = (HttpURLConnection) new URL(url).openConnection();
        connection.setConnectTimeout(8000);
        connection.setReadTimeout(30000);
        connection.setRequestProperty(CODE_HEADER, code);
        if (offset > 0) connection.setRequestProperty("Range", "bytes=" + offset + "-");
        return connection;
    }

    private void showGroups() {
        groupsBox.removeAllViews();
        groupChecks.clear();
        JSONArray groups = manifest.optJSONArray("groups");
        if (groups == null) return;
        boolean ready = gameReady();
        for (int i = 0; i < groups.length(); i++) {
            JSONObject group = groups.optJSONObject(i);
            if (group == null) continue;
            final String id = group.optString("id");
            CheckBox check = new CheckBox(this);
            check.setTextColor(LauncherTheme.FOG);
            check.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
            check.setButtonTintList(ColorStateList.valueOf(LauncherTheme.ACCENT));
            check.setText(group.optString("label") + " (" + size(group.optLong("bytes")) + ")");
            check.setChecked(id.equals("game") ? !ready : group.optBoolean("selected"));
            check.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
                @Override
                public void onCheckedChanged(CompoundButton view, boolean checked) {
                    updateSpace();
                }
            });
            groupsBox.addView(check);
            groupChecks.put(id, check);
        }
        spaceText.setVisibility(View.VISIBLE);
        copyButton.setVisibility(View.VISIBLE);
        updateSpace();
    }

    private void updateSpace() {
        long total = 0;
        JSONArray groups = manifest.optJSONArray("groups");
        for (int i = 0; groups != null && i < groups.length(); i++) {
            JSONObject g = groups.optJSONObject(i);
            CheckBox cb = groupChecks.get(g.optString("id"));
            if (cb != null && cb.isChecked()) total += g.optLong("bytes");
        }
        spaceText.setText("Selected: " + size(total) + " · Free on device: " + size(base.getUsableSpace()));
    }

    private void showUpdate() {
        updateCard.setVisibility(View.GONE);
        updateButton.setVisibility(View.GONE);
        playUpdateBanner.setVisibility(View.GONE);
        JSONObject apk = manifest.optJSONObject("apk");
        if (apk == null) return;
        long offeredCode = apk.optLong("version_code");
        long installedCode;
        try {
            PackageInfo info = Build.VERSION.SDK_INT >= 33
                    ? getPackageManager().getPackageInfo(getPackageName(), PackageManager.PackageInfoFlags.of(0))
                    : getPackageManager().getPackageInfo(getPackageName(), 0);
            installedCode = info.getLongVersionCode();
        } catch (PackageManager.NameNotFoundException error) {
            return;
        }
        String offeredBuilt = apk.optString("built_utc", "");
        boolean newer = offeredCode > installedCode
                || (offeredCode == installedCode && !offeredBuilt.isEmpty()
                    && offeredBuilt.replaceFirst("\\..*$", "").replace('T', ' ').compareTo(installedBuildTime) > 0);
        if (!newer) return;
        String ver = apk.optString("version", "newer");
        updateText.setText("Newer Crimson Shift APK available from PC (v" + ver + "). Your game files and saves stay intact.");
        updateCard.setVisibility(View.VISIBLE);
        updateButton.setVisibility(View.VISIBLE);
        playUpdateBannerText.setText("Newer Crimson Shift APK (v" + ver + ") available from PC.");
        playUpdateBanner.setVisibility(View.VISIBLE);
    }

    private void installUpdate() {
        if (manifest == null || server == null) return;
        if (!getPackageManager().canRequestPackageInstalls()) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                        Uri.parse("package:" + getPackageName())));
            } catch (Exception error) {
                Log.w(TAG, "no install permission screen", error);
            }
            selectTab(TAB_FILES, false);
            progressText.setText("Allow Crimson Shift to install apps, then tap Install APK Update again.");
            progressText.setTextColor(LauncherTheme.GOLD);
            return;
        }
        final JSONObject apk = manifest.optJSONObject("apk");
        if (apk == null) return;
        final String code = codeField.getText().toString().trim();
        selectTab(TAB_FILES, false);
        busy = true;
        refresh();
        progress.setVisibility(View.VISIBLE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        new Thread(new Runnable() {
            @Override
            public void run() {
                try {
                    File file = new File(getCacheDir(), "crimson-shift-update.apk");
                    long size = apk.optLong("bytes");
                    fetch(code, API + "apk", file, size, new long[] {0}, size, 1, 1, System.currentTimeMillis());
                    commitUpdate(file);
                    finishTask("Confirm the system installer prompt to finish updating.", true);
                } catch (IOException error) {
                    Log.e(TAG, "APK self-update failed", error);
                    finishTask("APK update failed: " + error.getMessage(), false);
                }
            }
        }, "ApkUpdate").start();
    }

    private void commitUpdate(File file) throws IOException {
        PackageInstaller installer = getPackageManager().getPackageInstaller();
        PackageInstaller.SessionParams params =
                new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        params.setAppPackageName(getPackageName());
        params.setSize(file.length());
        int id = installer.createSession(params);
        try (PackageInstaller.Session session = installer.openSession(id)) {
            try (InputStream in = new FileInputStream(file);
                 OutputStream out = session.openWrite("crimson-shift.apk", 0, file.length())) {
                copy(in, out, null);
                session.fsync(out);
            }
            Intent status = new Intent(INSTALL_STATUS).setPackage(getPackageName());
            PendingIntent callback = PendingIntent.getBroadcast(this, id, status,
                    PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE);
            session.commit(callback.getIntentSender());
        } catch (IOException | RuntimeException error) {
            installer.abandonSession(id);
            throw error instanceof IOException ? (IOException) error : new IOException(error.getMessage());
        }
        file.delete();
    }

    @SuppressWarnings("deprecation")
    private void installStatus(Intent status) {
        int result = status.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        if (result == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            Intent confirm = Build.VERSION.SDK_INT >= 33
                    ? status.getParcelableExtra(Intent.EXTRA_INTENT, Intent.class)
                    : (Intent) status.getParcelableExtra(Intent.EXTRA_INTENT);
            if (confirm != null) {
                try { startActivity(confirm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)); }
                catch (Exception error) { progressText.setText("Installer error: " + error.getMessage()); }
            }
            return;
        }
        if (result == PackageInstaller.STATUS_SUCCESS) {
            progressText.setText("Crimson Shift updated. Reopen the app.");
            progressText.setTextColor(LauncherTheme.GREEN);
            return;
        }
        String msg = status.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);
        progressText.setText("APK update did not complete" + (msg != null ? ": " + msg : "."));
        progressText.setTextColor(LauncherTheme.GOLD);
    }

    private void startCopy() {
        if (manifest == null || server == null) return;
        final String code = codeField.getText().toString().trim();
        final List<String> chosen = new ArrayList<>();
        for (Map.Entry<String, CheckBox> entry : groupChecks.entrySet()) {
            if (entry.getValue().isChecked()) chosen.add(entry.getKey());
        }
        if (chosen.isEmpty()) return;
        busy = true;
        refresh();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        progress.setVisibility(View.VISIBLE);
        new Thread(new Runnable() {
            @Override
            public void run() {
                try {
                    copyFromPc(code, chosen);
                    finishTask("Transfer complete. Return to Play to race!", true);
                } catch (IOException | JSONException error) {
                    Log.e(TAG, "Wi-Fi copy failed", error);
                    finishTask("Transfer stopped: " + error.getMessage(), false);
                }
            }
        }, "PcCopy").start();
    }

    private void copyFromPc(String code, List<String> chosen) throws IOException, JSONException {
        List<JSONObject> files = new ArrayList<>();
        long total = 0;
        long needed = 0;
        JSONArray groups = manifest.getJSONArray("groups");
        boolean hasGame = chosen.contains("game");
        for (int i = 0; i < groups.length(); i++) {
            JSONObject g = groups.getJSONObject(i);
            if (!chosen.contains(g.getString("id"))) continue;
            JSONArray list = g.getJSONArray("files");
            for (int j = 0; j < list.length(); j++) {
                JSONObject f = list.getJSONObject(j);
                File target = destination(f.getString("path"));
                long sz = f.getLong("size");
                total += sz;
                if (target.length() != sz) needed += sz;
                files.add(f);
            }
        }
        if (needed > base.getUsableSpace() - (256L << 20)) {
            throw new IOException("not enough free space (" + size(needed) + " needed)");
        }
        if (chosen.contains("save")) backUpSave();
        File incomplete = new File(base, INCOMPLETE);
        if (hasGame) {
            incomplete.getParentFile().mkdirs();
            new FileOutputStream(incomplete).close();
        }
        long[] done = {0};
        long started = System.currentTimeMillis();
        for (int i = 0; i < files.size(); i++) {
            JSONObject f = files.get(i);
            long sz = f.getLong("size");
            File target = destination(f.getString("path"));
            if (target.length() != sz) {
                fetch(code, API + "file/" + f.getInt("index"), target, sz, done, total, i + 1, files.size(), started);
            } else {
                done[0] += sz;
            }
        }
        if (hasGame) incomplete.delete();
    }

    private File destination(String path) throws IOException {
        if (!(path.startsWith("game/disc/") || path.startsWith("game/update/")
                || path.startsWith("game/disc2-raw/") || path.startsWith("game/dlc-raw/")
                || path.startsWith("game/content/") || path.startsWith("user/"))
                || path.contains("\\")) {
            throw new IOException("unexpected path " + path);
        }
        for (String part : path.split("/")) {
            if (part.isEmpty() || part.equals(".") || part.equals("..")) {
                throw new IOException("unexpected path " + path);
            }
        }
        File target = new File(base, path);
        if (!target.getCanonicalPath().startsWith(base.getCanonicalPath() + File.separator)) {
            throw new IOException("unexpected path " + path);
        }
        return target;
    }

    private void fetch(String code, String resource, File target, long size, final long[] done,
                       final long total, final int number, final int count, final long started)
            throws IOException {
        File part = new File(target.getPath() + ".part");
        target.getParentFile().mkdirs();
        final long before = done[0];
        IOException last = null;
        for (int attempt = 0; attempt < 6; attempt++) {
            if (attempt > 0) {
                try { Thread.sleep(1500L * attempt); } catch (InterruptedException e) { throw new IOException("interrupted"); }
            }
            long offset = part.length();
            if (offset > size) { part.delete(); offset = 0; }
            try {
                HttpURLConnection conn = open("http://" + server + resource, code, offset);
                int status = conn.getResponseCode();
                if (status == 403) throw new IOException("pairing code refused");
                if (status != 200 && status != 206) throw new IOException("PC answered HTTP " + status);
                boolean append = status == 206;
                if (!append) offset = 0;
                final long startOffset = offset;
                try (InputStream in = conn.getInputStream();
                     OutputStream out = new FileOutputStream(part, append)) {
                    copy(in, out, new Progress() {
                        @Override
                        public void written(long bytes) {
                            done[0] = before + startOffset + bytes;
                            report(done[0], total, number, count, started);
                        }
                    });
                }
                if (size > 0 && part.length() != size) throw new IOException("incomplete download");
                if (target.exists() && !target.delete()) throw new IOException("cannot replace " + target.getName());
                if (!part.renameTo(target)) throw new IOException("cannot finish " + target.getName());
                done[0] = before + part.length();
                return;
            } catch (IOException error) {
                last = error;
            }
        }
        throw last != null ? last : new IOException("download failed");
    }

    private void backUpSave() throws IOException {
        File user = new File(base, "user");
        File[] entries = user.listFiles();
        if (entries == null || entries.length == 0) return;
        String stamp = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).format(new Date());
        File backup = new File(base, "user/save_backups/before-pc-save-" + stamp);
        for (File entry : entries) {
            String name = entry.getName();
            if (name.equals("cache") || name.equals("crashes") || name.equals("logs")
                    || name.equals("save_backups") || name.equals("drivers") || name.equals("config")) {
                continue;
            }
            copyTree(entry, new File(backup, name));
        }
    }

    private static void copyTree(File source, File target) throws IOException {
        if (source.isDirectory()) {
            target.mkdirs();
            File[] children = source.listFiles();
            if (children == null) return;
            for (File child : children) copyTree(child, new File(target, child.getName()));
            return;
        }
        target.getParentFile().mkdirs();
        try (InputStream in = new FileInputStream(source); OutputStream out = new FileOutputStream(target)) {
            copy(in, out, null);
        }
    }

    // ---- On-Device Import (ISO / STFS / ZIP / Folder) -------------------

    private void chooseFiles() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try { startActivityForResult(intent, REQUEST_FILES); }
        catch (Exception error) { progressText.setText("No document picker available."); }
    }

    private void chooseFolder() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        try { startActivityForResult(intent, REQUEST_FOLDER); }
        catch (Exception error) { progressText.setText("No folder picker available."); }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null) return;

        if (requestCode == REQUEST_FILES) {
            final List<Uri> uris = new ArrayList<>();
            ClipData clip = data.getClipData();
            if (clip != null && clip.getItemCount() > 0) {
                for (int i = 0; i < clip.getItemCount(); i++) {
                    Uri u = clip.getItemAt(i).getUri();
                    if (u != null) uris.add(u);
                }
            } else if (data.getData() != null) {
                uris.add(data.getData());
            }
            if (uris.isEmpty()) return;
            beginImportTask("FileImport", new Runnable() {
                @Override
                public void run() {
                    try {
                        String summary = importSelectedFiles(uris);
                        finishTask(summary, true);
                    } catch (IOException error) {
                        Log.e(TAG, "file import failed", error);
                        finishTask("Import stopped: " + error.getMessage(), false);
                    }
                }
            });
            return;
        }

        if (requestCode == REQUEST_FOLDER && data.getData() != null) {
            final Uri tree = data.getData();
            beginImportTask("FolderImport", new Runnable() {
                @Override
                public void run() {
                    try {
                        importFolder(tree);
                        finishTask("Folder import complete.", true);
                    } catch (IOException error) {
                        Log.e(TAG, "folder import failed", error);
                        finishTask("Folder import stopped: " + error.getMessage(), false);
                    }
                }
            });
        }
    }

    private void beginImportTask(String threadName, Runnable task) {
        busy = true;
        lastReport = 0;
        refresh();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        progress.setVisibility(View.VISIBLE);
        progress.setProgress(0);
        new Thread(task, threadName).start();
    }

    private void finishTask(final String message, final boolean success) {
        busy = false;
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                if (success) progress.setProgress(progress.getMax());
                progressText.setText(message);
                progressText.setTextColor(success ? LauncherTheme.GREEN : LauncherTheme.RED);
                refresh();
            }
        });
    }

    private GameArchiveImporter.ProgressListener archiveProgressListener() {
        final long started = System.currentTimeMillis();
        return new GameArchiveImporter.ProgressListener() {
            @Override
            public void onStatus(final String message) {
                lastReport = 0;
                runOnUiThread(new Runnable() {
                    @Override
                    public void run() {
                        progressText.setText(message);
                        progressText.setTextColor(LauncherTheme.FOG);
                    }
                });
            }

            @Override
            public void onProgress(long doneBytes, long totalBytes, int fileNumber, int fileCount) {
                report(doneBytes, totalBytes, fileNumber, fileCount, started);
            }
        };
    }

    private String importSelectedFiles(List<Uri> uris) throws IOException {
        List<String> imported = new ArrayList<>();
        for (Uri uri : uris) {
            String name = queryDisplayName(uri);
            String lower = name.toLowerCase(Locale.ROOT);
            byte[] magic = readMagic4(uri);

            if (GameArchiveImporter.isZipMagic(magic) || lower.endsWith(".zip")) {
                try (InputStream in = getContentResolver().openInputStream(uri)) {
                    if (in == null) throw new IOException("cannot open " + name);
                    GameArchiveImporter.importTitleUpdateZip(
                            in, new File(base, "game/update"), new File(base, "user/cache/import"),
                            new File(base, TU4_INCOMPLETE), archiveProgressListener());
                    imported.add("Title Update v4");
                }
                continue;
            }
            if (GameArchiveImporter.isStfsMagic(magic) || lower.equals(GameArchiveImporter.TU4_PACKAGE_NAME)) {
                try (InputStream in = getContentResolver().openInputStream(uri)) {
                    if (in == null) throw new IOException("cannot open " + name);
                    GameArchiveImporter.StfsImportResult res = GameArchiveImporter.importStfsStream(
                            in, name, new File(base, "game/update"), new File(base, DLC_RAW_DIR),
                            new File(base, "user/cache/import"), new File(base, TU4_INCOMPLETE),
                            archiveProgressListener());
                    imported.add(res.displayName);
                }
                continue;
            }
            if (lower.endsWith(".iso") || isIsoUri(uri)) {
                try (ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(uri, "r")) {
                    if (pfd == null) throw new IOException("cannot open ISO file " + name);
                    try (FileInputStream fis = new FileInputStream(pfd.getFileDescriptor());
                         FileChannel ch = fis.getChannel()) {
                        GameArchiveImporter.IsoImportResult res = GameArchiveImporter.extractIsoAuto(
                                ch, new File(base, "game"), new File(base, INCOMPLETE), archiveProgressListener());
                        imported.add("Disc " + res.discNumber + " (" + res.fileCount + " files)");
                    }
                }
                continue;
            }
            throw new IOException("Unsupported file \"" + name + "\". Select FM4 Disc 1/2 ISO, TU v4, or DLC STFS.");
        }
        return "Imported: " + join(imported, ", ") + ".";
    }

    private void importFolder(Uri tree) throws IOException {
        later(progressText, "Scanning folder for FM4 Disc 1, Disc 2, TU v4, and DLC…");
        String root = DocumentsContract.getTreeDocumentId(tree);
        List<DocEntry> files = new ArrayList<>();
        listDocuments(tree, root, "", files);

        int importedAny = 0;
        for (DocEntry e : files) {
            String lower = e.path.toLowerCase(Locale.ROOT);
            if (lower.endsWith(".iso") && isIsoUri(e.uri)) {
                try (ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(e.uri, "r")) {
                    if (pfd == null) continue;
                    try (FileInputStream fis = new FileInputStream(pfd.getFileDescriptor());
                         FileChannel ch = fis.getChannel()) {
                        GameArchiveImporter.extractIsoAuto(
                                ch, new File(base, "game"), new File(base, INCOMPLETE), archiveProgressListener());
                        importedAny++;
                    }
                }
            } else if (lower.endsWith(".zip") && isTitleUpdateZipUri(e.uri)) {
                try (InputStream in = getContentResolver().openInputStream(e.uri)) {
                    if (in != null) {
                        GameArchiveImporter.importTitleUpdateZip(
                                in, new File(base, "game/update"), new File(base, "user/cache/import"),
                                new File(base, TU4_INCOMPLETE), archiveProgressListener());
                        importedAny++;
                    }
                }
            } else {
                byte[] magic = readMagic4(e.uri);
                if (GameArchiveImporter.isStfsMagic(magic)) {
                    try (InputStream in = getContentResolver().openInputStream(e.uri)) {
                        if (in != null) {
                            GameArchiveImporter.importStfsStream(
                                    in, entryBaseName(e.path), new File(base, "game/update"),
                                    new File(base, DLC_RAW_DIR), new File(base, "user/cache/import"),
                                    new File(base, TU4_INCOMPLETE), archiveProgressListener());
                            importedAny++;
                        }
                    } catch (IOException ignoredNonFm4) {
                    }
                }
            }
        }
        if (importedAny == 0) {
            throw new IOException("No FM4 ISO, Title Update v4, or Marketplace DLC STFS files found in that folder.");
        }
    }

    private boolean isIsoUri(Uri uri) {
        try (ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(uri, "r")) {
            if (pfd == null) return false;
            try (FileInputStream fis = new FileInputStream(pfd.getFileDescriptor());
                 FileChannel ch = fis.getChannel()) {
                return GameArchiveImporter.isXdvdfsIso(ch);
            }
        } catch (IOException error) {
            return false;
        }
    }

    private boolean isTitleUpdateZipUri(Uri uri) {
        try (InputStream in = getContentResolver().openInputStream(uri)) {
            return in != null && GameArchiveImporter.zipLooksLikeTitleUpdate(in);
        } catch (IOException error) {
            return false;
        }
    }

    private byte[] readMagic4(Uri uri) {
        byte[] buf = new byte[4];
        try (InputStream in = getContentResolver().openInputStream(uri)) {
            if (in == null) return null;
            int off = 0;
            while (off < 4) {
                int r = in.read(buf, off, 4 - off);
                if (r <= 0) return null;
                off += r;
            }
            return buf;
        } catch (IOException error) {
            return null;
        }
    }

    private String queryDisplayName(Uri uri) {
        try (Cursor cursor = getContentResolver().query(
                uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                String n = cursor.getString(0);
                if (n != null && !n.isEmpty()) return n;
            }
        } catch (Exception ignored) {
        }
        String last = uri.getLastPathSegment();
        return last != null ? last : "selected";
    }

    private static final class DocEntry {
        final Uri uri;
        final String path;
        DocEntry(Uri uri, String path) { this.uri = uri; this.path = path; }
    }

    private void listDocuments(Uri tree, String document, String prefix, List<DocEntry> out) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, document);
        try (Cursor cursor = getContentResolver().query(children, new String[] {
                DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE}, null, null, null)) {
            if (cursor == null) return;
            while (cursor.moveToNext()) {
                String id = cursor.getString(0);
                String name = cursor.getString(1);
                if (name == null || name.isEmpty() || name.equals(".") || name.equals("..") || name.contains("/")) continue;
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(2))) {
                    if (name.equalsIgnoreCase("$SystemUpdate")) continue;
                    listDocuments(tree, id, prefix + name + "/", out);
                } else {
                    out.add(new DocEntry(DocumentsContract.buildDocumentUriUsingTree(tree, id), prefix + name));
                }
            }
        }
    }

    private static String entryBaseName(String path) {
        int slash = path.lastIndexOf('/');
        return slash >= 0 ? path.substring(slash + 1) : path;
    }

    // ---- Shared helpers -------------------------------------------------

    private long lastReport;

    private void report(long done, long total, int number, int count, long started) {
        long now = System.currentTimeMillis();
        if (now - lastReport < 250) return;
        lastReport = now;
        double seconds = Math.max(1, (now - started) / 1000.0);
        final String line = size(done) + " of " + size(total) + " · file " + number + " of " + count
                + " · " + size((long) (done / seconds)) + "/s";
        final int value = total > 0 ? (int) (done * 1000 / total) : 0;
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                progress.setProgress(value);
                progressText.setText(line);
                progressText.setTextColor(LauncherTheme.FOG);
            }
        });
    }

    private boolean hasArguments(String[] flags) {
        File file = new File(base, CrimsonShiftActivity.ARGUMENTS_FILE);
        if (!file.isFile()) return false;
        try (InputStream in = new FileInputStream(file)) {
            List<String> lines = new ArrayList<>();
            for (String line : readAll(in).split("\n")) lines.add(line.trim());
            for (String flag : flags) if (!lines.contains(flag)) return false;
            return true;
        } catch (IOException error) {
            return false;
        }
    }

    private void setArguments(String[] flags, boolean on) throws IOException {
        File file = new File(base, CrimsonShiftActivity.ARGUMENTS_FILE);
        file.getParentFile().mkdirs();
        List<String> lines = new ArrayList<>();
        if (file.isFile()) {
            try (InputStream in = new FileInputStream(file)) {
                for (String line : readAll(in).split("\n")) {
                    String trimmed = line.trim();
                    if (trimmed.isEmpty()) continue;
                    boolean match = false;
                    for (String known : flags) match |= trimmed.equals(known);
                    if (!match) lines.add(trimmed);
                }
            }
        }
        if (on) Collections.addAll(lines, flags);
        try (OutputStream out = new FileOutputStream(file)) {
            out.write((String.join("\n", lines) + "\n").getBytes(StandardCharsets.UTF_8));
        }
    }

    interface Progress {
        void written(long bytes);
    }

    private static void copy(InputStream in, OutputStream out, Progress progress) throws IOException {
        byte[] buffer = new byte[1 << 17];
        long written = 0;
        for (int read; (read = in.read(buffer)) > 0; ) {
            out.write(buffer, 0, read);
            written += read;
            if (progress != null) progress.written(written);
        }
    }

    private static String readAll(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        copy(in, out, null);
        return new String(out.toByteArray(), StandardCharsets.UTF_8);
    }

    private static String size(long bytes) {
        if (bytes >= 1L << 30) return String.format(Locale.ROOT, "%.1f GB", bytes / (double) (1L << 30));
        if (bytes >= 1L << 20) return String.format(Locale.ROOT, "%.0f MB", bytes / (double) (1L << 20));
        return String.format(Locale.ROOT, "%.0f KB", Math.max(1, bytes / 1024.0));
    }

    private static String join(List<String> items, String sep) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < items.size(); i++) {
            if (i > 0) sb.append(sep);
            sb.append(items.get(i));
        }
        return sb.toString();
    }
}
