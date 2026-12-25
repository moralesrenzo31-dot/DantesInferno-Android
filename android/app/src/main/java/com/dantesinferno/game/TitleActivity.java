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
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.util.Log;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageView;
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

public class TitleActivity extends AppCompatActivity {

    private static final String TAG = "TitleActivity";
    private static final int REQUEST_CODE_STORAGE = 1001;
    private static final int REQUEST_CODE_ISO = 1002;
    private static final int REQUEST_CODE_FOLDER = 1003;

    private View contentContainer;
    private View btnStartGame;
    private TextView tvStartButton;
    private TextView tvGameStatus;
    private ImageView ivStatusIcon;
    private View btnSettings;
    private Button btnChangeIso;
    private TextView tvDriverStatus;
    private TextView tvSubtitleBadge;
    private TextView btnLanguage;
    private View chipGpuDriver;
    private View pillProfileBalanced;
    private View pillProfileQuality;
    private TextView tvProfileBalancedTitle, tvProfileBalancedSub;
    private TextView tvProfileQualityTitle, tvProfileQualitySub;
    private FrameLayout layoutLoading;
    private TextView tvLoadingText;
    private View fadeOverlay;
    private String mAppliedLanguage = LocaleHelper.LANG_AUTO;

    @Override
    protected void attachBaseContext(Context newBase) {
        super.attachBaseContext(LocaleHelper.wrap(newBase));
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // Edge-to-edge behind cutout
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

        hideSystemUi();
        checkStoragePermissions();
        initViews();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        updateUiState();
    }

    @Override
    public void onBackPressed() {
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
        if (GameConfigManager.checkAndRecoverTurnipCrash(this)) {
            new AlertDialog.Builder(this)
                .setTitle(R.string.boot_recovery_title)
                .setMessage(R.string.boot_recovery_message)
                .setPositiveButton(R.string.ok_btn, null)
                .show();
        }
        SharedPreferences errPrefs = getSharedPreferences(GameConfigManager.PREF_NAME, MODE_PRIVATE);
        String lastBootErr = errPrefs.getString(GameConfigManager.PREF_LAST_BOOT_ERROR, null);
        if (lastBootErr != null && !lastBootErr.isEmpty()) {
            errPrefs.edit().remove(GameConfigManager.PREF_LAST_BOOT_ERROR).apply();
            new AlertDialog.Builder(this)
                .setTitle(R.string.boot_recovery_title)
                .setMessage(lastBootErr)
                .setPositiveButton(R.string.ok_btn, null)
                .show();
        }

        updateUiState();

        if (fadeOverlay != null && fadeOverlay.getVisibility() == View.VISIBLE) {
            fadeOverlay.animate().cancel();
            fadeOverlay.setAlpha(0f);
            fadeOverlay.setVisibility(View.GONE);
        }
        if (btnStartGame != null) btnStartGame.setEnabled(true);
        if (btnSettings != null) btnSettings.setEnabled(true);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            hideSystemUi();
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
        btnStartGame = findViewById(R.id.btn_start_game);
        tvStartButton = findViewById(R.id.tv_start_button);
        tvGameStatus = findViewById(R.id.tv_game_status);
        ivStatusIcon = findViewById(R.id.iv_status_icon);
        btnSettings = findViewById(R.id.btn_settings);
        btnChangeIso = findViewById(R.id.btn_change_iso);
        chipGpuDriver = findViewById(R.id.chip_gpu_driver);
        tvDriverStatus = findViewById(R.id.tv_driver_status);
        tvSubtitleBadge = findViewById(R.id.tv_subtitle_badge);
        btnLanguage = findViewById(R.id.btn_language);
        pillProfileBalanced = findViewById(R.id.pill_profile_balanced);
        pillProfileQuality = findViewById(R.id.pill_profile_quality);
        tvProfileBalancedTitle = findViewById(R.id.tv_profile_balanced_title);
        tvProfileBalancedSub = findViewById(R.id.tv_profile_balanced_sub);
        tvProfileQualityTitle = findViewById(R.id.tv_profile_quality_title);
        tvProfileQualitySub = findViewById(R.id.tv_profile_quality_sub);
        layoutLoading = findViewById(R.id.layout_loading);
        tvLoadingText = findViewById(R.id.tv_loading_text);
        fadeOverlay = findViewById(R.id.fade_overlay);

        // Safe-area insets
        if (contentContainer != null) {
            ViewCompat.setOnApplyWindowInsetsListener(contentContainer, (v, windowInsets) -> {
                Insets insets = windowInsets.getInsets(
                    WindowInsetsCompat.Type.displayCutout() | WindowInsetsCompat.Type.systemBars()
                );
                int baseH = (int) (24 * getResources().getDisplayMetrics().density);
                int baseV = (int) (16 * getResources().getDisplayMetrics().density);
                v.setPadding(
                    Math.max(baseH, insets.left),
                    Math.max(baseV, insets.top),
                    Math.max(baseH, insets.right),
                    Math.max(baseV, insets.bottom)
                );
                return WindowInsetsCompat.CONSUMED;
            });
        }

        btnStartGame.setOnClickListener(v -> onStartGameClicked());

        btnSettings.setOnClickListener(v -> {
            Intent intent = new Intent(TitleActivity.this, SettingsActivity.class);
            startActivity(intent);
        });

        if (btnChangeIso != null) {
            btnChangeIso.setOnClickListener(v -> showGameSourceChooser());
        }

        if (chipGpuDriver != null) {
            chipGpuDriver.setOnClickListener(v -> {
                Intent intent = new Intent(TitleActivity.this, SettingsActivity.class);
                startActivity(intent);
            });
        }

        if (tvSubtitleBadge != null) {
            String versionName = "1.0.29";
            try {
                android.content.pm.PackageInfo pInfo = getPackageManager().getPackageInfo(getPackageName(), 0);
                if (pInfo != null && pInfo.versionName != null && !pInfo.versionName.isEmpty()) {
                    versionName = pInfo.versionName;
                }
            } catch (Exception ignored) {}
            tvSubtitleBadge.setText(getString(R.string.launcher_subtitle_badge, versionName));
        }

        if (btnLanguage != null) {
            btnLanguage.setText("🌐 " + LocaleHelper.getShortBadgeLabel(this));
            btnLanguage.setOnClickListener(v -> showLauncherLanguageDialog());
        }

        if (pillProfileBalanced != null) {
            pillProfileBalanced.setOnClickListener(v -> {
                GameConfigManager.applyPerfProfileDefaults(TitleActivity.this, 0);
                updateUiState();
            });
        }

        if (pillProfileQuality != null) {
            pillProfileQuality.setOnClickListener(v -> {
                GameConfigManager.applyPerfProfileDefaults(TitleActivity.this, 1);
                updateUiState();
            });
        }
    }

