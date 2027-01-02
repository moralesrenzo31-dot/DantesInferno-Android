package com.dantesinferno.game;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.view.LayoutInflater;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import androidx.appcompat.app.AlertDialog;
import androidx.appcompat.app.AppCompatActivity;
import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;

import java.io.File;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Minimalist console-style Options screen for Dante's Inferno Android.
 * Replaces legacy stacked forms/spinners with flat < Value > console rows,
 * a live per-GPU Driver Verdict card, 1-tap Auto-Configure, and a single
 * contextual plain-language help footer.
 */
public class SettingsActivity extends AppCompatActivity {

    public static final String EXTRA_INITIAL_TAB = "EXTRA_INITIAL_TAB";

    private static final int REQUEST_CODE_DRIVER_ZIP = 2001;
    private static final int REQUEST_CODE_DLC_FILE = 2002;
    private static final int REQUEST_CODE_DLC_FOLDER = 2003;
    private static final int REQUEST_CODE_UPDATE_PATCH = 2004;

    private RadioGroup tabsGroup;
    private ScrollView settingsScroll;
    private LinearLayout optionsContainer;
    private View bannerDriverVerdict;
    private TextView tvDriverVerdictTitle;
    private TextView tvDriverVerdictDetail;
    private TextView tvSettingsProfilePill;
    private TextView tvSettingsHint;

    private int activeTabId = R.id.tab_display;
    private View selectedRowView = null;
    private final List<View> currentRows = new ArrayList<>();

    // Track restart-required settings so changing renderer or active driver always relaunches cleanly.
    private int initialRendererMode;
    private boolean mInitialUseTurnip;
    private boolean mInitialA6xxCompat;
    private String mInitialDriverName;

    // Async cached metadata for Files tab
    private String cachedCacheSizeText = "…";
    private String cachedDlcBadgeText = "…";
    private String cachedEditionBadge = "Base 1.0";
    private boolean cachedHasRemovablePatch = false;
    private int scanToken = 0;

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
        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        GameConfigManager.ensureDriverPreferencesMigrated(this);

        initialRendererMode = RendererSession.mode(this);
        mInitialUseTurnip = GameConfigManager.isTurnipEnabled(this);
        mInitialA6xxCompat = GameConfigManager.isA6xxCompatEnabled(this);
        mInitialDriverName = GameConfigManager.getDriverName(this);

        setContentView(R.layout.activity_settings);
        hideSystemUi();

        View root = findViewById(R.id.settings_root);
        if (root != null) {
            ViewCompat.setOnApplyWindowInsetsListener(root, (v, insets) -> {
                Insets bars = insets.getInsets(
                        WindowInsetsCompat.Type.displayCutout() | WindowInsetsCompat.Type.systemBars());
                int baseH = (int) (24 * getResources().getDisplayMetrics().density);
                int baseV = (int) (12 * getResources().getDisplayMetrics().density);
                v.setPadding(
                        Math.max(baseH, bars.left),
                        Math.max(baseV, bars.top),
                        Math.max(baseH, bars.right),
                        Math.max(baseV, bars.bottom));
                return WindowInsetsCompat.CONSUMED;
            });
        }

        tabsGroup = findViewById(R.id.settings_tabs);
        settingsScroll = findViewById(R.id.settings_scroll);
        optionsContainer = findViewById(R.id.options_list_container);
        bannerDriverVerdict = findViewById(R.id.banner_driver_verdict);
        tvDriverVerdictTitle = findViewById(R.id.tv_driver_verdict_title);
        tvDriverVerdictDetail = findViewById(R.id.tv_driver_verdict_detail);
        tvSettingsProfilePill = findViewById(R.id.tv_settings_profile_pill);
        tvSettingsHint = findViewById(R.id.tv_settings_hint);

        findViewById(R.id.btn_back).setOnClickListener(v -> saveAndExit(true));
        findViewById(R.id.btn_settings_auto_apply).setOnClickListener(v -> {
            DeviceAdvisor.Recommendation rec = DeviceAdvisor.applyRecommendedSettings(this);
            Toast.makeText(this,
                    getString(R.string.console_device_applied_toast, rec.deviceTitle),
                    Toast.LENGTH_LONG).show();
            refreshHeaderPill();
            rebuildActiveTab();
        });
        findViewById(R.id.btn_restart_app).setOnClickListener(v -> {
            GameConfigManager.saveTomlConfig(this);
            Toast.makeText(this, R.string.restarting_clean_process, Toast.LENGTH_SHORT).show();
            RestartActivity.restart(this);
        });

        tabsGroup.setOnCheckedChangeListener((group, checkedId) -> {
            activeTabId = checkedId;
            rebuildActiveTab();
            if (checkedId == R.id.tab_storage) scanFilesMetadataAsync();
            if (settingsScroll != null) settingsScroll.scrollTo(0, 0);
        });

