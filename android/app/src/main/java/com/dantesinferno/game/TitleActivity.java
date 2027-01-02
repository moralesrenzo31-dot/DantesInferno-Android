package com.dantesinferno.game;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.ParcelFileDescriptor;
import android.os.StatFs;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.widget.Toast;

import androidx.appcompat.app.AlertDialog;
import androidx.appcompat.app.AppCompatActivity;
import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.text.DateFormat;
import java.util.Date;
import java.util.List;
import java.util.Locale;

public class TitleActivity extends AppCompatActivity {

    private static final String TAG = "TitleActivity";
    private static final String REPO_URL = "https://github.com/moralesrenzo31-dot/DantesInferno-Android";
    private static final String ISSUES_URL = "https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues";

    private static final int REQUEST_CODE_STORAGE = 1001;
    private static final int REQUEST_CODE_ISO = 1002;
    private static final int REQUEST_CODE_FOLDER = 1003;
    private static final int REQUEST_CODE_EXPORT_SAVES = 1004;
    private static final int REQUEST_CODE_IMPORT_SAVES = 1005;
    private static final int REQUEST_CODE_UPDATE_PATCH = 1006;
    private static final int REQUEST_CODE_EXPORT_DIAG = 1007;

    private enum Screen { HOME, GAME_DATA, SAVES, MY_DEVICE, UPDATES }

    private Screen currentScreen = Screen.HOME;
    private String mAppliedLanguage = LocaleHelper.LANG_AUTO;
    private String mAppVersionName = "1.0.31";
    private int mAppBuild;
    private static final String MAINTAINER = "@moralesrenzo31-dot";
    private AppUpdater.CheckResult mLatestUpdateResult;

    // Top bar & dock
    private View contentContainer;
    private TextView tvVersionBadge;
    private TextView tvSectionBreadcrumb;
    private View layoutConsoleDock;
    private TextView btnDockLanguage;
    private View viewDockUpdateDot;

    // Panels
    private View panelHome;
    private View panelGameData;
    private View panelSaves;
    private View panelMyDevice;
    private View panelUpdates;

    // Home panel views
    private View rowHomePlay;
    private View rowHomeGameData;
    private View rowHomeMyDevice;
    private View rowHomeOptions;
    private View rowHomeUpdates;
    private TextView tvHomePlayTitle;
    private TextView tvHomePlaySub;
    private TextView tvHomeDeviceTier;
    private TextView tvHomeUpdateBadge;
    private TextView pillHomeUpdateAlert;
    private View boxReadyStatus;
    private ImageView ivStatusIcon;
    private TextView tvGameStatus;
    private TextView tvPipelineSummary;
    private TextView tvHomeDeviceLine;
    private TextView tvHomeDriverVerdict;
    private TextView pillHomeApplyRec;

    // Game Data panel views
    private View rowGdDisableTu2;
    private TextView tvGdSavesCount;
    private TextView tvGdEditionStatus;
    private TextView tvGdGamePath;
    private ProgressBar pbGdStorage;
    private TextView tvGdStorageUsed;
    private TextView tvGdStorageFree;
    private TextView tvGdCacheDlc;

    // Saves panel views
    private LinearLayout containerSaveSlots;
    private TextView tvSavesEmpty;

    // My Device panel views
    private TextView tvDeviceTierBadge;
    private TextView tvDeviceSpecs;
    private TextView tvDeviceFpsEstimate;
    private TextView tvDeviceSystemRec;
    private TextView tvDeviceTurnipAdvice;

    // Updates panel views
    private TextView tvUpdatesInstalled;
    private TextView tvUpdatesStatus;
    private View btnUpdatesDownload;
    private TextView tvSupportLogPath;

    // Footer & overlays
    private TextView tvConsoleFooterHint;
    private TextView btnFooterBack;
    private FrameLayout layoutLoading;
    private TextView tvLoadingText;
    private View fadeOverlay;

    private int mStorageScanToken = 0;