    private void updateUiState() {
        boolean sessionActive = MainActivity.isSessionActive();
        boolean gameReady = GameConfigManager.isGameInstalled(this);

        if (sessionActive) {
            tvStartButton.setText(R.string.btn_resume_game);
            tvGameStatus.setText(R.string.status_game_paused_in_bg);
            tvGameStatus.setTextColor(0xFF58A6FF);
            ivStatusIcon.setImageResource(R.drawable.ic_play);
            ivStatusIcon.setColorFilter(0xFF58A6FF);
            if (btnChangeIso != null) {
                btnChangeIso.setVisibility(View.GONE);
            }
        } else if (gameReady) {
            tvStartButton.setText(R.string.btn_start_game);
            tvGameStatus.setText(R.string.status_game_ready);
            tvGameStatus.setTextColor(0xFF7EE787);
            ivStatusIcon.setImageResource(R.drawable.ic_check);
            ivStatusIcon.setColorFilter(0xFF7EE787);
            if (btnChangeIso != null) {
                btnChangeIso.setVisibility(View.VISIBLE);
                btnChangeIso.setText(R.string.btn_change_reinstall_iso);
            }
        } else {
            tvStartButton.setText(R.string.btn_select_iso_start);
            tvGameStatus.setText(R.string.status_no_iso);
            tvGameStatus.setTextColor(0xFFFFA657);
            ivStatusIcon.setImageResource(R.drawable.ic_folder);
            ivStatusIcon.setColorFilter(0xFFFFA657);
            if (btnChangeIso != null) {
                btnChangeIso.setVisibility(View.GONE);
            }
        }

        boolean turnip = GameConfigManager.isTurnipEnabled(this);
        int activeProfile = GameConfigManager.getPerfProfileIdx(this);
        boolean isQuality = (activeProfile == 1);
        if (pillProfileBalanced != null) {
            pillProfileBalanced.setBackgroundResource(
                isQuality ? R.drawable.bg_profile_pill_idle : R.drawable.bg_profile_pill_selected);
        }
        if (pillProfileQuality != null) {
            pillProfileQuality.setBackgroundResource(
                isQuality ? R.drawable.bg_profile_pill_selected : R.drawable.bg_profile_pill_idle);
        }
        if (tvProfileBalancedTitle != null) {
            tvProfileBalancedTitle.setTextColor(isQuality ? 0xFFC4B5A0 : 0xFFF6E9D3);
        }
        if (tvProfileBalancedSub != null) {
            tvProfileBalancedSub.setTextColor(isQuality ? 0xFF9C8B76 : 0xFFD4A762);
        }
        if (tvProfileQualityTitle != null) {
            tvProfileQualityTitle.setTextColor(isQuality ? 0xFFF6E9D3 : 0xFFC4B5A0);
        }
        if (tvProfileQualitySub != null) {
            tvProfileQualitySub.setTextColor(isQuality ? 0xFFD4A762 : 0xFF9C8B76);
        }

        if (chipGpuDriver != null) {
            chipGpuDriver.setVisibility(View.VISIBLE);
            String driver = getString(turnip ? R.string.gpu_driver_turnip_short : R.string.gpu_driver_system_short);
            int edge = GamePerformance.outputShortEdge(GameConfigManager.getResolutionScaleIdx(this));
            String output = edge > 0 ? edge + "p" : getString(R.string.native_output);
            int targetFps = GamePerformance.nominalFpsForMode(GameConfigManager.getFpsLimitIdx(this));
            int sessionEdge = MainActivity.activeSessionEdge();
            String summary = getString(R.string.launch_config_summary, driver, output, targetFps);
            if (sessionEdge >= 0 && sessionEdge != edge) {
                String active = sessionEdge > 0 ? sessionEdge + "p" : getString(R.string.native_output);
                summary = getString(R.string.session_output_pending, active, output, targetFps);
            }
            tvDriverStatus.setText(summary);
            tvDriverStatus.setTextColor(turnip ? 0xFF7EE787 : 0xFFD4A762);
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

        launchGame(null);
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
                if (which == 0) {
                    launchFolderPicker();
                } else {
                    launchIsoPicker();
                }
            })
            .setNegativeButton(R.string.cancel_btn, null)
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
                    GameConfigManager.saveCustomGamePath(this, resolved);
                    updateUiState();
                    Toast.makeText(this, getString(R.string.folder_linked_success, resolved), Toast.LENGTH_LONG).show();
                } else {
                    Toast.makeText(this, R.string.folder_missing_xex, Toast.LENGTH_LONG).show();
                }
            } else {
                Toast.makeText(this, R.string.iso_selection_cancelled, Toast.LENGTH_SHORT).show();
            }
        }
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

                // If file is directly on disk
                if ("file".equalsIgnoreCase(uri.getScheme()) && uri.getPath() != null) {
                    String path = uri.getPath();
                    runOnUiThread(() -> {
                        if (layoutLoading != null) layoutLoading.setVisibility(View.GONE);
                        launchGame(path);
                    });
                    return;
                }

                // Instant ISO attachment via file descriptor detachment:
                // detachFd() hands the open Linux file descriptor to the process without closing it.
                // It remains accessible to the native engine via /proc/self/fd/<fd>, avoiding
                // copying 7.8 GB of data to disk and saving minutes of setup time and storage.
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
                    Log.w(TAG, "Unable to detach file descriptor for URI: " + e.getMessage() + "; falling back to cache copy");
                }

                // Fallback: Copy to cache dir
                File cacheTarget = new File(getCacheDir(), fileName);
                Log.i(TAG, "Copying ISO content URI to cache: " + cacheTarget.getAbsolutePath());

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
                    byte[] buffer = new byte[1024 * 1024]; // 1MB buffer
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
        if (btnStartGame != null) {
            btnStartGame.setEnabled(false);
        }
        if (btnSettings != null) {
            btnSettings.setEnabled(false);
        }

        boolean turnipRequested = GameConfigManager.isTurnipEnabled(this);
        GameConfigManager.markTurnipLaunchInProgress(this, turnipRequested);

        Intent intent = new Intent(TitleActivity.this, MainActivity.class);
        if (isoPath != null && !isoPath.isEmpty()) {
            intent.putExtra(GameConfigManager.EXTRA_ISO_PATH, isoPath);
        }
        startActivity(intent);
        overridePendingTransition(android.R.anim.fade_in, android.R.anim.fade_out);
    }

    private String getFileName(Uri uri) {
        String result = null;
        if (uri.getScheme() != null && uri.getScheme().equals("content")) {
            try (Cursor cursor = getContentResolver().query(uri, null, null, null, null)) {
                if (cursor != null && cursor.moveToFirst()) {
                    int index = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                    if (index >= 0) {
                        result = cursor.getString(index);
                    }
                }
            } catch (Exception ignored) {}
        }
        if (result == null) {
            result = uri.getPath();
            if (result != null) {
                int cut = result.lastIndexOf('/');
                if (cut != -1) {
                    result = result.substring(cut + 1);
                }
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
