package studio.deimos.crimsonshift;

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.text.InputFilter;
import android.text.InputType;
import android.util.Log;
import android.util.TypedValue;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.RadioButton;
import android.widget.RadioGroup;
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
 * Console-style Android launcher and installer for Crimson Shift (Forza Motorsport 4 TU4).
 *
 * Supports D-pad and left-stick navigation (A = select, B = back/exit), verifies Disc 1,
 * Disc 2 content packs, Title Update v4, and DLC packages, and imports game files either
 * over Wi-Fi from the PC launcher or from a USB folder via Android's document tree picker.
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
    private static final int BACKGROUND = Color.rgb(16, 10, 13);
    private static final int CARD_BG = Color.rgb(30, 18, 24);
    private static final int ACCENT = Color.rgb(228, 66, 92);
    private static final int MUTED = Color.rgb(184, 162, 170);
    private static final int OK_COLOR = Color.rgb(110, 220, 150);

    static final String GAME_FILE = "game/disc/default.xex";
    static final String UPDATE_DIR = "game/update/disc001";
    static final String CONTENT_DIR = "game/content/0000000000000000/4D530910/00000002";
    static final String USER_CONTENT_DIR = "user/content/0000000000000000/4D530910/00000002";
    static final String INCOMPLETE = "game/.copy-incomplete";
    static final String SETUP_ACTION = "studio.deimos.crimsonshift.SETUP";
    private static final String SETTINGS_FILE = "user/config/crimson_shift.toml";
    private static final String SAVE_INCOMPLETE = "user/backups/.pc-save-incomplete";
    private static final String SHARED_PROFILE = "0000000000000000";
    private static final String[] VERTEX_STORES_FALLBACK = {
            "--vulkan_require_vertex_pipeline_stores_and_atomics=false"};

    private File base;
    private final List<File> volumes = new ArrayList<>();
    private TextView intro;
    private TextView contentStatusText;
    private TextView storageTitle;
    private RadioGroup storageGroup;
    private TextView discoveryText;
    private EditText addressField;
    private EditText codeField;
    private Button connectButton;
    private LinearLayout groupsBox;
    private TextView spaceText;
    private Button copyButton;
    private ProgressBar progress;
    private TextView progressText;
    private Button folderButton;
    private Button playButton;
    private Button exitButton;
    private CheckBox vertexStoresCheck;
    private final Map<String, CheckBox> groupChecks = new LinkedHashMap<>();
    private JSONObject manifest;
    private String server;
    private volatile boolean busy;
    private volatile boolean discovering;
    private long lastStickNavMs;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        base = chooseBase();
        Intent intent = getIntent();
        boolean asked = intent != null && (SETUP_ACTION.equals(intent.getAction())
                || intent.getBooleanExtra("setup", false));
        if (gameReady() && !asked) {
            startGame(false);
            return;
        }
        buildLayout();
        applyImmersiveUi();
        refresh();
        startDiscovery();
    }

    @Override
    protected void onDestroy() {
        discovering = false;
        super.onDestroy();
    }

    @SuppressWarnings("deprecation")
    private void applyImmersiveUi() {
        if (getWindow() == null) return;
        getWindow().setStatusBarColor(BACKGROUND);
        getWindow().setNavigationBarColor(BACKGROUND);
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController controller = getWindow().getInsetsController();
            if (controller != null) {
                controller.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
            }
        }
    }

    // Console-style gamepad D-pad + A/B navigation across launcher controls.
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getAction() == KeyEvent.ACTION_DOWN) {
            int code = event.getKeyCode();
            if (code == KeyEvent.KEYCODE_BUTTON_B || code == KeyEvent.KEYCODE_ESCAPE) {
                if (!busy) {
                    finishAffinity();
                    return true;
                }
            } else if (code == KeyEvent.KEYCODE_BUTTON_A) {
                View focused = getCurrentFocus();
                if (focused != null && focused.isEnabled()) {
                    focused.performClick();
                    return true;
                }
            }
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if ((event.getSource() & InputDevice.SOURCE_CLASS_JOYSTICK) != 0
                && event.getActionMasked() == MotionEvent.ACTION_MOVE) {
            float y = event.getAxisValue(MotionEvent.AXIS_Y);
            float hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            float axis = Math.abs(hatY) > 0.5f ? hatY : y;
            long now = System.currentTimeMillis();
            if (Math.abs(axis) > 0.55f && now - lastStickNavMs > 180) {
                lastStickNavMs = now;
                int dir = axis > 0 ? View.FOCUS_DOWN : View.FOCUS_UP;
                View current = getCurrentFocus();
                View next = current != null ? current.focusSearch(dir) : playButton;
                if (next != null) next.requestFocus();
                return true;
            }
        }
        return super.dispatchGenericMotionEvent(event);
    }

    private File chooseBase() {
        volumes.clear();
        File[] folders = getExternalFilesDirs(null);
        if (folders != null) {
            for (File folder : folders) {
                if (folder != null) volumes.add(folder);
            }
        }
        for (File folder : volumes) {
            if (new File(folder, GAME_FILE).isFile()) return folder;
        }
        for (File folder : volumes) {
            if (new File(folder, INCOMPLETE).exists()) return folder;
        }
        return volumes.isEmpty() ? getFilesDir() : volumes.get(0);
    }

    private boolean gameStarted() {
        return new File(base, GAME_FILE).isFile() || new File(base, INCOMPLETE).exists();
    }

    private boolean gameReady() {
        return new File(base, GAME_FILE).isFile() && !new File(base, INCOMPLETE).exists();
    }

    private int countContentPacks() {
        int count = 0;
        for (String rel : new String[] {CONTENT_DIR, USER_CONTENT_DIR}) {
            File dir = new File(base, rel);
            File[] files = dir.listFiles();
            if (files != null) {
                for (File f : files) {
                    if (f.isFile()) count++;
                }
            }
        }
        return count;
    }

    private boolean hasTitleUpdate() {
        File tu = new File(base, UPDATE_DIR);
        File[] files = tu.listFiles();
        return files != null && files.length > 0;
    }

    private void startGame(boolean returnToLauncher) {
        Intent game = new Intent(this, CrimsonShiftActivity.class);
        Intent intent = getIntent();
        if (intent != null && intent.getExtras() != null) {
            game.putExtras(intent.getExtras());
            game.removeExtra("setup");
        }
        game.putExtra("return_to_launcher", returnToLauncher);
        startActivity(game);
        finish();
    }

    // ---- Layout ---------------------------------------------------------

    private int dp(float value) {
        return Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, value,
                getResources().getDisplayMetrics()));
    }

    private TextView text(LinearLayout parent, String value, float size, int color, boolean bold) {
        TextView view = new TextView(this);
        view.setText(value);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, size);
        view.setTextColor(color);
        view.setLineSpacing(0, 1.15f);
        if (bold) view.setTypeface(Typeface.DEFAULT_BOLD);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(8);
        parent.addView(view, params);
        return view;
    }

    private void styleConsoleButton(final Button btn, final boolean primary) {
        btn.setFocusable(true);
        btn.setFocusableInTouchMode(false);
        btn.setTextColor(Color.WHITE);
        btn.setPadding(dp(20), dp(10), dp(20), dp(10));
        final Runnable applyBg = new Runnable() {
            @Override
            public void run() {
                GradientDrawable bg = new GradientDrawable();
                bg.setCornerRadius(dp(6));
                if (!btn.isEnabled()) {
                    bg.setColor(Color.rgb(45, 34, 38));
                    bg.setStroke(dp(1), Color.rgb(80, 62, 68));
                } else if (btn.hasFocus()) {
                    bg.setColor(ACCENT);
                    bg.setStroke(dp(3), Color.WHITE);
                } else {
                    bg.setColor(primary ? Color.rgb(155, 34, 54) : CARD_BG);
                    bg.setStroke(dp(1), ACCENT);
                }
                btn.setBackground(bg);
            }
        };
        applyBg.run();
        btn.setOnFocusChangeListener(new View.OnFocusChangeListener() {
            @Override
            public void onFocusChange(View v, boolean hasFocus) {
                applyBg.run();
            }
        });
    }

    private Button button(LinearLayout parent, String label, boolean primary) {
        Button button = new Button(this);
        button.setText(label);
        button.setAllCaps(false);
        button.setOnClickListener(this);
        styleConsoleButton(button, primary);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(10);
        parent.addView(button, params);
        return button;
    }

    private EditText field(LinearLayout parent, String hint, int type) {
        EditText field = new EditText(this);
        field.setHint(hint);
        field.setInputType(type);
        field.setSingleLine(true);
        field.setTextColor(Color.WHITE);
        field.setHintTextColor(MUTED);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                dp(340), LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(4);
        parent.addView(field, params);
        return field;
    }

    private void buildLayout() {
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(BACKGROUND);
        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setPadding(dp(28), dp(24), dp(28), dp(32));
        scroll.addView(column);

        text(column, "Crimson Shift — Forza Motorsport 4", 26, Color.WHITE, true);
        text(column, "Handheld Profile: 1080p SGSR2 75% · Stage 4 Native ForzaTech · Medium 1x MSAA · 60 fps · Turnip Gen8 v37",
                13, ACCENT, false);
        intro = text(column, "", 15, MUTED, false);
        contentStatusText = text(column, "", 14, OK_COLOR, false);

        LinearLayout actionRow = new LinearLayout(this);
        actionRow.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams rowParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        rowParams.topMargin = dp(12);
        column.addView(actionRow, rowParams);

        playButton = button(actionRow, "Play Forza Motorsport 4", true);
        playButton.setTextSize(TypedValue.COMPLEX_UNIT_SP, 17);
        exitButton = button(actionRow, "Exit Launcher", false);
        ((LinearLayout.LayoutParams) exitButton.getLayoutParams()).leftMargin = dp(14);

        if (!new File("/sys/class/kgsl/kgsl-3d0").exists() && !hasArguments(VERTEX_STORES_FALLBACK)) {
            text(column, "Non-Snapdragon GPU detected. If the title exits on startup, enable "
                    + "\"Allow GPUs without vertex shader stores\" below.", 13, ACCENT, false)
                    .setPadding(0, dp(10), 0, 0);
        }

        storageTitle = text(column, "Storage", 18, ACCENT, true);
        storageTitle.setPadding(0, dp(14), 0, 0);
        storageGroup = new RadioGroup(this);
        for (int i = 0; i < volumes.size(); i++) {
            RadioButton choice = new RadioButton(this);
            choice.setId(View.generateViewId());
            choice.setTag(i);
            choice.setTextColor(Color.WHITE);
            choice.setText(volumeName(volumes.get(i), i) + " (" + size(volumes.get(i).getUsableSpace()) + " free)");
            storageGroup.addView(choice);
            if (volumes.get(i).equals(base)) choice.setChecked(true);
        }
        storageGroup.setOnCheckedChangeListener(new RadioGroup.OnCheckedChangeListener() {
            @Override
            public void onCheckedChanged(RadioGroup group, int id) {
                View choice = group.findViewById(id);
                if (choice == null || busy || gameStarted()) return;
                base = volumes.get((Integer) choice.getTag());
                if (manifest != null) updateSpace();
            }
        });
        column.addView(storageGroup);

        text(column, "Install Disc 1 + Disc 2 + TU v4 + DLC from PC (Wi-Fi)", 18, ACCENT, true)
                .setPadding(0, dp(16), 0, 0);
        discoveryText = text(column, "Looking for PC on local network…", 14, Color.WHITE, false);
        addressField = field(column, "PC address, e.g. 192.168.1.20",
                InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        codeField = field(column, "Six-digit pairing code", InputType.TYPE_CLASS_NUMBER);
        codeField.setFilters(new InputFilter[] {new InputFilter.LengthFilter(6)});
        connectButton = button(column, "Connect to PC", false);
        groupsBox = new LinearLayout(this);
        groupsBox.setOrientation(LinearLayout.VERTICAL);
        column.addView(groupsBox);
        spaceText = text(column, "", 13, MUTED, false);
        spaceText.setVisibility(View.GONE);
        copyButton = button(column, "Copy Selected Packages", true);
        copyButton.setVisibility(View.GONE);
        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(1000);
        progress.setVisibility(View.GONE);
        LinearLayout.LayoutParams barParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        barParams.topMargin = dp(10);
        column.addView(progress, barParams);
        progressText = text(column, "", 13, Color.WHITE, false);

        text(column, "Install from USB / Local Folder", 18, ACCENT, true).setPadding(0, dp(16), 0, 0);
        text(column, "Select your copied .local\\game folder (holding disc, update, and content for Disc 2 + DLC) "
                + "or a standalone disc folder.", 14, MUTED, false);
        folderButton = button(column, "Choose Game Folder…", false);

        text(column, "Compatibility", 18, ACCENT, true).setPadding(0, dp(16), 0, 0);
        vertexStoresCheck = new CheckBox(this);
        vertexStoresCheck.setTextColor(Color.WHITE);
        vertexStoresCheck.setText("Allow GPUs without vertex shader stores (non-Snapdragon)");
        vertexStoresCheck.setChecked(hasArguments(VERTEX_STORES_FALLBACK));
        vertexStoresCheck.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override
            public void onCheckedChanged(CompoundButton view, boolean checked) {
                try {
                    setArguments(VERTEX_STORES_FALLBACK, checked);
                } catch (IOException error) {
                    Log.w(TAG, "launch arguments not written", error);
                }
            }
        });
        column.addView(vertexStoresCheck);

        setContentView(scroll);
        playButton.requestFocus();
    }

    private static String volumeName(File folder, int index) {
        boolean removable;
        try {
            removable = Environment.isExternalStorageRemovable(folder);
        } catch (IllegalArgumentException error) {
            removable = index > 0;
        }
        return removable ? "SD card" + (index > 1 ? " " + index : "") : "Internal storage";
    }

    @Override
    public void onClick(View view) {
        if (view == connectButton) connect();
        else if (view == copyButton) startCopy();
        else if (view == folderButton) chooseFolder();
        else if (view == playButton) startGame(true);
        else if (view == exitButton) finishAffinity();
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
        boolean ready = gameReady();
        boolean tuOk = hasTitleUpdate();
        int packs = countContentPacks();
        intro.setText(ready
                ? "Forza Motorsport 4 TU4 is ready. Press Play (A) to launch, or sync Disc 2 / DLC / saves below."
                : "Game files are not installed yet. Transfer .local\\game (Disc 1 + Disc 2 + TU v4 + DLC) via Wi-Fi or USB.");
        contentStatusText.setText(String.format(Locale.ROOT,
                "Disc 1: %s   ·   TU v4: %s   ·   Disc 2 + DLC Packs: %d",
                ready ? "Installed" : "Missing",
                tuOk ? "Installed" : "Missing",
                packs));
        boolean choose = volumes.size() > 1 && !gameStarted();
        storageTitle.setVisibility(choose ? View.VISIBLE : View.GONE);
        storageGroup.setVisibility(choose ? View.VISIBLE : View.GONE);
        for (int i = 0; i < storageGroup.getChildCount(); i++) storageGroup.getChildAt(i).setEnabled(!busy);
        playButton.setEnabled(ready && !busy);
        exitButton.setEnabled(!busy);
        connectButton.setEnabled(!busy);
        folderButton.setEnabled(!busy);
        copyButton.setEnabled(!busy);
        if (ready && !busy) playButton.requestFocus();
    }

    // ---- Wi-Fi Discovery & Transfer -------------------------------------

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
                        // Continue to remaining interfaces.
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
                                discoveryText.setText("Found " + name + " at " + address + ".");
                                if (addressField.getText().length() == 0) addressField.setText(address);
                            }
                        });
                        return;
                    }
                } catch (SocketTimeoutException ignored) {
                    // Retry broadcast until timeout.
                }
            }
            later(discoveryText, "Enter the PC address and six-digit pairing code to transfer over Wi-Fi.");
        } catch (IOException error) {
            Log.w(TAG, "discovery failed", error);
            later(discoveryText, "Enter the PC address to transfer over Wi-Fi.");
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
            // Best-effort broadcast list.
        }
        return result;
    }

    private void connect() {
        String address = addressField.getText().toString().trim()
                .replaceFirst("^https?://", "").replaceAll("/.*$", "");
        final String code = codeField.getText().toString().trim();
        if (address.isEmpty() || code.length() != 6) {
            progressText.setText("Enter the PC's address and six-digit code.");
            return;
        }
        final String host = address.contains(":") ? address : address + ":" + HTTP_PORT;
        busy = true;
        refresh();
        progressText.setText("Connecting to " + host + "…");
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
                    progressText.setText("Connected to " + result.optString("name", host) + ".");
                }
            });
        } catch (IOException | JSONException error) {
            later(progressText, "Could not connect: " + error.getMessage());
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

    private static String readAll(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        copy(in, out, null);
        return new String(out.toByteArray(), StandardCharsets.UTF_8);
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
            check.setTextColor(Color.WHITE);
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

    private long selectedBytes() {
        long total = 0;
        JSONArray groups = manifest.optJSONArray("groups");
        for (int i = 0; groups != null && i < groups.length(); i++) {
            JSONObject group = groups.optJSONObject(i);
            CheckBox check = groupChecks.get(group.optString("id"));
            if (check != null && check.isChecked()) total += group.optLong("bytes");
        }
        return total;
    }

    private void updateSpace() {
        spaceText.setText("Selected: " + size(selectedBytes()) + ". Free: "
                + size(base.getUsableSpace()) + ".");
    }

    private static String size(long bytes) {
        if (bytes >= 1L << 30) return String.format(Locale.ROOT, "%.1f GB", bytes / (double) (1L << 30));
        if (bytes >= 1L << 20) return String.format(Locale.ROOT, "%.0f MB", bytes / (double) (1L << 20));
        return String.format(Locale.ROOT, "%.0f KB", Math.max(1, bytes / 1024.0));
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
                    finishCopy("Install complete. Press Play.", true);
                } catch (IOException | JSONException error) {
                    Log.e(TAG, "copy failed", error);
                    finishCopy("Copy stopped: " + error.getMessage(), false);
                }
            }
        }, "PcCopy").start();
    }

    private void finishCopy(final String message, final boolean success) {
        busy = false;
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                if (success) progress.setProgress(progress.getMax());
                progressText.setText(message);
                refresh();
            }
        });
    }

    private void copyFromPc(String code, List<String> chosen) throws IOException, JSONException {
        List<JSONObject> files = new ArrayList<>();
        long total = 0;
        long needed = 0;
        JSONArray groups = manifest.getJSONArray("groups");
        boolean game = chosen.contains("game");
        for (int i = 0; i < groups.length(); i++) {
            JSONObject group = groups.getJSONObject(i);
            if (!chosen.contains(group.getString("id"))) continue;
            JSONArray list = group.getJSONArray("files");
            for (int j = 0; j < list.length(); j++) {
                JSONObject file = list.getJSONObject(j);
                File target = destination(file.getString("path"));
                long sz = file.getLong("size");
                total += sz;
                if (target.length() != sz) needed += sz;
                files.add(file);
            }
        }
        if (needed > base.getUsableSpace() - (256L << 20)) {
            throw new IOException("not enough free space: " + size(needed) + " needed");
        }
        String stamp = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).format(new Date());
        if (chosen.contains("save")) backUpSave(stamp);
        if (chosen.contains("settings")) backUpSettings(stamp);
        File incomplete = new File(base, INCOMPLETE);
        if (game) {
            incomplete.getParentFile().mkdirs();
            new FileOutputStream(incomplete).close();
        }
        long[] done = {0};
        long started = System.currentTimeMillis();
        for (int i = 0; i < files.size(); i++) {
            JSONObject file = files.get(i);
            long sz = file.getLong("size");
            File target = destination(file.getString("path"));
            if (target.length() != sz) {
                fetch(code, API + "file/" + file.getInt("index"), target, sz, done, total, i + 1,
                        files.size(), started);
            } else {
                done[0] += sz;
            }
        }
        if (game) incomplete.delete();
        if (chosen.contains("save")) new File(base, SAVE_INCOMPLETE).delete();
    }

    private File destination(String path) throws IOException {
        if (!(path.startsWith("game/disc/") || path.startsWith("game/update/")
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
                try {
                    Thread.sleep(2000L * attempt);
                } catch (InterruptedException interrupted) {
                    throw new IOException("interrupted");
                }
            }
            long offset = part.length();
            if (offset > size) {
                part.delete();
                offset = 0;
            }
            try {
                HttpURLConnection connection = open("http://" + server + resource, code, offset);
                int status = connection.getResponseCode();
                if (status != 200 && status != 206) throw new IOException("HTTP " + status);
                boolean append = status == 206;
                if (!append) offset = 0;
                final long startOffset = offset;
                try (InputStream in = connection.getInputStream();
                     OutputStream out = new FileOutputStream(part, append)) {
                    copy(in, out, new Progress() {
                        @Override
                        public void written(long bytes) {
                            done[0] = before + startOffset + bytes;
                            report(done[0], total, number, count, started);
                        }
                    });
                }
                if (part.length() != size) throw new IOException("incomplete download");
                if (target.exists() && !target.delete()) throw new IOException("cannot replace " + target);
                if (!part.renameTo(target)) throw new IOException("cannot write " + target);
                done[0] = before + size;
                return;
            } catch (IOException error) {
                last = error;
            }
        }
        throw last;
    }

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
            }
        });
    }

    private void backUpSave(String stamp) throws IOException {
        File marker = new File(base, SAVE_INCOMPLETE);
        if (marker.exists()) return;
        File user = new File(base, "user");
        File[] entries = user.listFiles();
        marker.getParentFile().mkdirs();
        if (entries == null) {
            new FileOutputStream(marker).close();
            return;
        }
        File backup = new File(base, "user/backups/before-pc-save-" + stamp);
        for (File entry : entries) {
            String name = entry.getName();
            boolean profile = entry.isDirectory() && name.matches("[0-9A-Fa-f]{16}") && !name.equals(SHARED_PROFILE);
            if (!profile && !name.equals("achievements")) continue;
            File target = new File(backup, name);
            target.getParentFile().mkdirs();
            if (!entry.renameTo(target)) throw new IOException("cannot move " + entry + " to backup");
        }
        new FileOutputStream(marker).close();
    }

    private void backUpSettings(String stamp) throws IOException {
        File settings = new File(base, SETTINGS_FILE);
        if (!settings.isFile()) return;
        File backup = new File(base, "user/backups/before-pc-settings-" + stamp + "/" + settings.getName());
        backup.getParentFile().mkdirs();
        try (InputStream in = new FileInputStream(settings); OutputStream out = new FileOutputStream(backup)) {
            copy(in, out, null);
        }
        if (!settings.delete()) throw new IOException("cannot replace " + settings);
    }

    private boolean hasArguments(String[] flags) {
        File file = new File(base, CrimsonShiftActivity.ARGUMENTS_FILE);
        if (!file.isFile()) return false;
        try (InputStream in = new FileInputStream(file)) {
            List<String> lines = new ArrayList<>();
            for (String line : readAll(in).split("\n")) lines.add(line.trim());
            for (String flag : flags) {
                if (!lines.contains(flag)) return false;
            }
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
                    boolean flag = false;
                    for (String known : flags) flag |= trimmed.equals(known);
                    if (!flag) lines.add(trimmed);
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

    // ---- USB / Local Folder Import (Disc 1 + Disc 2 + TU v4 + DLC) ------

    private void chooseFolder() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        try {
            startActivityForResult(intent, REQUEST_FOLDER);
        } catch (Exception error) {
            progressText.setText("This device has no folder picker.");
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQUEST_FOLDER || resultCode != RESULT_OK || data == null || data.getData() == null) {
            return;
        }
        final Uri tree = data.getData();
        busy = true;
        refresh();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        progress.setVisibility(View.VISIBLE);
        new Thread(new Runnable() {
            @Override
            public void run() {
                try {
                    importFolder(tree);
                    finishCopy("Import complete. Press Play.", true);
                } catch (IOException error) {
                    Log.e(TAG, "folder import failed", error);
                    finishCopy("Import stopped: " + error.getMessage(), false);
                }
            }
        }, "FolderImport").start();
    }

    private static final class Entry {
        final Uri uri;
        final String path;
        final long size;

        Entry(Uri uri, String path, long size) {
            this.uri = uri;
            this.path = path;
            this.size = size;
        }
    }

    private void importFolder(Uri tree) throws IOException {
        String root = DocumentsContract.getTreeDocumentId(tree);
        List<Entry> found = new ArrayList<>();
        list(tree, root, "", found);
        boolean whole = false;
        boolean discOnly = false;
        for (Entry entry : found) {
            whole |= entry.path.equals("disc/default.xex");
            discOnly |= entry.path.equals("default.xex");
        }
        if (!whole && !discOnly) {
            throw new IOException("folder holds neither disc\\default.xex nor default.xex");
        }
        List<Entry> files = new ArrayList<>();
        List<String> targets = new ArrayList<>();
        long total = 0;
        for (Entry entry : found) {
            String target;
            if (discOnly) {
                target = "game/disc/" + entry.path;
            } else if (entry.path.startsWith("disc/") || entry.path.startsWith("update/")
                    || entry.path.startsWith("content/")) {
                target = "game/" + entry.path;
            } else {
                continue;
            }
            files.add(entry);
            targets.add(target);
            total += entry.size;
        }
        if (total > base.getUsableSpace() - (256L << 20)) {
            throw new IOException("not enough free space: " + size(total) + " needed");
        }
        File incomplete = new File(base, INCOMPLETE);
        incomplete.getParentFile().mkdirs();
        new FileOutputStream(incomplete).close();
        long done = 0;
        final long started = System.currentTimeMillis();
        final int count = files.size();
        for (int i = 0; i < files.size(); i++) {
            Entry entry = files.get(i);
            File target = destination(targets.get(i));
            if (target.length() != entry.size) {
                File part = new File(target.getPath() + ".part");
                target.getParentFile().mkdirs();
                final long before = done;
                final int number = i + 1;
                final long sum = total;
                try (InputStream in = getContentResolver().openInputStream(entry.uri);
                     OutputStream out = new FileOutputStream(part)) {
                    if (in == null) throw new IOException("cannot read " + entry.path);
                    copy(in, out, new Progress() {
                        @Override
                        public void written(long bytes) {
                            report(before + bytes, sum, number, count, started);
                        }
                    });
                }
                if (part.length() != entry.size) throw new IOException("incomplete copy of " + entry.path);
                if (target.exists() && !target.delete()) throw new IOException("cannot replace " + target);
                if (!part.renameTo(target)) throw new IOException("cannot write " + target);
            }
            done += entry.size;
        }
        incomplete.delete();
    }

    private void list(Uri tree, String document, String prefix, List<Entry> out) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, document);
        try (Cursor cursor = getContentResolver().query(children, new String[] {
                DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_SIZE}, null, null, null)) {
            if (cursor == null) throw new IOException("cannot list folder");
            while (cursor.moveToNext()) {
                String id = cursor.getString(0);
                String name = cursor.getString(1);
                if (name == null || name.isEmpty() || name.equals(".") || name.equals("..")
                        || name.contains("/")) {
                    continue;
                }
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(2))) {
                    list(tree, id, prefix + name + "/", out);
                } else {
                    out.add(new Entry(DocumentsContract.buildDocumentUriUsingTree(tree, id), prefix + name,
                            cursor.getLong(3)));
                }
            }
        }
    }
}