        int initialTab = getIntent() != null
                ? getIntent().getIntExtra(EXTRA_INITIAL_TAB, R.id.tab_display)
                : R.id.tab_display;
        if (initialTab != R.id.tab_display && initialTab != R.id.tab_graphics
                && initialTab != R.id.tab_drivers && initialTab != R.id.tab_controls
                && initialTab != R.id.tab_storage && initialTab != R.id.tab_advanced) {
            initialTab = R.id.tab_display;
        }
        refreshHeaderPill();
        tabsGroup.check(initialTab);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemUi();
    }

    private void hideSystemUi() {
        Window window = getWindow();
        if (window == null) return;
        try {
            View decor = window.getDecorView();
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                window.setDecorFitsSystemWindows(false);
                WindowInsetsController c = decor.getWindowInsetsController();
                if (c != null) {
                    c.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                    c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                }
            } else {
                @SuppressWarnings("deprecation")
                int flags = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_FULLSCREEN;
                decor.setSystemUiVisibility(flags);
            }
        } catch (Throwable ignored) {}
    }

    private void refreshHeaderPill() {
        if (tvSettingsProfilePill == null) return;
        DeviceAdvisor.Recommendation rec = DeviceAdvisor.inspect(this);
        boolean matches = DeviceAdvisor.matchesCurrentConfig(this, rec);
        if (matches) {
            tvSettingsProfilePill.setText("✓ " + getString(R.string.opt_pill_auto_optimized));
            tvSettingsProfilePill.setTextColor(0xFF7EE787);
        } else {
            tvSettingsProfilePill.setText(R.string.opt_pill_custom);
            tvSettingsProfilePill.setTextColor(0xFFE59A30);
        }
    }

    private void rebuildActiveTab() {
        optionsContainer.removeAllViews();
        currentRows.clear();
        selectedRowView = null;

        if (activeTabId == R.id.tab_drivers || activeTabId == R.id.tab_graphics) {
            bindDriverVerdictBanner();
            bannerDriverVerdict.setVisibility(View.VISIBLE);
        } else {
            bannerDriverVerdict.setVisibility(View.GONE);
        }

        if (activeTabId == R.id.tab_display) {
            buildDisplayTab();
        } else if (activeTabId == R.id.tab_graphics) {
            buildGraphicsTab();
        } else if (activeTabId == R.id.tab_drivers) {
            buildDriversTab();
        } else if (activeTabId == R.id.tab_controls) {
            buildControlsTab();
        } else if (activeTabId == R.id.tab_storage) {
            // Rebuilding after a scan must not schedule another scan.
            buildFilesTab();
        } else if (activeTabId == R.id.tab_advanced) {
            buildAdvancedTab();
        }

        if (!currentRows.isEmpty()) {
            View first = currentRows.get(0);
            Object hintTag = first.getTag();
            selectRow(first, hintTag instanceof String ? (String) hintTag : getString(R.string.console_hint_options));
        }
    }

    private void bindDriverVerdictBanner() {
        DeviceAdvisor.Recommendation rec = DeviceAdvisor.inspect(this);
        String title;
        String detail;
        int color;
        switch (rec.turnipAdvice) {
            case AVOID_BLACK_SCREEN:
                title = "⚠ " + getString(R.string.driver_verdict_avoid_title, rec.gpuLabel);
                detail = getString(R.string.console_device_turnip_avoid);
                color = 0xFFFFA657;
                break;
            case NOT_SUPPORTED_MALI:
                title = "✓ " + getString(R.string.driver_verdict_mali_title, rec.gpuLabel);
                detail = getString(R.string.console_device_turnip_mali);
                color = 0xFF7EE787;
                break;
            case OPTIONAL_COMPAT:
                title = "💡 " + getString(R.string.driver_verdict_a6xx_title, rec.gpuLabel);
                detail = getString(R.string.driver_verdict_a6xx_detail, rec.optionalDriverHint);
                color = 0xFFE59A30;
                break;
            case OPTIONAL_BOOST:
            default:
                title = "✓ " + getString(R.string.driver_verdict_none_needed_title, rec.gpuLabel);
                detail = getString(R.string.driver_verdict_optional_detail, rec.optionalDriverHint);
                color = 0xFF7EE787;
                break;
        }
        tvDriverVerdictTitle.setText(title);
        tvDriverVerdictTitle.setTextColor(color);
        tvDriverVerdictDetail.setText(detail);
    }

    // ==================== TAB 1: DISPLAY & LANGUAGE ====================
    private void buildDisplayTab() {
        addCycleRow(
                getString(R.string.opt_resolution),
                getResources().getStringArray(R.array.resolution_scale_options),
                GameConfigManager.getResolutionScaleIdx(this),
                getString(R.string.desc_resolution_scale),
                idx -> {
                    GameConfigManager.setResolutionScaleIdx(this, idx);
                    DeviceAdvisor.markUserCustomized(this);
                    refreshHeaderPill();
                });

        addToggleRow(
                getString(R.string.opt_reduce_540),
                GameConfigManager.reduceNative540(this),
                getString(R.string.desc_reduce_540),
                enabled -> {
                    GameConfigManager.setReduceNative540(this, enabled);
                    DeviceAdvisor.markUserCustomized(this);
                    refreshHeaderPill();
                });

        addCycleRow(
                getString(R.string.opt_fps_target),
                getResources().getStringArray(R.array.fps_limit_options),
                GameConfigManager.getFpsLimitIdx(this),
                getString(R.string.desc_fps_limit),
                idx -> {
                    GameConfigManager.setFpsLimitIdx(this, idx);
                    DeviceAdvisor.markUserCustomized(this);
                    refreshHeaderPill();
                });

        String[] aspectOptions = getResources().getStringArray(R.array.aspect_ratio_options);
        boolean offerFull43 = GameConfigManager.supportsFull43(this);
        if (offerFull43) {
            aspectOptions = java.util.Arrays.copyOf(aspectOptions, BootPolicy.FULL_4_3 + 1);
            aspectOptions[BootPolicy.FULL_4_3] = getString(R.string.aspect_full_43);
        }
        addCycleRow(
                getString(R.string.opt_aspect_ratio),
                aspectOptions,
                GameConfigManager.getAspectRatioIdx(this),
                getString(offerFull43 ? R.string.desc_full_43 : R.string.desc_aspect_ratio),
                idx -> GameConfigManager.setAspectRatioIdx(this, idx));

        addToggleRow(
                getString(R.string.opt_fps_counter),
                GameConfigManager.isShowFpsEnabled(this),
                getString(R.string.desc_fps_counter),
                enabled -> GameConfigManager.setShowFpsEnabled(this, enabled));

        int curFpsOp = GameConfigManager.getFpsOpacity(this);
        int fpsOpIdx = curFpsOp == 100 ? 1 : (curFpsOp == 60 ? 2 : (curFpsOp == 35 ? 3 : 0));
        addCycleRow(
                getString(R.string.opt_fps_opacity),
                getResources().getStringArray(R.array.fps_opacity_options),
                fpsOpIdx,
                getString(R.string.desc_fps_counter),
                idx -> {
                    int op = idx == 1 ? 100 : (idx == 2 ? 60 : (idx == 3 ? 35 : 90));
                    GameConfigManager.setFpsOpacity(this, op);
                });

        addCycleRow(
                getString(R.string.opt_launcher_lang),
                getResources().getStringArray(R.array.launcher_language_options),
                LocaleHelper.indexForLanguage(LocaleHelper.getSelectedLanguage(this)),
                getString(R.string.desc_launcher_language),
                idx -> {
                    String current = LocaleHelper.getSelectedLanguage(this);
                    String chosen = LocaleHelper.languageForIndex(idx);
                    if (!chosen.equals(current)) {
                        LocaleHelper.setSelectedLanguage(this, chosen);
                        recreate();
                    }
                });

        addCycleRow(
                getString(R.string.opt_game_lang),
                getResources().getStringArray(R.array.game_language_options),
                GameConfigManager.getGameLanguageIdx(this),
                getString(R.string.desc_game_language),
                idx -> GameConfigManager.setGameLanguageIdx(this, idx));
    }

    // ==================== TAB 2: GRAPHICS ====================
    private void buildGraphicsTab() {
        addCycleRow(
                getString(R.string.renderer_title),
                getResources().getStringArray(R.array.renderer_modes),
                RendererSession.mode(this),
                getString(R.string.renderer_help),
                mode -> {
                    GameConfigManager.setRendererMode(this, mode);
                    GameConfigManager.saveTomlConfig(this);
                    DeviceAdvisor.markUserCustomized(this);
                    refreshHeaderPill();
                    rebuildActiveTab();
                });

        RendererSession.Plan plan = RendererSession.preview(this, RendererSession.preferredEngine(this), false);
        String plannedLabel = RendererSession.label(this, plan.plannedRenderer)
                + (plan.safe ? " · SAFE" : "")
                + (plan.learnedFallback ? " · FALLBACK" : "");
        addActionRow(
                getString(R.string.opt_planned_renderer),
                plannedLabel,
                getString(R.string.console_device_next_launch_fmt,
                        RendererSession.label(this, plan.requestedMode),
                        RendererSession.label(this, plan.plannedRenderer)),
                plan.safe || plan.learnedFallback ? 0xFFFFA657 : 0xFF7EE787,
                null);

        addCycleRow(
                getString(R.string.opt_quick_profile),
                getResources().getStringArray(R.array.perf_profile_options),
                GameConfigManager.getPerfProfileIdx(this),
                getString(R.string.desc_perf_profile),
                idx -> {
                    GameConfigManager.applyPerfProfileDefaults(this, idx);
                    DeviceAdvisor.markUserCustomized(this);
                    refreshHeaderPill();
                });

        addToggleRow(
                getString(R.string.opt_light_effects),
                GameConfigManager.isLowEndEffectsEnabled(this),
                getString(R.string.desc_low_end_effects),
                enabled -> {
                    GameConfigManager.setLowEndEffectsEnabled(this, enabled);
                    GameConfigManager.saveTomlConfig(this);
                    DeviceAdvisor.markUserCustomized(this);
                    refreshHeaderPill();
                });

        addCycleRow(
                getString(R.string.opt_present_effect),
                getResources().getStringArray(R.array.present_effect_options),
                GameConfigManager.getPresentEffectIdx(this),
                getString(R.string.desc_present_effect),
                idx -> GameConfigManager.setPresentEffectIdx(this, idx));

        addCycleRow(
                getString(R.string.opt_anisotropic),
                getResources().getStringArray(R.array.anisotropic_options),
                GameConfigManager.getAnisotropicIdx(this),
                getString(R.string.desc_anisotropic),
                idx -> GameConfigManager.setAnisotropicIdx(this, idx));

        boolean rescueOn = RendererSession.prefs(this).getBoolean(RendererSession.RESCUE, false);
        addToggleRow(
                getString(R.string.rescue_next),
                rescueOn,
                getString(R.string.rescue_next_help),
                checked -> {
                    RendererSession.prefs(this).edit().putBoolean(RendererSession.RESCUE, checked).apply();
                    refreshHeaderPill();
                    rebuildActiveTab();
                });
    }

    // ==================== TAB 3: DRIVERS ====================
    private void buildDriversTab() {
        String activeDesc = GameConfigManager.getActiveDriverDescription(this);
        addActionRow(
                getString(R.string.opt_active_driver),
                activeDesc,
                getString(R.string.desc_custom_turnip_driver),
                GameConfigManager.isTurnipEnabled(this) ? 0xFF7EE787 : 0xFFD4A762,
                null);

        addToggleRow(
                getString(R.string.label_custom_turnip_driver),
                GameConfigManager.isTurnipEnabled(this),
                getString(R.string.desc_custom_turnip_driver),
                enabled -> {
                    GameConfigManager.setTurnipEnabled(this, enabled);
                    if (enabled) {
                        GameConfigManager.markTurnipLaunchInProgress(this, false);
                        boolean allowTurbo = BootPolicy.allowAdrenoTurbo(
                                true, GameConfigManager.getDriverName(this), GameConfigManager.isMediaTek());
                        GameConfigManager.setTurboEnabled(this, allowTurbo);
                    } else {
                        GameConfigManager.setTurboEnabled(this, false);
                    }
                    DeviceAdvisor.markUserCustomized(this);
                    refreshHeaderPill();
                    Toast.makeText(this,
                            enabled ? R.string.driver_turnip_enabled : R.string.driver_system_enabled,
                            Toast.LENGTH_SHORT).show();
                    rebuildActiveTab();
                });

        addActionRow(
                getString(R.string.opt_install_turnip),
                ".zip",
                getString(R.string.select_driver_zip_toast),
                0xFFE59A30,
                this::launchDriverPicker);

        addActionRow(
                getString(R.string.opt_restore_system_driver),
                getString(R.string.gpu_driver_system_short),
                getString(R.string.system_driver_restored),
                0xFF7EE787,
                () -> {
                    GameConfigManager.setTurnipEnabled(this, false);
                    GameConfigManager.setTurboEnabled(this, false);
                    GameConfigManager.markTurnipLaunchInProgress(this, false);
                    refreshHeaderPill();
                    Toast.makeText(this, R.string.system_driver_restored, Toast.LENGTH_SHORT).show();
                    rebuildActiveTab();
                });

        BootPolicy.Gpu family = GameConfigManager.driverFamily(RendererSession.hardware(this).gpu);
        if (family == BootPolicy.Gpu.MALI || family == BootPolicy.Gpu.XCLIPSE || family == BootPolicy.Gpu.OTHER)
            return;
        addToggleRow(
                getString(R.string.label_a6xx_compat),
                GameConfigManager.isA6xxCompatEnabled(this),
                getString(R.string.desc_a6xx_compat),
                enabled -> {
                    GameConfigManager.setA6xxCompatEnabled(this, enabled);
                    DeviceAdvisor.markUserCustomized(this);
                    Toast.makeText(this,
                            enabled ? R.string.a6xx_compat_enabled : R.string.a6xx_compat_disabled,
                            Toast.LENGTH_SHORT).show();
                });

        addToggleRow(
                getString(R.string.label_turbo_mode),
                GameConfigManager.isTurboEnabled(this),
                getString(R.string.desc_turbo_mode),
                enabled -> GameConfigManager.setTurboEnabled(this, enabled));
    }

    // ==================== TAB 4: CONTROLS ====================
    private void buildControlsTab() {
        addToggleRow(
                getString(R.string.label_show_touch_controls),
                GameConfigManager.isShowVirtualController(this),
                getString(R.string.desc_show_touch_controls),
                enabled -> GameConfigManager.setShowVirtualController(this, enabled));

        addToggleRow(
                getString(R.string.opt_auto_hide_hud),
                GameConfigManager.isAutoHideHudEnabled(this),
                getString(R.string.desc_auto_hide_hud),
                enabled -> GameConfigManager.setAutoHideHudEnabled(this, enabled));

        int curOp = GameConfigManager.getControllerOpacity(this);
        int ctrlOpIdx = curOp == 100 ? 1 : (curOp == 50 ? 2 : (curOp == 25 ? 3 : 0));
        addCycleRow(
                getString(R.string.label_controller_opacity),
                getResources().getStringArray(R.array.controller_opacity_options),
                ctrlOpIdx,
                getString(R.string.desc_show_touch_controls),
                idx -> {
                    int op = idx == 1 ? 100 : (idx == 2 ? 50 : (idx == 3 ? 25 : 70));
                    GameConfigManager.setControllerOpacity(this, op);
                });

        addToggleRow(
                getString(R.string.label_touch_camera_swipe),
                GameConfigManager.isTouchCameraSwipeEnabled(this),
                getString(R.string.desc_touch_camera_swipe),
                enabled -> GameConfigManager.setTouchCameraSwipeEnabled(this, enabled));

        final int[] sensSteps = {50, 75, 100, 120, 135, 150, 175, 200, 250, 300};
        String[] sensLabels = new String[sensSteps.length];
        int curSens = GameConfigManager.getCameraSensitivity(this);
        int bestSensIdx = 4;
        int bestDiff = Integer.MAX_VALUE;
        for (int i = 0; i < sensSteps.length; i++) {
            sensLabels[i] = sensSteps[i] + "%";
            int diff = Math.abs(sensSteps[i] - curSens);
            if (diff < bestDiff) {
                bestDiff = diff;
                bestSensIdx = i;
            }
        }
        addCycleRow(
                getString(R.string.opt_camera_sensitivity),
                sensLabels,
                bestSensIdx,
                getString(R.string.desc_touch_camera_swipe),
                idx -> GameConfigManager.setCameraSensitivity(this, sensSteps[idx]));

        addActionRow(
                getString(R.string.opt_reset_hud),
                "",
                getString(R.string.hud_layout_reset_toast),
                0xFFE59A30,
                () -> {
                    GameConfigManager.resetAllHudTransforms(this);
                    Toast.makeText(this, R.string.hud_layout_reset_toast, Toast.LENGTH_SHORT).show();
                });
    }

    // ==================== TAB 5: FILES, TU2 & DLC ====================
    private void buildFilesTab() {
        addActionRow(
                getString(R.string.patch_select),
                cachedEditionBadge,
                getString(R.string.patch_guide),
                "TU2".equals(cachedEditionBadge) ? 0xFF7EE787 : 0xFFE59A30,
                this::promptTu2PatchImport);

        if (cachedHasRemovablePatch) {
            addActionRow(
                    getString(R.string.console_gd_disable_tu2),
                    "Base 1.0",
                    getString(R.string.console_gd_disable_tu2_confirm),
                    0xFFFFA657,
                    this::disableTu2PatchWithConfirmation);
        }

        addActionRow(
                getString(R.string.opt_install_dlc_file),
                "STFS / .zip",
                getString(R.string.desc_dlc_packs),
                0xFFE59A30,
                () -> {
                    Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                    intent.addCategory(Intent.CATEGORY_OPENABLE);
                    intent.setType("*/*");
                    intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
                    startActivityForResult(intent, REQUEST_CODE_DLC_FILE);
                });

        addActionRow(
                getString(R.string.opt_install_dlc_folder),
                "454108CF",
                getString(R.string.desc_dlc_packs),
                0xFFD4A762,
                () -> startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), REQUEST_CODE_DLC_FOLDER));

        addActionRow(
                getString(R.string.opt_manage_dlc),
                cachedDlcBadgeText,
                getString(R.string.dlc_compat_tu2_note),
                0xFF7EE787,
                this::showManageDlcsDialog);

        addActionRow(
                getString(R.string.btn_clear_shader_cache),
                cachedCacheSizeText,
                getString(R.string.desc_shader_cache_benefit),
                0xFFF27970,
                () -> {
                    GameConfigManager.clearCache(this);
                    Toast.makeText(this, R.string.cache_cleared_toast, Toast.LENGTH_SHORT).show();
                    scanFilesMetadataAsync();
                });

        addActionRow(
                getString(R.string.console_updates_check_btn),
                "GitHub",
                getString(R.string.console_hint_updates),
                0xFFE59A30,
                () -> AppUpdater.checkAndPromptUpdate(this, true));
    }

    // ==================== TAB 6: ADVANCED ====================
    private void buildAdvancedTab() {
        addToggleRow(
                getString(R.string.label_async_shaders),
                GameConfigManager.isAsyncShadersEnabled(this),
                getString(R.string.desc_async_shaders),
                enabled -> GameConfigManager.setAsyncShadersEnabled(this, enabled));

        addCycleRow(
                getString(R.string.opt_shader_threads),
                getResources().getStringArray(R.array.shader_threads_options),
                GameConfigManager.getPipelineThreadsIdx(this),
                getString(R.string.desc_async_shaders),
                idx -> GameConfigManager.setPipelineThreadsIdx(this, idx));

        addCycleRow(
                getString(R.string.opt_vulkan_present),
                getResources().getStringArray(R.array.vulkan_present_mode_options),
                GameConfigManager.getVulkanPresentModeIdx(this),
                getString(R.string.desc_vulkan_present_mode),
                idx -> GameConfigManager.setVulkanPresentModeIdx(this, idx));

        SharedPreferences prefs = getSharedPreferences(MainActivity.PREF_NAME, MODE_PRIVATE);
        addToggleRow(
                getString(R.string.battery_guard),
                prefs.getBoolean("battery_guard", false),
                getString(R.string.desc_fps_limit),
                checked -> prefs.edit().putBoolean("battery_guard", checked).apply());

        addToggleRow(
                getString(R.string.label_disable_logs),
                GameConfigManager.isDisableDebug(this),
                getString(R.string.desc_disable_logs),
                enabled -> GameConfigManager.setDisableDebug(this, enabled));

        addActionRow(
                getString(R.string.btn_restart_app),
                "",
                getString(R.string.restarting_clean_process),
                0xFFE59A30,
                () -> {
                    GameConfigManager.saveTomlConfig(this);
                    Toast.makeText(this, R.string.restarting_clean_process, Toast.LENGTH_SHORT).show();
                    RestartActivity.restart(this);
                });
    }

    // ==================== REUSABLE CONSOLE ROW BUILDERS ====================
    private interface IntConsumer { void accept(int value); }
    private interface BoolConsumer { void accept(boolean value); }

    private void addCycleRow(String label, String[] options, int initialIdx, String hint, IntConsumer onChange) {
        if (options == null || options.length == 0) return;
        final int[] cur = {Math.max(0, Math.min(initialIdx, options.length - 1))};

        View row = inflateOptionRow(label, hint);
        View stepper = row.findViewById(R.id.layout_opt_stepper);
        TextView btnPrev = row.findViewById(R.id.btn_opt_prev);
        TextView tvVal = row.findViewById(R.id.tv_opt_value);
        TextView btnNext = row.findViewById(R.id.btn_opt_next);
        stepper.setVisibility(View.VISIBLE);
        tvVal.setText(options[cur[0]]);

        Runnable stepNext = () -> {
            selectRow(row, hint);
            cur[0] = (cur[0] + 1) % options.length;
            tvVal.setText(options[cur[0]]);
            onChange.accept(cur[0]);
        };
        Runnable stepPrev = () -> {
            selectRow(row, hint);
            cur[0] = (cur[0] - 1 + options.length) % options.length;
            tvVal.setText(options[cur[0]]);
            onChange.accept(cur[0]);
        };

        btnPrev.setOnClickListener(v -> stepPrev.run());
        btnNext.setOnClickListener(v -> stepNext.run());
        row.setOnClickListener(v -> stepNext.run());
    }

    private void addToggleRow(String label, boolean initialValue, String hint, BoolConsumer onChange) {
        final boolean[] cur = {initialValue};
        final String onStr = getString(R.string.opt_state_on);
        final String offStr = getString(R.string.opt_state_off);

        View row = inflateOptionRow(label, hint);
        View stepper = row.findViewById(R.id.layout_opt_stepper);
        TextView btnPrev = row.findViewById(R.id.btn_opt_prev);
        TextView tvVal = row.findViewById(R.id.tv_opt_value);
        TextView btnNext = row.findViewById(R.id.btn_opt_next);
        stepper.setVisibility(View.VISIBLE);

        Runnable render = () -> {
            tvVal.setText(cur[0] ? onStr : offStr);
            tvVal.setTextColor(cur[0] ? 0xFF7EE787 : 0xFFB8A896);
        };
        render.run();

        Runnable toggle = () -> {
            selectRow(row, hint);
            cur[0] = !cur[0];
            render.run();
            onChange.accept(cur[0]);
        };

        btnPrev.setOnClickListener(v -> toggle.run());
        btnNext.setOnClickListener(v -> toggle.run());
        row.setOnClickListener(v -> toggle.run());
    }

    private void addActionRow(String label, String badge, String hint, int badgeColor, Runnable onClick) {
        View row = inflateOptionRow(label, hint);
        View actionBox = row.findViewById(R.id.layout_opt_action);
        TextView tvBadge = row.findViewById(R.id.tv_opt_action_badge);
        TextView tvChevron = row.findViewById(R.id.tv_opt_action_chevron);
        actionBox.setVisibility(View.VISIBLE);
        tvBadge.setText(badge != null ? badge : "");
        tvBadge.setTextColor(badgeColor);
        tvChevron.setVisibility(onClick != null ? View.VISIBLE : View.INVISIBLE);

        row.setOnClickListener(v -> {
            selectRow(row, hint);
            if (onClick != null) onClick.run();
        });
    }

    private View inflateOptionRow(String label, String hint) {
        if (!currentRows.isEmpty()) {
            View divider = new View(this);
            divider.setLayoutParams(new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, 1));
            divider.setBackgroundColor(0x22F4E7D1);
            optionsContainer.addView(divider);
        }
        View row = LayoutInflater.from(this).inflate(R.layout.item_console_option, optionsContainer, false);
        TextView tvLabel = row.findViewById(R.id.tv_opt_label);
        tvLabel.setText(label.toUpperCase(Locale.getDefault()));
        row.setTag(hint);
        row.setOnFocusChangeListener((v, hasFocus) -> {
            if (hasFocus) selectRow(row, hint);
        });
        optionsContainer.addView(row);
        currentRows.add(row);
        return row;
    }

    private void selectRow(View row, String hint) {
        if (selectedRowView != null && selectedRowView != row) {
            selectedRowView.setBackgroundResource(R.drawable.bg_console_row_idle);
        }
        selectedRowView = row;
        if (row != null) {
            row.setBackgroundResource(R.drawable.bg_console_row_selected);
        }
        if (tvSettingsHint != null && hint != null) {
            tvSettingsHint.setText(hint);
        }
    }

    // ==================== ASYNC FILES / DLC / TU2 / DRIVER ACTIONS ====================
    private void scanFilesMetadataAsync() {
        final int token = ++scanToken;
        final Context app = getApplicationContext();
        new Thread(() -> {
            long cacheBytes = GameConfigManager.getCacheSizeBytes(app);
            File storage = GameConfigManager.getStorageDir(app);
            File userData = GameConfigManager.getUserDataDir(app);
            List<DlcManager.InstalledDlc> dlcs = DlcManager.listInstalledDlcs(storage, userData);
            File gameDir = GameConfigManager.getGameDir(app);
            XexInspector.Result xex = XexInspector.inspectDirectory(gameDir);
            final boolean hasPatch = (gameDir != null && XexInspector.findDefaultXexpInDir(gameDir) != null);
            final String cacheStr = getString(R.string.cache_size_format, cacheBytes / (1024.0 * 1024.0));
            final String dlcStr = dlcs.isEmpty()
                    ? getString(R.string.dlc_status_none)
                    : String.valueOf(dlcs.size()) + " DLC";
            final String edition = (xex != null && xex.useTu2Engine()) ? "TU2" : "Base 1.0";
            runOnUiThread(() -> {
                if (token != scanToken || isFinishing() || isDestroyed()) return;
                if (cacheStr.equals(cachedCacheSizeText) && dlcStr.equals(cachedDlcBadgeText)
                        && edition.equals(cachedEditionBadge) && hasPatch == cachedHasRemovablePatch) return;
                cachedCacheSizeText = cacheStr;
                cachedDlcBadgeText = dlcStr;
                cachedEditionBadge = edition;
                cachedHasRemovablePatch = hasPatch;
                if (activeTabId == R.id.tab_storage) {
                    // The optional Disable TU2 row can change the indices. Match by label.
                    String selected = null;
                    boolean focused = false;
                    if (selectedRowView != null) {
                        TextView label = selectedRowView.findViewById(R.id.tv_opt_label);
                        selected = label.getText().toString();
                        focused = selectedRowView.hasFocus();
                    }
                    rebuildActiveTab();
                    if (selected != null) {
                        for (View row : currentRows) {
                            TextView label = row.findViewById(R.id.tv_opt_label);
                            if (selected.contentEquals(label.getText())) {
                                selectRow(row, (String) row.getTag());
                                if (focused) row.requestFocus();
                                break;
                            }
                        }
                    }
                }
            });
        }, "SettingsFilesScan").start();
    }

    private void launchDriverPicker() {
        Toast.makeText(this, R.string.select_driver_zip_toast, Toast.LENGTH_LONG).show();
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        startActivityForResult(intent, REQUEST_CODE_DRIVER_ZIP);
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
                .setPositiveButton(android.R.string.ok, (d, w) ->
                        startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                                .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), REQUEST_CODE_UPDATE_PATCH))
                .show();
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
                    scanFilesMetadataAsync();
                    if (disabled && MainActivity.hasLaunchedEngineInProcess()) {
                        RestartActivity.restart(this);
                    }
                })
                .show();
    }

    private void importUpdatePatch(Uri uri) {
        if (MainActivity.isSessionActive()) {
            Toast.makeText(this, R.string.patch_running, Toast.LENGTH_LONG).show();
            return;
        }
        Context app = getApplicationContext();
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
                scanFilesMetadataAsync();
                new AlertDialog.Builder(this)
                        .setTitle(R.string.patch_select).setMessage(text)
                        .setPositiveButton(android.R.string.ok, null).show();
            });
        }, "ImportUpdatePatch").start();
    }

    private void showManageDlcsDialog() {
        new Thread(() -> {
            File storage = GameConfigManager.getStorageDir(getApplicationContext());
            File userData = GameConfigManager.getUserDataDir(getApplicationContext());
            List<DlcManager.InstalledDlc> list = DlcManager.listInstalledDlcs(storage, userData);
            runOnUiThread(() -> {
                if (isDestroyed() || isFinishing()) return;
                if (list.isEmpty()) {
                    Toast.makeText(this, R.string.dlc_status_none, Toast.LENGTH_SHORT).show();
                    return;
                }
                CharSequence[] items = new CharSequence[list.size()];
                for (int i = 0; i < list.size(); i++) {
                    DlcManager.InstalledDlc d = list.get(i);
                    items[i] = d.displayName + " (" + DlcManager.formatSizeMb(d.sizeBytes) + ")";
                }
                new AlertDialog.Builder(this)
                        .setTitle(R.string.dlc_manage_dialog_title)
                        .setItems(items, (dialog, which) -> {
                            DlcManager.InstalledDlc target = list.get(which);
                            new AlertDialog.Builder(this)
                                    .setTitle(R.string.dlc_remove_confirm_title)
                                    .setMessage(getString(R.string.dlc_remove_confirm_msg, target.displayName))
                                    .setPositiveButton(R.string.dlc_remove_btn, (d2, w2) -> new Thread(() -> {
                                        DlcManager.removeDlc(storage, userData, target.contentId);
                                        GameConfigManager.saveTomlConfig(getApplicationContext());
                                        runOnUiThread(() -> {
                                            scanFilesMetadataAsync();
                                            Toast.makeText(this,
                                                    getString(R.string.dlc_removed_toast, target.displayName),
                                                    Toast.LENGTH_SHORT).show();
                                        });
                                    }, "DlcRemoveOne").start())
                                    .setNegativeButton(android.R.string.cancel, null)
                                    .show();
                        })
                        .setNeutralButton(R.string.dlc_remove_all_btn, (dialog, which) -> new Thread(() -> {
                            int count = DlcManager.removeAllDlcs(storage, userData);
                            GameConfigManager.saveTomlConfig(getApplicationContext());
                            runOnUiThread(() -> {
                                scanFilesMetadataAsync();
                                Toast.makeText(this,
                                        getString(R.string.dlc_removed_all_toast, count),
                                        Toast.LENGTH_SHORT).show();
                            });
                        }, "DlcRemoveAll").start())
                        .setNegativeButton(android.R.string.ok, null)
                        .show();
            });
        }, "DlcListDialog").start();
    }

    private void onDlcImportComplete(DlcManager.ImportResult res) {
        if (isDestroyed() || isFinishing()) return;
        scanFilesMetadataAsync();
        if (res.totalSuccess() > 0) {
            StringBuilder names = new StringBuilder();
            int shown = Math.min(res.installedNames.size(), 3);
            for (int i = 0; i < shown; i++) {
                if (i > 0) names.append(", ");
                names.append(res.installedNames.get(i));
            }
            if (res.installedNames.size() > shown) {
                names.append(" (+").append(res.installedNames.size() - shown).append(")");
            }
            Toast.makeText(this,
                    getString(R.string.dlc_install_success, res.totalSuccess(), names.toString()),
                    Toast.LENGTH_LONG).show();
        } else {
            String detail = res.errors.isEmpty() ? getString(R.string.dlc_none_found) : res.errors.get(0);
            if (res.errors.stream().anyMatch(s -> s.contains("Title Update package"))) {
                new AlertDialog.Builder(this)
                        .setTitle(R.string.tu_package_title)
                        .setMessage(R.string.tu_package_help)
                        .setPositiveButton(android.R.string.ok, null).show();
                return;
            }
            Toast.makeText(this, getString(R.string.dlc_install_failed, detail), Toast.LENGTH_LONG).show();
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQUEST_CODE_UPDATE_PATCH) {
            if (resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
                importUpdatePatch(data.getData());
            }
            return;
        }
        if (requestCode == REQUEST_CODE_DRIVER_ZIP && resultCode == Activity.RESULT_OK
                && data != null && data.getData() != null) {
            Uri uri = data.getData();
            Toast.makeText(this, R.string.extracting_driver_package, Toast.LENGTH_SHORT).show();
            new Thread(() -> {
                try {
                    String driverName = GameConfigManager.extractDriverZip(this, uri);
                    runOnUiThread(() -> {
                        if (driverName != null) {
                            DeviceAdvisor.markUserCustomized(this);
                            refreshHeaderPill();
                            rebuildActiveTab();
                            Toast.makeText(this,
                                    getString(R.string.driver_installed_success, driverName),
                                    Toast.LENGTH_LONG).show();
                        } else {
                            Toast.makeText(this, R.string.no_vulkan_lib_found, Toast.LENGTH_LONG).show();
                        }
                    });
                } catch (Exception e) {
                    runOnUiThread(() -> Toast.makeText(this,
                            getString(R.string.error_extracting_driver, e.getMessage()),
                            Toast.LENGTH_LONG).show());
                }
            }, "ExtractDriverZip").start();
        } else if (requestCode == REQUEST_CODE_DLC_FILE && resultCode == Activity.RESULT_OK && data != null) {
            List<Uri> uris = new ArrayList<>();
            if (data.getClipData() != null) {
                int count = data.getClipData().getItemCount();
                for (int i = 0; i < count; i++) {
                    Uri u = data.getClipData().getItemAt(i).getUri();
                    if (u != null) uris.add(u);
                }
            } else if (data.getData() != null) {
                uris.add(data.getData());
            }
            if (!uris.isEmpty()) {
                Toast.makeText(this, R.string.dlc_installing_toast, Toast.LENGTH_SHORT).show();
                new Thread(() -> {
                    DlcManager.ImportResult agg = new DlcManager.ImportResult();
                    for (Uri u : uris) agg.merge(DlcManager.importFromUri(getApplicationContext(), u));
                    if (agg.totalSuccess() > 0) GameConfigManager.saveTomlConfig(getApplicationContext());
                    runOnUiThread(() -> onDlcImportComplete(agg));
                }, "DlcFileImport").start();
            }
        } else if (requestCode == REQUEST_CODE_DLC_FOLDER && resultCode == Activity.RESULT_OK
                && data != null && data.getData() != null) {
            Uri treeUri = data.getData();
            Toast.makeText(this, R.string.dlc_installing_toast, Toast.LENGTH_SHORT).show();
            new Thread(() -> {
                DlcManager.ImportResult res = DlcManager.importFromTreeUri(getApplicationContext(), treeUri);
                if (res.totalSuccess() > 0) GameConfigManager.saveTomlConfig(getApplicationContext());
                runOnUiThread(() -> onDlcImportComplete(res));
            }, "DlcFolderImport").start();
        }
    }

    private void saveAndExit(boolean showSavedToast) {
        GameConfigManager.saveTomlConfig(this);
        boolean nativeChanged = RendererSession.mode(this) != initialRendererMode;
        boolean driverChanged =
                (GameConfigManager.isTurnipEnabled(this) != mInitialUseTurnip)
                || (GameConfigManager.isA6xxCompatEnabled(this) != mInitialA6xxCompat)
                || !java.util.Objects.equals(GameConfigManager.getDriverName(this), mInitialDriverName);
        if (nativeChanged || (driverChanged && MainActivity.isSessionActive())) {
            Toast.makeText(this, R.string.restarting_clean_process, Toast.LENGTH_SHORT).show();
            RestartActivity.restart(this);
            return;
        }
        if (showSavedToast) {
            Toast.makeText(this, R.string.settings_saved_toast, Toast.LENGTH_SHORT).show();
        }
        finish();
    }

    @Override
    public void onBackPressed() {
        saveAndExit(false);
    }
}