    @Override
    protected void attachBaseContext(Context newBase) {
        super.attachBaseContext(LocaleHelper.wrap(newBase));
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
            getWindow().setAttributes(lp);
        } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }

        super.onCreate(savedInstanceState);
        mAppliedLanguage = LocaleHelper.getSelectedLanguage(this);

        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        WindowManager.LayoutParams menuParams = getWindow().getAttributes();
        menuParams.preferredRefreshRate = 60f;
        getWindow().setAttributes(menuParams);

        setContentView(R.layout.activity_title);
        GameExitReport.recover(this);

        try {
            android.content.pm.PackageInfo pInfo = getPackageManager().getPackageInfo(getPackageName(), 0);
            if (pInfo != null && pInfo.versionName != null && !pInfo.versionName.isEmpty()) {
                mAppVersionName = pInfo.versionName;
                mAppBuild = pInfo.versionCode;
            }
        } catch (Exception ignored) {}

        hideSystemUi();
        checkStoragePermissions();
        initViews();

        // Run migrations FIRST and apply device recommendation ONLY on a brand-new installation
        // (never overwrites existing user settings or lets V6/V8 overwrite fresh-install 540p/30).
        if (DeviceAdvisor.initializeForInstall(this)) {
            DeviceAdvisor.Recommendation rec = DeviceAdvisor.inspect(this);
            Toast.makeText(this,
                    getString(R.string.console_device_autoconfigured_toast, rec.deviceTitle),
                    Toast.LENGTH_LONG).show();
        }
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        updateUiState();
    }

    @Override
    public void onBackPressed() {
        if (currentScreen == Screen.SAVES) {
            showScreen(Screen.GAME_DATA);
            return;
        }
        if (currentScreen != Screen.HOME) {
            showScreen(Screen.HOME);
            return;
        }
        if (MainActivity.isSessionActive()) {
            onStartGameClicked();
            return;
        }
        super.onBackPressed();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (!mAppliedLanguage.equals(LocaleHelper.getSelectedLanguage(this))) {
            recreate();
            return;
        }
        hideSystemUi();

        GameConfigManager.ensureDriverPreferencesMigrated(this);
        checkBootErrorRecovery();
        updateUiState();
        triggerSilentUpdateCheck();

        if (fadeOverlay != null && fadeOverlay.getVisibility() == View.VISIBLE) {
            fadeOverlay.animate().cancel();
            fadeOverlay.setAlpha(0f);
            fadeOverlay.setVisibility(View.GONE);
        }
        if (rowHomePlay != null) rowHomePlay.setEnabled(true);
        if (rowHomeOptions != null) rowHomeOptions.setEnabled(true);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemUi();
    }

    private void checkBootErrorRecovery() {
        SharedPreferences errPrefs = getSharedPreferences(GameConfigManager.PREF_NAME, MODE_PRIVATE);
        String lastBootErr = errPrefs.getString(GameConfigManager.PREF_LAST_BOOT_ERROR, null);
        if (lastBootErr != null && !lastBootErr.isEmpty()) {
            errPrefs.edit().remove(GameConfigManager.PREF_LAST_BOOT_ERROR).apply();
        }
        File storageDir = GameConfigManager.getStorageDir(this);
        if (storageDir != null) {
            File diskBootErr = new File(new File(storageDir, "logs"), "boot_error.txt");
            if (diskBootErr.isFile()) {
                try (java.io.FileInputStream fis = new java.io.FileInputStream(diskBootErr)) {
                    byte[] raw = new byte[(int) Math.min(diskBootErr.length(), 4096L)];
                    int n = fis.read(raw);
                    if (n > 0 && (lastBootErr == null || lastBootErr.isEmpty())) {
                        lastBootErr = new String(raw, 0, n, java.nio.charset.StandardCharsets.UTF_8).trim();
                    }
                } catch (Throwable ignored) {}
                //noinspection ResultOfMethodCallIgnored
                diskBootErr.delete();
            }
        }
        boolean hasExplicitBootError = (lastBootErr != null && !lastBootErr.isEmpty());
        if (hasExplicitBootError) {
            GameConfigManager.markTurnipLaunchInProgress(this, false);
            File gameDir = GameConfigManager.getGameDir(this);
            boolean hasPatchFile = XexInspector.findDefaultXexpInDir(gameDir) != null;
            AlertDialog.Builder dlg = new AlertDialog.Builder(this)
                    .setTitle(R.string.boot_recovery_title)
                    .setMessage(lastBootErr)
                    .setPositiveButton(R.string.ok_btn, null);
            if (hasPatchFile) {
                dlg.setNeutralButton(R.string.console_gd_disable_tu2, (d, w) -> disableTu2PatchWithConfirmation());
            }
            dlg.show();
        } else if (!MainActivity.isSessionActive() && GameConfigManager.checkAndRecoverTurnipCrash(this)) {
            new AlertDialog.Builder(this)
                    .setTitle(R.string.boot_recovery_title)
                    .setMessage(R.string.boot_recovery_message)
                    .setPositiveButton(R.string.ok_btn, null)
                    .show();
        }
    }

    private void hideSystemUi() {
        Window window = getWindow();
        if (window == null) return;
        try {
            View decorView = window.getDecorView();
            if (decorView != null) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    window.setDecorFitsSystemWindows(false);
                    WindowInsetsController controller = decorView.getWindowInsetsController();
                    if (controller != null) {
                        controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                        controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                    }
                } else {
                    @SuppressWarnings("deprecation")
                    int flags = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                            | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_FULLSCREEN;
                    decorView.setSystemUiVisibility(flags);
                }
            }
        } catch (Throwable ignored) {}
    }

    private void initViews() {
        contentContainer = findViewById(R.id.content_container);
        tvVersionBadge = findViewById(R.id.tv_version_badge);
        tvSectionBreadcrumb = findViewById(R.id.tv_section_breadcrumb);
        layoutConsoleDock = findViewById(R.id.layout_console_dock);
        btnDockLanguage = findViewById(R.id.btn_dock_language);
        viewDockUpdateDot = findViewById(R.id.view_dock_update_dot);

        panelHome = findViewById(R.id.panel_home);
        panelGameData = findViewById(R.id.panel_game_data);
        panelSaves = findViewById(R.id.panel_saves);
        panelMyDevice = findViewById(R.id.panel_my_device);
        panelUpdates = findViewById(R.id.panel_updates);

        rowHomePlay = findViewById(R.id.row_home_play);
        rowHomeGameData = findViewById(R.id.row_home_game_data);
        rowHomeMyDevice = findViewById(R.id.row_home_my_device);
        rowHomeOptions = findViewById(R.id.row_home_options);
        rowHomeUpdates = findViewById(R.id.row_home_updates);
        tvHomePlayTitle = findViewById(R.id.tv_home_play_title);
        tvHomePlaySub = findViewById(R.id.tv_home_play_sub);
        tvHomeDeviceTier = findViewById(R.id.tv_home_device_tier);
        tvHomeUpdateBadge = findViewById(R.id.tv_home_update_badge);
        pillHomeUpdateAlert = findViewById(R.id.pill_home_update_alert);
        boxReadyStatus = findViewById(R.id.box_ready_status);
        ivStatusIcon = findViewById(R.id.iv_status_icon);
        tvGameStatus = findViewById(R.id.tv_game_status);
        tvPipelineSummary = findViewById(R.id.tv_pipeline_summary);
        tvHomeDeviceLine = findViewById(R.id.tv_home_device_line);
        tvHomeDriverVerdict = findViewById(R.id.tv_home_driver_verdict);
        pillHomeApplyRec = findViewById(R.id.pill_home_apply_rec);

        rowGdDisableTu2 = findViewById(R.id.row_gd_disable_tu2);
        tvGdSavesCount = findViewById(R.id.tv_gd_saves_count);
        tvGdEditionStatus = findViewById(R.id.tv_gd_edition_status);
        tvGdGamePath = findViewById(R.id.tv_gd_game_path);
        pbGdStorage = findViewById(R.id.pb_gd_storage);
        tvGdStorageUsed = findViewById(R.id.tv_gd_storage_used);
        tvGdStorageFree = findViewById(R.id.tv_gd_storage_free);
        tvGdCacheDlc = findViewById(R.id.tv_gd_cache_dlc);

        containerSaveSlots = findViewById(R.id.container_save_slots);
        tvSavesEmpty = findViewById(R.id.tv_saves_empty);

        tvDeviceTierBadge = findViewById(R.id.tv_device_tier_badge);
        tvDeviceSpecs = findViewById(R.id.tv_device_specs);
        tvDeviceFpsEstimate = findViewById(R.id.tv_device_fps_estimate);
        tvDeviceSystemRec = findViewById(R.id.tv_device_system_rec);
        tvDeviceTurnipAdvice = findViewById(R.id.tv_device_turnip_advice);

        tvUpdatesInstalled = findViewById(R.id.tv_updates_installed);
        tvUpdatesStatus = findViewById(R.id.tv_updates_status);
        btnUpdatesDownload = findViewById(R.id.btn_updates_download);
        tvSupportLogPath = findViewById(R.id.tv_support_log_path);

        tvConsoleFooterHint = findViewById(R.id.tv_console_footer_hint);
        btnFooterBack = findViewById(R.id.btn_footer_back);
        layoutLoading = findViewById(R.id.layout_loading);
        tvLoadingText = findViewById(R.id.tv_loading_text);
        fadeOverlay = findViewById(R.id.fade_overlay);

        if (contentContainer != null) {
            ViewCompat.setOnApplyWindowInsetsListener(contentContainer, (v, windowInsets) -> {
                Insets insets = windowInsets.getInsets(
                        WindowInsetsCompat.Type.displayCutout() | WindowInsetsCompat.Type.systemBars()
                );
                int baseH = (int) (26 * getResources().getDisplayMetrics().density);
                int baseV = (int) (14 * getResources().getDisplayMetrics().density);
                v.setPadding(
                        Math.max(baseH, insets.left),
                        Math.max(baseV, insets.top),
                        Math.max(baseH, insets.right),
                        Math.max(baseV, insets.bottom)
                );
                return WindowInsetsCompat.CONSUMED;
            });
        }

        if (tvVersionBadge != null) {
            tvVersionBadge.setText("v" + installedVersion());
        }
        if (btnDockLanguage != null) {
            btnDockLanguage.setText("🌐 " + LocaleHelper.getShortBadgeLabel(this));
            btnDockLanguage.setOnClickListener(v -> showLauncherLanguageDialog());
        }
        findViewById(R.id.btn_dock_github).setOnClickListener(v -> openUrl(REPO_URL));
        findViewById(R.id.btn_dock_issues).setOnClickListener(v -> openUrl(ISSUES_URL));
        findViewById(R.id.btn_dock_updates).setOnClickListener(v -> showScreen(Screen.UPDATES));
        findViewById(R.id.btn_dock_exit).setOnClickListener(v -> confirmExitLauncher());

        // Home menu rows
        rowHomePlay.setOnClickListener(v -> {
            highlightHomeRow(rowHomePlay, R.string.console_hint_play);
            onStartGameClicked();
        });
        rowHomeGameData.setOnClickListener(v -> {
            highlightHomeRow(rowHomeGameData, R.string.console_hint_game_data);
            showScreen(Screen.GAME_DATA);
        });
        rowHomeMyDevice.setOnClickListener(v -> {
            highlightHomeRow(rowHomeMyDevice, R.string.console_hint_my_device);
            showScreen(Screen.MY_DEVICE);
        });
        rowHomeOptions.setOnClickListener(v -> {
            highlightHomeRow(rowHomeOptions, R.string.console_hint_options);
            openSettings(R.id.tab_display);
        });
        rowHomeUpdates.setOnClickListener(v -> {
            highlightHomeRow(rowHomeUpdates, R.string.console_hint_updates);
            showScreen(Screen.UPDATES);
        });

        setupFocusHint(rowHomePlay, R.string.console_hint_play);
        setupFocusHint(rowHomeGameData, R.string.console_hint_game_data);
        setupFocusHint(rowHomeMyDevice, R.string.console_hint_my_device);
        setupFocusHint(rowHomeOptions, R.string.console_hint_options);
        setupFocusHint(rowHomeUpdates, R.string.console_hint_updates);

        boxReadyStatus.setOnClickListener(v -> showScreen(Screen.GAME_DATA));
        tvPipelineSummary.setOnClickListener(v -> openSettings(R.id.tab_graphics));
        tvHomeDeviceLine.setOnClickListener(v -> showScreen(Screen.MY_DEVICE));
        tvHomeDriverVerdict.setOnClickListener(v -> openSettings(R.id.tab_drivers));
        pillHomeApplyRec.setOnClickListener(v -> applyRecommendedConfigFromAdvisor());
        pillHomeUpdateAlert.setOnClickListener(v -> {
            if (mLatestUpdateResult != null && mLatestUpdateResult.isNewer && mLatestUpdateResult.updateInfo != null) {
                AppUpdater.promptUpdateDialog(this, mLatestUpdateResult.updateInfo);
            } else {
                showScreen(Screen.UPDATES);
            }
        });

        // Game Data panel rows
        findViewById(R.id.row_gd_change_source).setOnClickListener(v -> showGameSourceChooser());
        findViewById(R.id.row_gd_saves).setOnClickListener(v -> showScreen(Screen.SAVES));
        findViewById(R.id.row_gd_tu2_patch).setOnClickListener(v -> promptTu2PatchImport());
        if (rowGdDisableTu2 != null) {
            rowGdDisableTu2.setOnClickListener(v -> disableTu2PatchWithConfirmation());
        }
        findViewById(R.id.row_gd_dlc).setOnClickListener(v -> openSettings(R.id.tab_storage));
        findViewById(R.id.row_gd_clear_cache).setOnClickListener(v -> {
            GameConfigManager.clearCache(this);
            Toast.makeText(this, R.string.cache_cleared_toast, Toast.LENGTH_SHORT).show();
            refreshGameDataPanelAsync();
        });

        // Saves panel rows
        findViewById(R.id.row_saves_export).setOnClickListener(v -> launchExportSavesPicker());
        findViewById(R.id.row_saves_import).setOnClickListener(v -> launchImportSavesPicker());

        // My Device panel actions
        findViewById(R.id.btn_device_apply_rec).setOnClickListener(v -> applyRecommendedConfigFromAdvisor());
        findViewById(R.id.btn_device_open_drivers).setOnClickListener(v -> openSettings(R.id.tab_drivers));

        // Updates & Support panel actions
        findViewById(R.id.btn_updates_check).setOnClickListener(v -> AppUpdater.checkAndPromptUpdate(this, true));
        btnUpdatesDownload.setOnClickListener(v -> {
            if (mLatestUpdateResult != null && mLatestUpdateResult.updateInfo != null) {
                AppUpdater.promptUpdateDialog(this, mLatestUpdateResult.updateInfo);
            }
        });
        findViewById(R.id.btn_support_github).setOnClickListener(v -> openUrl(REPO_URL));
        findViewById(R.id.btn_share_official).setOnClickListener(v -> shareOfficialRelease());
        TextView byline = findViewById(R.id.tv_android_maintainer);
        byline.setText("Android · " + MAINTAINER);
        findViewById(R.id.btn_support_issues).setOnClickListener(v -> openUrl(ISSUES_URL));
        View btnExportDiag = findViewById(R.id.btn_support_export_diag);
        if (btnExportDiag != null) {
            btnExportDiag.setOnClickListener(v -> launchExportDiagnosticPicker());
        }

        if (btnFooterBack != null) {
            btnFooterBack.setText("← " + getString(R.string.console_btn_back));
            btnFooterBack.setOnClickListener(v -> onBackPressed());
        }

        showScreen(Screen.HOME);
    }

    private void setupFocusHint(View row, int hintRes) {
        row.setOnFocusChangeListener((v, hasFocus) -> {
            if (hasFocus) highlightHomeRow(row, hintRes);
        });
    }

    private void highlightHomeRow(View activeRow, int hintRes) {
        View[] rows = {rowHomePlay, rowHomeGameData, rowHomeMyDevice, rowHomeOptions, rowHomeUpdates};
        for (View r : rows) {
            if (r != null) {
                r.setBackgroundResource(r == activeRow
                        ? R.drawable.bg_console_row_selected
                        : R.drawable.bg_console_row_idle);
            }
        }
        if (tvConsoleFooterHint != null && currentScreen == Screen.HOME) {
            tvConsoleFooterHint.setText(hintRes);
        }
    }

    private void showScreen(Screen screen) {
        currentScreen = screen;
        panelHome.setVisibility(screen == Screen.HOME ? View.VISIBLE : View.GONE);
        panelGameData.setVisibility(screen == Screen.GAME_DATA ? View.VISIBLE : View.GONE);
        panelSaves.setVisibility(screen == Screen.SAVES ? View.VISIBLE : View.GONE);
        panelMyDevice.setVisibility(screen == Screen.MY_DEVICE ? View.VISIBLE : View.GONE);
        panelUpdates.setVisibility(screen == Screen.UPDATES ? View.VISIBLE : View.GONE);

        layoutConsoleDock.setVisibility(screen == Screen.HOME ? View.VISIBLE : View.GONE);
        tvSectionBreadcrumb.setVisibility(screen == Screen.HOME ? View.GONE : View.VISIBLE);
        btnFooterBack.setVisibility(screen == Screen.HOME ? View.GONE : View.VISIBLE);
        findViewById(R.id.tv_android_maintainer).setVisibility(
                screen == Screen.HOME ? View.VISIBLE : View.GONE);

        switch (screen) {
            case HOME:
                highlightHomeRow(rowHomePlay, R.string.console_hint_play);
                updateHomeSummary();
                break;
            case GAME_DATA:
                tvSectionBreadcrumb.setText(R.string.console_menu_game_data);
                tvConsoleFooterHint.setText(R.string.console_hint_game_data);
                refreshGameDataPanelAsync();
                break;
            case SAVES:
                tvConsoleFooterHint.setText(R.string.console_saves_hint);
                refreshSavesPanelAsync();
                break;
            case MY_DEVICE:
                tvSectionBreadcrumb.setText(R.string.console_menu_my_device);
                tvConsoleFooterHint.setText(R.string.console_hint_my_device);
                refreshMyDevicePanel();
                break;
            case UPDATES:
                tvSectionBreadcrumb.setText(R.string.console_menu_updates_support);
                tvConsoleFooterHint.setText(R.string.console_hint_updates);
                refreshUpdatesPanel();
                break;
        }
    }

    private void updateUiState() {
        updateHomeSummary();
        if (currentScreen == Screen.GAME_DATA) refreshGameDataPanelAsync();
        else if (currentScreen == Screen.SAVES) refreshSavesPanelAsync();
        else if (currentScreen == Screen.MY_DEVICE) refreshMyDevicePanel();
        else if (currentScreen == Screen.UPDATES) refreshUpdatesPanel();
    }

    private void updateHomeSummary() {
        boolean sessionActive = MainActivity.isSessionActive();
        boolean gameReady = GameConfigManager.isGameInstalled(this);

        if (sessionActive) {
            tvHomePlayTitle.setText(R.string.console_menu_resume);
            tvGameStatus.setText(R.string.console_paused_badge);
            tvGameStatus.setTextColor(0xFF58A6FF);
            ivStatusIcon.setImageResource(R.drawable.ic_play);
            ivStatusIcon.setColorFilter(0xFF58A6FF);
        } else if (gameReady) {
            tvHomePlayTitle.setText(R.string.console_menu_play);
            tvGameStatus.setText(R.string.console_ready_badge);
            tvGameStatus.setTextColor(0xFFF6E9D3);
            ivStatusIcon.setImageResource(R.drawable.ic_check);
            ivStatusIcon.setColorFilter(0xFF7EE787);
        } else {
            tvHomePlayTitle.setText(R.string.btn_select_iso_start);
            tvGameStatus.setText(R.string.console_setup_badge);
            tvGameStatus.setTextColor(0xFFFFA657);
            ivStatusIcon.setImageResource(R.drawable.ic_folder);
            ivStatusIcon.setColorFilter(0xFFFFA657);
        }

        // Last played subtitle
        long lastPlayed = getSharedPreferences(GameConfigManager.PREF_NAME, MODE_PRIVATE)
                .getLong("last_played_epoch_ms", 0L);
        if (lastPlayed > 0L) {
            tvHomePlaySub.setText(getString(R.string.console_last_played_fmt, formatRelativeTime(lastPlayed)));
        } else {
            tvHomePlaySub.setText(R.string.console_last_played_never);
        }

        // Active pipeline summary: e.g. "1280 × 720 · 60 FPS · NATIVO · VULKAN DEL SISTEMA"
        int edge = GamePerformance.outputShortEdge(GameConfigManager.getResolutionScaleIdx(this));
        String resLabel;
        if (edge == 360) resLabel = "640 × 360";
        else if (edge == 540) resLabel = "960 × 540";
        else if (edge == 1080) resLabel = "1920 × 1080";
        else if (edge == 720) resLabel = "1280 × 720";
        else resLabel = getString(R.string.native_output).toUpperCase(Locale.getDefault());

        int fps = GamePerformance.nominalFpsForMode(GameConfigManager.getFpsLimitIdx(this));
        int activeMode = MainActivity.activeRenderer();
        String engineLib = RendererSession.preferredEngine(this);
        RendererSession.Plan plan = RendererSession.preview(this, engineLib, false);
        String rendererLabel;
        if (activeMode > 0) {
            rendererLabel = RendererSession.label(this, activeMode);
        } else if (plan.requestedMode == RendererPolicy.AUTO) {
            rendererLabel = RendererSession.label(this, RendererPolicy.AUTO)
                    + " (→ " + RendererSession.label(this, plan.plannedRenderer) + ")";
        } else {
            rendererLabel = RendererSession.label(this, plan.plannedRenderer);
        }
        boolean turnip = plan.usingCustomDriver && GameConfigManager.hasCustomDriverInstalled(this);
        String driverLabel = getString(turnip
                ? R.string.gpu_driver_turnip_short
                : R.string.gpu_driver_system_short);
        tvPipelineSummary.setText(
                (resLabel + " · " + fps + " FPS · " + rendererLabel + " · " + driverLabel)
                        .toUpperCase(Locale.getDefault()));

        // Detected hardware summary, tier pill & concise driver verdict
        DeviceAdvisor.Recommendation rec = DeviceAdvisor.inspect(this);
        tvHomeDeviceTier.setText(tierLabelRes(rec.tier));
        tvHomeDeviceTier.setTextColor(tierColor(rec.tier));
        tvHomeDeviceLine.setText(rec.deviceTitle + " · " + rec.gpuLabel);

        boolean matched = DeviceAdvisor.matchesCurrentConfig(this, rec);
        if (tvHomeDriverVerdict != null) {
            int verdictRes;
            int verdictColor = 0xFF7EE787;
            switch (rec.turnipAdvice) {
                case AVOID_BLACK_SCREEN:
                    verdictRes = R.string.home_verdict_avoid_turnip;
                    verdictColor = 0xFFFFA657;
                    break;
                case NOT_SUPPORTED_MALI:
                    verdictRes = R.string.home_verdict_mali_system;
                    break;
                case OPTIONAL_COMPAT:
                    verdictRes = R.string.home_verdict_a6xx_native;
                    verdictColor = 0xFFE59A30;
                    break;
                case OPTIONAL_BOOST:
                default:
                    verdictRes = R.string.home_verdict_no_driver;
                    break;
            }
            String prefix = matched ? "✓ " : "• ";
            tvHomeDriverVerdict.setText(prefix + getString(verdictRes));
            tvHomeDriverVerdict.setTextColor(verdictColor);
        }
        if (pillHomeApplyRec != null) {
            pillHomeApplyRec.setVisibility(matched ? View.GONE : View.VISIBLE);
        }
        updateUpdateIndicators();
    }

    private void refreshGameDataPanelAsync() {
        final int token = ++mStorageScanToken;
        final Context app = getApplicationContext();
        new Thread(() -> {
            File gameDir = GameConfigManager.getGameDir(app);
            boolean installed = GameConfigManager.findMissingGameFile(gameDir) == null;
            XexInspector.Result xex = installed ? XexInspector.inspectDirectory(gameDir) : null;
            long gameBytes = installed ? dirSizeBytes(gameDir) : 0L;
            long cacheBytes = GameConfigManager.getCacheSizeBytes(app);
            File userData = GameConfigManager.getUserDataDir(app);
            int saveCount = SaveBackupManager.listSaves(userData).size();
            int dlcCount = DlcManager.listInstalledDlcs(GameConfigManager.getStorageDir(app), userData).size();

            long freeBytes = 0L, totalBytes = 0L;
            try {
                File statTarget = (gameDir != null && gameDir.exists()) ? gameDir : GameConfigManager.getStorageDir(app);
                if (statTarget != null && statTarget.exists()) {
                    StatFs sf = new StatFs(statTarget.getAbsolutePath());
                    freeBytes = sf.getAvailableBytes();
                    totalBytes = sf.getTotalBytes();
                }
            } catch (Throwable ignored) {}

            final long fGameBytes = gameBytes;
            final long fFreeBytes = freeBytes;
            final long fTotalBytes = totalBytes;
            final double cacheMb = cacheBytes / (1024.0 * 1024.0);
            final String pathStr = gameDir != null ? gameDir.getAbsolutePath() : "";
            final String edition = (xex != null && xex.useTu2Engine()) ? "TU2" : "BASE 1.0";
            final boolean hasRemovablePatch = (gameDir != null && XexInspector.findDefaultXexpInDir(gameDir) != null);

            runOnUiThread(() -> {
                if (token != mStorageScanToken || isFinishing() || isDestroyed()) return;
                if (rowGdDisableTu2 != null) {
                    rowGdDisableTu2.setVisibility(hasRemovablePatch ? View.VISIBLE : View.GONE);
                }
                tvGdSavesCount.setText(String.valueOf(saveCount));
                if (installed) {
                    tvGdEditionStatus.setText("✓ " + getString(R.string.console_gd_edition_ready, edition));
                    tvGdEditionStatus.setTextColor(0xFF7EE787);
                } else {
                    tvGdEditionStatus.setText(R.string.console_gd_edition_missing);
                    tvGdEditionStatus.setTextColor(0xFFFFA657);
                }
                tvGdGamePath.setText(pathStr);
                double usedGb = fGameBytes / (1024.0 * 1024.0 * 1024.0);
                double freeGb = fFreeBytes / (1024.0 * 1024.0 * 1024.0);
                tvGdStorageUsed.setText(getString(R.string.console_gd_storage_used, usedGb));
                tvGdStorageFree.setText(getString(R.string.console_gd_storage_free, freeGb));
                int progress = (fTotalBytes > 0L)
                        ? (int) Math.max(15L, Math.min(1000L, (fGameBytes * 1000L) / fTotalBytes))
                        : 0;
                pbGdStorage.setProgress(installed ? progress : 0);
                tvGdCacheDlc.setText(getString(R.string.console_gd_cache_dlc_summary, cacheMb, dlcCount));
            });
        }, "ConsoleStorageScan").start();
    }

    private void refreshSavesPanelAsync() {
        final Context app = getApplicationContext();
        new Thread(() -> {
            List<SaveBackupManager.SaveSlot> slots =
                    SaveBackupManager.listSaves(GameConfigManager.getUserDataDir(app));
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                tvSectionBreadcrumb.setText(getString(R.string.console_saves_breadcrumb, slots.size()));
                containerSaveSlots.removeAllViews();
                if (slots.isEmpty()) {
                    tvSavesEmpty.setVisibility(View.VISIBLE);
                    return;
                }
                tvSavesEmpty.setVisibility(View.GONE);
                DateFormat df = DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT);
                float density = getResources().getDisplayMetrics().density;
                for (int i = 0; i < slots.size(); i++) {
                    SaveBackupManager.SaveSlot slot = slots.get(i);
                    LinearLayout row = new LinearLayout(this);
                    row.setOrientation(LinearLayout.HORIZONTAL);
                    row.setGravity(Gravity.CENTER_VERTICAL);
                    int padH = (int) (18 * density);
                    int padV = (int) (12 * density);
                    row.setPadding(padH, padV, padH, padV);

                    TextView left = new TextView(this);
                    left.setLayoutParams(new LinearLayout.LayoutParams(
                            0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
                    left.setText(slot.displayName.toUpperCase(Locale.getDefault()));
                    left.setTextColor(0xFFF6E9D3);
                    left.setTextSize(13f);
                    left.setTypeface(null, android.graphics.Typeface.BOLD);

                    TextView right = new TextView(this);
                    String sizeStr = slot.sizeBytes >= 1024 * 1024
                            ? String.format(Locale.US, "%.2f MB", slot.sizeBytes / (1024.0 * 1024.0))
                            : String.format(Locale.US, "%.0f KB", Math.max(1.0, slot.sizeBytes / 1024.0));
                    right.setText(df.format(new Date(slot.lastModifiedMs)) + " · " + sizeStr);
                    right.setTextColor(0xFFB8A896);
                    right.setTextSize(12f);

                    row.addView(left);
                    row.addView(right);
                    containerSaveSlots.addView(row);

                    if (i + 1 < slots.size()) {
                        View div = new View(this);
                        div.setLayoutParams(new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, 1));
                        div.setBackgroundColor(0x22F4E7D1);
                        containerSaveSlots.addView(div);
                    }
                }
            });
        }, "ConsoleSavesScan").start();
    }

    private void refreshMyDevicePanel() {
        DeviceAdvisor.Recommendation rec = DeviceAdvisor.inspect(this);
        tvDeviceTierBadge.setText(tierLabelRes(rec.tier));
        tvDeviceTierBadge.setTextColor(tierColor(rec.tier));

        double ramGb = rec.ramMb / 1024.0;
        String vkStr = getString(rec.hasVulkan11 ? R.string.console_device_yes : R.string.console_device_no);
        tvDeviceSpecs.setText(getString(R.string.console_device_specs_fmt,
                rec.deviceTitle, rec.chipLabel, rec.gpuLabel, ramGb, Build.VERSION.RELEASE, vkStr));

        tvDeviceFpsEstimate.setText(getString(expectationRes(rec)));

        String recRenderer = RendererSession.label(this, rec.rendererMode);
        int edge = GamePerformance.outputShortEdge(rec.resolutionScaleIdx);
        String recRes = edge > 0 ? (edge + "p") : getString(R.string.native_output);
        String recFps = GamePerformance.nominalFpsForMode(rec.fpsModeIdx) + " FPS";
        RendererSession.Plan plan = RendererSession.preview(this, RendererSession.preferredEngine(this), false);
        String reqStr = RendererSession.label(this, plan.requestedMode);
        String effStr = RendererSession.label(this, plan.plannedRenderer);
        tvDeviceSystemRec.setText(getString(R.string.console_device_system_rec_fmt,
                recRenderer, recRes, recFps)
                + "\n" + getString(R.string.console_device_next_launch_fmt, reqStr, effStr));

        switch (rec.turnipAdvice) {
            case AVOID_BLACK_SCREEN:
                tvDeviceTurnipAdvice.setText(R.string.console_device_turnip_avoid);
                tvDeviceTurnipAdvice.setTextColor(0xFFFFA657);
                break;
            case OPTIONAL_COMPAT:
                tvDeviceTurnipAdvice.setText(getString(R.string.driver_verdict_a6xx_detail, rec.optionalDriverHint));
                tvDeviceTurnipAdvice.setTextColor(0xFFE8DAC4);
                break;
            case NOT_SUPPORTED_MALI:
                tvDeviceTurnipAdvice.setText(R.string.console_device_turnip_mali);
                tvDeviceTurnipAdvice.setTextColor(0xFFE8DAC4);
                break;
            case OPTIONAL_BOOST:
            default:
                tvDeviceTurnipAdvice.setText(getString(R.string.driver_verdict_optional_detail, rec.optionalDriverHint));
                tvDeviceTurnipAdvice.setTextColor(0xFFE8DAC4);
                break;
        }
    }

    private void applyRecommendedConfigFromAdvisor() {
        int prevMode = RendererSession.mode(this);
        DeviceAdvisor.Recommendation rec = DeviceAdvisor.applyRecommendedSettings(this);
        Toast.makeText(this,
                getString(R.string.console_device_applied_toast, rec.deviceTitle),
                Toast.LENGTH_LONG).show();
        updateUiState();
        if (MainActivity.isSessionActive() && prevMode != rec.rendererMode) {
            Toast.makeText(this, R.string.restarting_clean_process, Toast.LENGTH_SHORT).show();
            RestartActivity.restart(this);
        }
    }

    private void triggerSilentUpdateCheck() {
        AppUpdater.CheckResult cached = AppUpdater.getCachedResult();
        if (cached != null) {
            mLatestUpdateResult = cached;
            updateUpdateIndicators();
        }
        AppUpdater.checkSilently(this, result -> {
            if (isFinishing() || isDestroyed()) return;
            mLatestUpdateResult = result;
            updateUpdateIndicators();
            if (currentScreen == Screen.UPDATES) {
                refreshUpdatesPanel();
            }
        });
    }

    private void updateUpdateIndicators() {
        boolean hasNewer = mLatestUpdateResult != null
                && mLatestUpdateResult.isNewer
                && mLatestUpdateResult.updateInfo != null;
        if (viewDockUpdateDot != null) {
            viewDockUpdateDot.setVisibility(hasNewer ? View.VISIBLE : View.GONE);
        }
        if (tvHomeUpdateBadge != null) {
            tvHomeUpdateBadge.setVisibility(hasNewer ? View.VISIBLE : View.GONE);
            if (hasNewer) tvHomeUpdateBadge.setText(mLatestUpdateResult.updateInfo.tagName);
        }
        if (pillHomeUpdateAlert != null) {
            pillHomeUpdateAlert.setVisibility(hasNewer ? View.VISIBLE : View.GONE);
            if (hasNewer) {
                pillHomeUpdateAlert.setText("↑ " + getString(
                        R.string.console_update_available_pill, mLatestUpdateResult.updateInfo.tagName));
            }
        }
    }

    private void refreshUpdatesPanel() {
        tvUpdatesInstalled.setText(getString(R.string.console_updates_current_fmt, installedVersion()));
        File storageDir = GameConfigManager.getStorageDir(this);
        String logPath = storageDir != null
                ? new File(new File(storageDir, "logs"), "last_boot.log").getAbsolutePath()
                : "Android/data/com.dantesinferno.game/files/logs/last_boot.log";
        tvSupportLogPath.setText(getString(R.string.console_support_log_fmt, logPath));

        if (mLatestUpdateResult != null && mLatestUpdateResult.updateInfo != null) {
            if (mLatestUpdateResult.isNewer) {
                tvUpdatesStatus.setText(getString(
                        R.string.console_updates_available_fmt, mLatestUpdateResult.updateInfo.tagName));
                tvUpdatesStatus.setTextColor(0xFFE59A30);
                btnUpdatesDownload.setVisibility(View.VISIBLE);
            } else {
                tvUpdatesStatus.setText(getString(
                        R.string.console_updates_uptodate_fmt, mLatestUpdateResult.updateInfo.tagName));
                tvUpdatesStatus.setTextColor(0xFF7EE787);
                btnUpdatesDownload.setVisibility(View.GONE);
            }
        } else {
            tvUpdatesStatus.setText(R.string.console_updates_offline);
            tvUpdatesStatus.setTextColor(0xFFB8A896);
            btnUpdatesDownload.setVisibility(View.GONE);
        }
    }

    private void onStartGameClicked() {
        if (MainActivity.isSessionActive()) {
            Intent intent = new Intent(TitleActivity.this, MainActivity.class);
            intent.addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT);
            startActivity(intent);
            return;
        }
        if (!GameConfigManager.isGameInstalled(this)) {
            showGameSourceChooser();
            return;
        }

        XexInspector.Result inspect = XexInspector.inspectDirectory(GameConfigManager.getGameDir(this));
        // Clean PID relaunch: fixes #18 instant auto-close when exiting to launcher and tapping Play again,
        // as well as Base 1.0 <-> TU2 engine switches.
        if (MainActivity.isDifferentEngineLoaded(inspect.nativeLibraryName())
                || MainActivity.hasLaunchedEngineInProcess()) {
            Toast.makeText(this, R.string.restarting_clean_process, Toast.LENGTH_SHORT).show();
            RestartActivity.restartAndLaunchGame(this, null);
            return;
        }

        launchGame(null);
    }

    private void openSettings(int initialTabId) {
        Intent intent = new Intent(TitleActivity.this, SettingsActivity.class);
        intent.putExtra(SettingsActivity.EXTRA_INITIAL_TAB, initialTabId);
        startActivity(intent);
    }

    private String installedVersion() {
        return mAppBuild > 0 ? mAppVersionName + " · " + mAppBuild : mAppVersionName;
    }

    private void shareOfficialRelease() {
        String link = REPO_URL + "/releases/latest";
        String text = getString(R.string.console_share_release_text, MAINTAINER, link);
        Intent share = new Intent(Intent.ACTION_SEND).setType("text/plain")
                .putExtra(Intent.EXTRA_TEXT, text);
        try {
            startActivity(Intent.createChooser(share, getString(R.string.console_share_release)));
        } catch (android.content.ActivityNotFoundException unavailable) {
            openUrl(link);
        }
    }

    private void openUrl(String url) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (Throwable ignored) {}
    }

    private void confirmExitLauncher() {
        new AlertDialog.Builder(this)
                .setTitle(R.string.console_exit_confirm_title)
                .setMessage(R.string.console_exit_confirm_msg)
                .setPositiveButton(R.string.console_exit_btn, (d, w) -> finishAffinity())
                .setNegativeButton(R.string.cancel_btn, null)
                .show();
    }

    private void showLauncherLanguageDialog() {
        String current = LocaleHelper.getSelectedLanguage(this);
        int checkedIdx = LocaleHelper.indexForLanguage(current);
        String[] options = getResources().getStringArray(R.array.launcher_language_options);
        new AlertDialog.Builder(this)
                .setTitle(R.string.dialog_launcher_language_title)
                .setSingleChoiceItems(options, checkedIdx, (dialog, which) -> {
                    String chosen = LocaleHelper.languageForIndex(which);
                    dialog.dismiss();
                    if (!chosen.equals(current)) {
                        LocaleHelper.setSelectedLanguage(TitleActivity.this, chosen);
                        recreate();
                    }
                })
                .setNegativeButton(R.string.cancel_btn, null)
                .show();
    }

    private void showGameSourceChooser() {
        CharSequence[] options = new CharSequence[] {
                getString(R.string.select_source_folder),
                getString(R.string.select_source_iso)
        };
        new AlertDialog.Builder(this)
                .setTitle(R.string.select_source_title)
                .setItems(options, (dialog, which) -> {
                    if (which == 0) launchFolderPicker();
                    else launchIsoPicker();
                })
                .setNegativeButton(R.string.cancel_btn, null)
                .show();
    }

    private void promptTu2PatchImport() {
        if (MainActivity.isSessionActive()) {
            Toast.makeText(this, R.string.patch_running, Toast.LENGTH_LONG).show();
            return;
        }
        new AlertDialog.Builder(this)
                .setTitle(R.string.patch_select)
                .setMessage(R.string.patch_guide)
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(android.R.string.ok, (d, w) -> {
                    Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                    intent.addCategory(Intent.CATEGORY_OPENABLE);
                    intent.setType("*/*");
                    startActivityForResult(intent, REQUEST_CODE_UPDATE_PATCH);
                })
                .show();
    }

    private void launchExportSavesPicker() {
        List<SaveBackupManager.SaveSlot> slots =
                SaveBackupManager.listSaves(GameConfigManager.getUserDataDir(this));
        if (slots.isEmpty()) {
            Toast.makeText(this, R.string.console_saves_none_to_export, Toast.LENGTH_LONG).show();
            return;
        }
        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("application/zip");
        intent.putExtra(Intent.EXTRA_TITLE, "DantesInferno_Saves.zip");
        startActivityForResult(intent, REQUEST_CODE_EXPORT_SAVES);
    }

    private void launchImportSavesPicker() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        startActivityForResult(intent, REQUEST_CODE_IMPORT_SAVES);
    }

    private void launchExportDiagnosticPicker() {
        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("text/plain");
        intent.putExtra(Intent.EXTRA_TITLE, "DantesInferno_Diagnostic.txt");
        startActivityForResult(intent, REQUEST_CODE_EXPORT_DIAG);
    }

    private void disableTu2PatchWithConfirmation() {
        if (MainActivity.isSessionActive()) {
            Toast.makeText(this, R.string.patch_running, Toast.LENGTH_LONG).show();
            return;
        }
        new AlertDialog.Builder(this)
                .setTitle(R.string.console_gd_disable_tu2)
                .setMessage(R.string.console_gd_disable_tu2_confirm)
                .setNegativeButton(R.string.cancel_btn, null)
                .setPositiveButton(android.R.string.ok, (d, w) -> {
                    boolean disabled = PatchImport.disableInstalledPatch(GameConfigManager.getGameDir(this));
                    Toast.makeText(this,
                            disabled ? R.string.console_gd_disable_tu2_done : R.string.console_gd_disable_tu2_none,
                            Toast.LENGTH_LONG).show();
                    updateUiState();
                    if (disabled && MainActivity.hasLaunchedEngineInProcess()) {
                        RestartActivity.restart(this);
                    }
                })
                .show();
    }

    private void launchFolderPicker() {
        Toast.makeText(this, R.string.select_folder_toast, Toast.LENGTH_LONG).show();
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        startActivityForResult(intent, REQUEST_CODE_FOLDER);
    }

    private void launchIsoPicker() {
        Toast.makeText(this, R.string.select_iso_toast, Toast.LENGTH_LONG).show();
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        startActivityForResult(intent, REQUEST_CODE_ISO);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQUEST_CODE_EXPORT_SAVES) {
            if (resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
                exportSavesToUri(data.getData());
            }
            return;
        }
        if (requestCode == REQUEST_CODE_IMPORT_SAVES) {
            if (resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
                importSavesFromUri(data.getData());
            }
            return;
        }
        if (requestCode == REQUEST_CODE_UPDATE_PATCH) {
            if (resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
                importTu2PatchFromUri(data.getData());
            }
            return;
        }
        if (requestCode == REQUEST_CODE_EXPORT_DIAG) {
            if (resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
                exportDiagnosticToUri(data.getData());
            }
            return;
        }
        if (requestCode == REQUEST_CODE_ISO) {
            if (resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
                handlePickedIsoUri(data.getData());
            } else {
                Toast.makeText(this, R.string.iso_selection_cancelled, Toast.LENGTH_SHORT).show();
            }
        } else if (requestCode == REQUEST_CODE_FOLDER) {
            if (resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
                String resolved = GameConfigManager.resolveTreeUriToPath(data.getData());
                if (resolved != null) {
                    File resolvedDir = new File(resolved);
                    String missingFile = GameConfigManager.findMissingGameFile(resolvedDir);
                    if (missingFile != null) {
                        Toast.makeText(this, getString(R.string.folder_missing_file, missingFile), Toast.LENGTH_LONG).show();
                        return;
                    }
                    XexInspector.Result inspect = XexInspector.inspectDirectory(resolvedDir);
                    if (inspect.mode == XexInspector.EngineMode.INVALID) {
                        Toast.makeText(this, R.string.folder_missing_xex, Toast.LENGTH_LONG).show();
                        return;
                    }
                    GameConfigManager.saveCustomGamePath(this, resolved);
                    updateUiState();
                    String edition = inspect.useTu2Engine() ? "TU2 / PT-BR RGH" : "Base 1.0";
                    Toast.makeText(this, getString(R.string.folder_linked_success, resolved)
                            + " (" + edition + ")", Toast.LENGTH_LONG).show();
                    if (MainActivity.isDifferentEngineLoaded(inspect.nativeLibraryName())) {
                        RestartActivity.restart(this);
                    }
                } else {
                    Toast.makeText(this, R.string.folder_missing_xex, Toast.LENGTH_LONG).show();
                }
            } else {
                Toast.makeText(this, R.string.iso_selection_cancelled, Toast.LENGTH_SHORT).show();
            }
        }
    }

    private void exportSavesToUri(Uri uri) {
        final Context app = getApplicationContext();
        new Thread(() -> {
            try (OutputStream out = app.getContentResolver().openOutputStream(uri)) {
                int count = SaveBackupManager.exportAllSavesToZip(GameConfigManager.getUserDataDir(app), out);
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    if (count > 0) {
                        Toast.makeText(this, getString(R.string.console_saves_exported_toast, count), Toast.LENGTH_LONG).show();
                    } else {
                        Toast.makeText(this, R.string.console_saves_none_to_export, Toast.LENGTH_LONG).show();
                    }
                });
            } catch (Exception e) {
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    Toast.makeText(this, getString(R.string.console_saves_io_error, e.getMessage()), Toast.LENGTH_LONG).show();
                });
            }
        }, "ExportSavesZip").start();
    }

    private void exportDiagnosticToUri(Uri uri) {
        final Context app = getApplicationContext();
        new Thread(() -> {
            try (OutputStream out = app.getContentResolver().openOutputStream(uri)) {
                DiagnosticExporter.writeReport(app, out);
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    Toast.makeText(this, R.string.console_support_diag_exported, Toast.LENGTH_LONG).show();
                });
            } catch (Exception e) {
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    Toast.makeText(this, getString(R.string.console_saves_io_error, e.getMessage()), Toast.LENGTH_LONG).show();
                });
            }
        }, "ExportDiagTxt").start();
    }

    private void importSavesFromUri(Uri uri) {
        final Context app = getApplicationContext();
        new Thread(() -> {
            try (InputStream probeIn = app.getContentResolver().openInputStream(uri)) {
                SaveBackupManager.ImportPreview preview =
                        SaveBackupManager.inspectBackup(GameConfigManager.getUserDataDir(app), probeIn);
                if (preview.validSaveFiles == 0) {
                    runOnUiThread(() -> {
                        if (isFinishing() || isDestroyed()) return;
                        Toast.makeText(this, R.string.console_saves_import_empty, Toast.LENGTH_LONG).show();
                    });
                    return;
                }
                if (preview.conflictCount > 0) {
                    runOnUiThread(() -> {
                        if (isFinishing() || isDestroyed()) return;
                        new AlertDialog.Builder(this)
                                .setTitle(R.string.console_saves_overwrite_title)
                                .setMessage(getString(R.string.console_saves_overwrite_msg,
                                        preview.conflictCount, preview.validSaveFiles))
                                .setNegativeButton(R.string.cancel_btn, null)
                                .setPositiveButton(android.R.string.ok, (d, w) -> performAtomicSaveImport(uri))
                                .show();
                    });
                } else {
                    performAtomicSaveImport(uri);
                }
            } catch (Exception e) {
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    Toast.makeText(this, getString(R.string.console_saves_io_error, e.getMessage()), Toast.LENGTH_LONG).show();
                });
            }
        }, "InspectSavesZip").start();
    }

    private void performAtomicSaveImport(Uri uri) {
        final Context app = getApplicationContext();
        new Thread(() -> {
            try (InputStream in = app.getContentResolver().openInputStream(uri)) {
                int count = SaveBackupManager.importSavesFromZip(GameConfigManager.getUserDataDir(app), in);
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    refreshSavesPanelAsync();
                    if (count > 0) {
                        Toast.makeText(this, getString(R.string.console_saves_imported_toast, count), Toast.LENGTH_LONG).show();
                    } else {
                        Toast.makeText(this, R.string.console_saves_import_empty, Toast.LENGTH_LONG).show();
                    }
                });
            } catch (Exception e) {
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    Toast.makeText(this, getString(R.string.console_saves_io_error, e.getMessage()), Toast.LENGTH_LONG).show();
                });
            }
        }, "ImportSavesZip").start();
    }

    private void importTu2PatchFromUri(Uri uri) {
        final Context app = getApplicationContext();
        new Thread(() -> {
            int message;
            try (InputStream input = app.getContentResolver().openInputStream(uri)) {
                PatchImport.Result result = PatchImport.install(GameConfigManager.getGameDir(app), input);
                message = result == PatchImport.Result.INSTALLED ? R.string.patch_added :
                        result == PatchImport.Result.EXISTS ? R.string.patch_exists : R.string.patch_mismatch;
            } catch (Exception e) {
                message = R.string.patch_failed;
            }
            final int text = message;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                updateUiState();
                new AlertDialog.Builder(this)
                        .setTitle(R.string.patch_select)
                        .setMessage(text)
                        .setPositiveButton(android.R.string.ok, null)
                        .show();
            });
        }, "TitleImportTu2").start();
    }

    private void handlePickedIsoUri(Uri uri) {
        if (layoutLoading != null) {
            layoutLoading.setVisibility(View.VISIBLE);
            if (tvLoadingText != null) {
                tvLoadingText.setText(R.string.processing_iso_selected);
            }
        }

        new Thread(() -> {
            try {
                String fileName = getFileName(uri);
                if (fileName == null || fileName.isEmpty()) {
                    fileName = "dantes_inferno.iso";
                }

                if ("file".equalsIgnoreCase(uri.getScheme()) && uri.getPath() != null) {
                    String path = uri.getPath();
                    runOnUiThread(() -> {
                        if (layoutLoading != null) layoutLoading.setVisibility(View.GONE);
                        launchGame(path);
                    });
                    return;
                }

                try {
                    ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(uri, "r");
                    if (pfd != null) {
                        int fd = pfd.detachFd();
                        if (fd >= 0) {
                            final String procFdPath = "/proc/self/fd/" + fd;
                            Log.i(TAG, "Detached ISO file descriptor: " + fd + " -> " + procFdPath);
                            runOnUiThread(() -> {
                                if (layoutLoading != null) layoutLoading.setVisibility(View.GONE);
                                Toast.makeText(this, R.string.iso_linked_instant, Toast.LENGTH_SHORT).show();
                                launchGame(procFdPath);
                            });
                            return;
                        }
                    }
                } catch (Exception e) {
                    Log.w(TAG, "Unable to detach file descriptor for URI: " + e.getMessage());
                }

                File cacheTarget = new File(getCacheDir(), fileName);
                runOnUiThread(() -> {
                    if (tvLoadingText != null) {
                        tvLoadingText.setText(getString(R.string.copying_iso_to_cache, cacheTarget.getName()));
                    }
                });

                try (InputStream in = getContentResolver().openInputStream(uri);
                     FileOutputStream out = new FileOutputStream(cacheTarget)) {
                    if (in == null) {
                        runOnUiThread(() -> {
                            if (layoutLoading != null) layoutLoading.setVisibility(View.GONE);
                            Toast.makeText(this, R.string.error_opening_iso, Toast.LENGTH_LONG).show();
                        });
                        return;
                    }
                    byte[] buffer = new byte[1024 * 1024];
                    int read;
                    long totalBytes = 0;
                    long lastUpdate = System.currentTimeMillis();
                    while ((read = in.read(buffer)) != -1) {
                        out.write(buffer, 0, read);
                        totalBytes += read;
                        long now = System.currentTimeMillis();
                        if (now - lastUpdate > 500) {
                            lastUpdate = now;
                            final long mb = totalBytes / (1024 * 1024);
                            runOnUiThread(() -> {
                                if (tvLoadingText != null) {
                                    tvLoadingText.setText(getString(R.string.copying_iso_progress, mb));
                                }
                            });
                        }
                    }
                    out.flush();
                }

                String resolvedPath = cacheTarget.getAbsolutePath();
                runOnUiThread(() -> {
                    if (layoutLoading != null) layoutLoading.setVisibility(View.GONE);
                    Toast.makeText(this, R.string.iso_loaded_success, Toast.LENGTH_SHORT).show();
                    launchGame(resolvedPath);
                });
            } catch (Exception e) {
                Log.e(TAG, "Failed to resolve ISO file: " + e.getMessage(), e);
                runOnUiThread(() -> {
                    if (layoutLoading != null) layoutLoading.setVisibility(View.GONE);
                    Toast.makeText(this, getString(R.string.error_processing_iso, e.getMessage()), Toast.LENGTH_LONG).show();
                });
            }
        }).start();
    }

    private void launchGame(final String isoPath) {
        if (rowHomePlay != null) rowHomePlay.setEnabled(false);
        if (rowHomeOptions != null) rowHomeOptions.setEnabled(false);

        boolean hasIsoExtra = (isoPath != null && !isoPath.isEmpty());
        boolean turnipRequested = !hasIsoExtra
                && GameConfigManager.isTurnipEnabled(this)
                && GameConfigManager.hasCustomDriverInstalled(this);
        GameConfigManager.markTurnipLaunchInProgress(this, turnipRequested);

        Intent intent = new Intent(TitleActivity.this, MainActivity.class);
        if (isoPath != null && !isoPath.isEmpty()) {
            GameConfigManager.clearCustomGamePath(this);
            intent.putExtra(GameConfigManager.EXTRA_ISO_PATH, isoPath);
        }
        startActivity(intent);
        overridePendingTransition(android.R.anim.fade_in, android.R.anim.fade_out);
    }

    private String formatRelativeTime(long epochMs) {
        long diffMin = Math.max(0L, (System.currentTimeMillis() - epochMs) / 60000L);
        if (diffMin < 2L) return getString(R.string.console_time_just_now);
        if (diffMin < 60L) return getString(R.string.console_time_mins_ago, (int) diffMin);
        long diffHours = diffMin / 60L;
        if (diffHours < 24L) return getString(R.string.console_time_hours_ago, (int) diffHours);
        long diffDays = diffHours / 24L;
        return getString(R.string.console_time_days_ago, (int) diffDays);
    }

    private static long dirSizeBytes(File dir) {
        if (dir == null || !dir.exists()) return 0L;
        long total = 0L;
        File[] list = dir.listFiles();
        if (list == null) return 0L;
        for (File f : list) {
            total += f.isDirectory() ? dirSizeBytes(f) : f.length();
        }
        return total;
    }

    private static int expectationRes(DeviceAdvisor.Recommendation rec) {
        if (rec.verifiedHardware) return R.string.console_device_expect_verified;
        switch (rec.tier) {
            case OPTIMAL: return R.string.console_device_expect_optimal;
            case RECOMMENDED: return R.string.console_device_expect_recommended;
            case PLAYABLE: return R.string.console_device_expect_playable;
            case EXPERIMENTAL: return R.string.console_device_expect_experimental;
            case UNSUPPORTED:
            default: return R.string.console_device_expect_unsupported;
        }
    }

    private static int tierLabelRes(DeviceAdvisor.Tier tier) {
        switch (tier) {
            case OPTIMAL: return R.string.console_device_tier_optimal;
            case RECOMMENDED: return R.string.console_device_tier_recommended;
            case PLAYABLE: return R.string.console_device_tier_playable;
            case EXPERIMENTAL: return R.string.console_device_tier_experimental;
            case UNSUPPORTED:
            default: return R.string.console_device_tier_unsupported;
        }
    }

    private static int tierColor(DeviceAdvisor.Tier tier) {
        switch (tier) {
            case OPTIMAL: return 0xFF7EE787;
            case RECOMMENDED: return 0xFFE59A30;
            case PLAYABLE: return 0xFFD4A762;
            case EXPERIMENTAL: return 0xFFFFA657;
            case UNSUPPORTED:
            default: return 0xFFF27970;
        }
    }

    private String getFileName(Uri uri) {
        String result = null;
        if (uri.getScheme() != null && uri.getScheme().equals("content")) {
            try (Cursor cursor = getContentResolver().query(uri, null, null, null, null)) {
                if (cursor != null && cursor.moveToFirst()) {
                    int index = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                    if (index >= 0) result = cursor.getString(index);
                }
            } catch (Exception ignored) {}
        }
        if (result == null) {
            result = uri.getPath();
            if (result != null) {
                int cut = result.lastIndexOf('/');
                if (cut != -1) result = result.substring(cut + 1);
            }
        }
        return result;
    }

    private void checkStoragePermissions() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            if (!Environment.isExternalStorageManager()) {
                new AlertDialog.Builder(this)
                        .setTitle(R.string.storage_access_title)
                        .setMessage(R.string.storage_access_message_iso)
                        .setPositiveButton(R.string.grant_btn, (dialog, which) -> {
                            try {
                                Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION);
                                intent.setData(Uri.parse("package:" + getPackageName()));
                                startActivityForResult(intent, REQUEST_CODE_STORAGE);
                            } catch (Exception e) {
                                Intent intent = new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION);
                                startActivityForResult(intent, REQUEST_CODE_STORAGE);
                            }
                        })
                        .setNegativeButton(R.string.continue_btn, null)
                        .show();
            }
        } else {
            if (checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) != PackageManager.PERMISSION_GRANTED) {
                requestPermissions(
                        new String[]{Manifest.permission.READ_EXTERNAL_STORAGE, Manifest.permission.WRITE_EXTERNAL_STORAGE},
                        REQUEST_CODE_STORAGE
                );
            }
        }
    }
}
