package com.dantesinferno.game;

import android.os.Handler;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import org.libsdl.app.SDLControllerManager;

// Only the front-end list is interactive here. The game owns navigation,
// dialogs, the save picker, and enabled/hidden state for each item.
final class FrontMenuTouch {
    private final View view;
    private final Handler handler;
    private final int slop;
    private long stamp, since, cooldown;
    private float startX, startY;
    private int row = -1;
    private boolean tracking, pulsing, boxed;

    FrontMenuTouch(View host, Handler handler) {
        this.view = host;
        this.handler = handler;
        this.slop = ViewConfiguration.get(host.getContext()).getScaledTouchSlop();
    }

    static int hit(float x, float y, int width, int height, boolean boxed, long token) {
        int n = (int) (token & 15);
        if (n < 5 || n > 9 || width <= 0 || height <= 0) return -1;
        float w = boxed ? Math.min(width, height * 16f / 9f) : width;
        float h = boxed ? Math.min(height, width * 9f / 16f) : height;
        float u = (x - (width - w) * .5f) / w;
        float v = (y - (height - h) * .5f) * 720f / h;
        // Original menu artwork, measured relative to its own viewport.
        if (u < .105f || u > .51f) return -1;
        int position = Math.round((v - 331f) / 35f);
        if (Math.abs(v - 620f) <= 19f && Math.abs(u - .306f) <= .074f) {
            position = (int) ((token >> 13) & 15);
        } else if (position < 0 || position >= n || Math.abs(v - (331f + position * 35f)) > 16.5f) {
            return -1;
        }
        if (position >= n || (token & (16L << position)) == 0) return -1;
        return position;
    }

    private final Runnable release = this::stopPulse;

    private void stopPulse() {
        if (!pulsing) return;
        pulsing = false;
        handler.removeCallbacks(release);
        try {
            SDLControllerManager.onNativeHat(VirtualControllerLayout.VIRTUAL_DEVICE_ID, 0, 0, 0);
        } finally {
            MainActivity.nativeMenuRequest(0, -1);
        }
    }

    void cancel() {
        tracking = false;
        row = -1;
        stopPulse();
    }

    boolean handle(MotionEvent e, boolean allowed) {
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            tracking = false;
            if (!allowed || e.getPointerCount() != 1) return false;
            startX = e.getX();
            startY = e.getY();
            int w = view.getWidth(), h = view.getHeight();
            if (startX > .59f * w || startY < .32f * h) return false;
            try {
                stamp = MainActivity.nativeMenuSnapshot();
            } catch (UnsatisfiedLinkError unavailable) {
                return false;
            }
            if (stamp == 0) return false;
            boxed = !BootPolicy.fillsScreen(GameConfigManager.getAspectRatioIdx(view.getContext()));
            row = hit(startX, startY, w, h, boxed, stamp);
            if (row < 0) return false;
            since = e.getEventTime();
            tracking = true;
            if (since < cooldown || pulsing) row = -1;
            return true;
        }
        if (!tracking) return false;
        if (!allowed || action == MotionEvent.ACTION_CANCEL || e.getPointerCount() != 1 ||
                Math.abs(e.getX() - startX) > slop || Math.abs(e.getY() - startY) > slop ||
                e.getEventTime() - since > 550) row = -1;
        if (action == MotionEvent.ACTION_CANCEL || action == MotionEvent.ACTION_UP) {
            tracking = false;
            if (row >= 0 && hit(e.getX(), e.getY(), view.getWidth(), view.getHeight(), boxed, stamp) == row
                    && MainActivity.nativeMenuRequest(stamp, row)) {
                pulsing = true;
                cooldown = SystemClock.uptimeMillis() + 380;
                // No global A or START press. This pulse can only become a
                // selection while the original screen and row still match.
                SDLControllerManager.onNativeHat(VirtualControllerLayout.VIRTUAL_DEVICE_ID, 0, 0, 1);
                handler.postDelayed(release, 75);
            }
        }
        return true;
    }
}

