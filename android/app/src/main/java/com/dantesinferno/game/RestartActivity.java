package com.dantesinferno.game;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

/**
 * Cleanly relaunches the application (or launches MainActivity directly) from an
 * isolated process (:restart).
 *
 * An Android process cannot exec itself or cleanly purge low-level native hooks
 * (such as AdrenoTools Turnip hooks, Vulkan driver states, or torn-down ReXGlue
 * globals) once loaded into memory. By running in :restart, this activity survives
 * main process termination, waits briefly for the old process to exit cleanly, and
 * launches either TitleActivity or MainActivity in a fresh process.
 */
public class RestartActivity extends Activity {

    private static final String TAG = "RestartActivity";
    private static final long RESTART_DELAY_MS = 650;
    public static final String EXTRA_LAUNCH_GAME = "EXTRA_LAUNCH_GAME";

    /**
     * Trigger an isolated process restart back to TitleActivity.
     */
    public static void restart(Context context) {
        launchRestartInternal(context, false, null);
    }

    /**
     * Trigger an isolated process restart and launch MainActivity directly in a clean PID.
     * Prevents dirty-PID auto-close crashes when relaunching the game after exiting to launcher (#18).
     */
    public static void restartAndLaunchGame(Context context, String isoPath) {
        launchRestartInternal(context, true, isoPath);
    }

    private static void launchRestartInternal(Context context, boolean launchGame, String isoPath) {
        if (context == null) return;
        try {
            Intent intent = new Intent(context, RestartActivity.class);
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            intent.putExtra(EXTRA_LAUNCH_GAME, launchGame);
            if (isoPath != null && !isoPath.isEmpty()) {
                intent.putExtra(GameConfigManager.EXTRA_ISO_PATH, isoPath);
            }
            context.startActivity(intent);
            if (context instanceof Activity) {
                ((Activity) context).finish();
            }
            Runtime.getRuntime().exit(0);
        } catch (Throwable t) {
            Log.e(TAG, "Failed to launch restart activity: " + t.getMessage(), t);
        }
    }

    @Override
    protected void attachBaseContext(Context newBase) {
        super.attachBaseContext(LocaleHelper.wrap(newBase));
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        final boolean launchGame = getIntent() != null && getIntent().getBooleanExtra(EXTRA_LAUNCH_GAME, false);
        final String isoPath = getIntent() != null
                ? getIntent().getStringExtra(GameConfigManager.EXTRA_ISO_PATH) : null;
        Log.i(TAG, "Isolated restart process initialized; relaunching "
                + (launchGame ? "MainActivity" : "TitleActivity") + " in " + RESTART_DELAY_MS + "ms");

        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            try {
                Intent intent = new Intent(this, launchGame ? MainActivity.class : TitleActivity.class);
                intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
                if (launchGame && isoPath != null && !isoPath.isEmpty()) {
                    intent.putExtra(GameConfigManager.EXTRA_ISO_PATH, isoPath);
                }
                startActivity(intent);
            } catch (Throwable t) {
                Log.e(TAG, "Failed to relaunch target activity: " + t.getMessage(), t);
            } finally {
                finish();
                Runtime.getRuntime().exit(0);
            }
        }, RESTART_DELAY_MS);
    }
}
