package com.vmacro.app;

import android.accessibilityservice.AccessibilityService;
import android.accessibilityservice.GestureDescription;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.TextView;

public class VmacroAccessibilityService extends AccessibilityService {
    private static final String PREFS = "vmacro_settings";
    private static final String KEY_ENABLED = "enabled";
    private static final String KEY_RADIUS = "radius_dp";
    private static final String KEY_ZONE_X = "zone_x";
    private static final String KEY_ZONE_Y = "zone_y";
    private static final String KEY_ZONE_EXISTS = "zone_exists";
    private static final String KEY_TOGGLE_X = "toggle_x";
    private static final String KEY_TOGGLE_Y = "toggle_y";

    private WindowManager windowManager;
    private WindowManager.LayoutParams zoneParams;
    private WindowManager.LayoutParams toggleParams;
    private TextView confirmView;
    private TextView toggleView;
    private ZoneView zoneView;
    private boolean placing;
    private boolean enabled = true;
    private boolean receiverRegistered;

    private final BroadcastReceiver receiver = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            String action = intent.getAction();
            if (VmacroActions.CREATE_ZONE.equals(action)) {
                createZone();
            } else if (VmacroActions.REMOVE_ZONE.equals(action)) {
                removeZone();
            } else if (VmacroActions.SET_ENABLED.equals(action)) {
                enabled = intent.getBooleanExtra(VmacroActions.EXTRA_ENABLED, true);
                updateZoneTouchability();
                updateToggleLabel();
                if (zoneView != null) zoneView.invalidate();
            } else if (VmacroActions.SET_RADIUS.equals(action)) {
                int radius = intent.getIntExtra(VmacroActions.EXTRA_RADIUS, 56);
                getSharedPreferences(PREFS, MODE_PRIVATE).edit().putInt(KEY_RADIUS, radius).apply();
                if (zoneView != null) createZone();
            }
        }
    };

    @Override protected void onServiceConnected() {
        super.onServiceConnected();
        windowManager = (WindowManager) getSystemService(WINDOW_SERVICE);
        enabled = getSharedPreferences(PREFS, MODE_PRIVATE).getBoolean(KEY_ENABLED, true);
        registerCommandReceiver();
        showToggle();
        if (getSharedPreferences(PREFS, MODE_PRIVATE).getBoolean(KEY_ZONE_EXISTS, false)) restoreZone();
    }

    private void registerCommandReceiver() {
        IntentFilter filter = new IntentFilter();
        filter.addAction(VmacroActions.CREATE_ZONE);
        filter.addAction(VmacroActions.REMOVE_ZONE);
        filter.addAction(VmacroActions.SET_ENABLED);
        filter.addAction(VmacroActions.SET_RADIUS);
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(receiver, filter, Context.RECEIVER_NOT_EXPORTED);
        else registerReceiver(receiver, filter);
        receiverRegistered = true;
    }

    private void showToggle() {
        if (toggleView != null || windowManager == null) return;
        toggleView = new TextView(this);
        toggleView.setTextSize(15);
        toggleView.setTextColor(Color.WHITE);
        toggleView.setGravity(Gravity.CENTER);
        toggleView.setElevation(dp(8));
        toggleView.setBackground(circleBackground(Color.rgb(47, 91, 190)));
        toggleParams = makeParams(dp(54), dp(54));
        toggleParams.gravity = Gravity.TOP | Gravity.RIGHT;
        toggleParams.x = getSharedPreferences(PREFS, MODE_PRIVATE).getInt(KEY_TOGGLE_X, dp(12));
        toggleParams.y = getSharedPreferences(PREFS, MODE_PRIVATE).getInt(KEY_TOGGLE_Y, dp(130));
        toggleView.setOnTouchListener(new View.OnTouchListener() {
            private float downRawX;
            private float downRawY;
            private int startX;
            private int startY;
            private boolean dragging;

            @Override public boolean onTouch(View view, MotionEvent event) {
                switch (event.getActionMasked()) {
                    case MotionEvent.ACTION_DOWN:
                        downRawX = event.getRawX();
                        downRawY = event.getRawY();
                        startX = toggleParams.x;
                        startY = toggleParams.y;
                        dragging = false;
                        return true;
                    case MotionEvent.ACTION_MOVE:
                        float dx = event.getRawX() - downRawX;
                        float dy = event.getRawY() - downRawY;
                        if (!dragging && Math.hypot(dx, dy) > dp(8)) dragging = true;
                        if (dragging) {
                            int maxX = Math.max(0, getResources().getDisplayMetrics().widthPixels - dp(54));
                            int maxY = Math.max(0, getResources().getDisplayMetrics().heightPixels - dp(54));
                            toggleParams.x = Math.max(0, Math.min(maxX, startX - Math.round(dx)));
                            toggleParams.y = Math.max(0, Math.min(maxY, startY + Math.round(dy)));
                            try { windowManager.updateViewLayout(toggleView, toggleParams); } catch (Exception ignored) { }
                        }
                        return true;
                    case MotionEvent.ACTION_UP:
                        if (dragging) {
                            getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                                    .putInt(KEY_TOGGLE_X, toggleParams.x)
                                    .putInt(KEY_TOGGLE_Y, toggleParams.y)
                                    .apply();
                        } else {
                            enabled = !enabled;
                            getSharedPreferences(PREFS, MODE_PRIVATE).edit().putBoolean(KEY_ENABLED, enabled).apply();
                            updateZoneTouchability();
                            updateToggleLabel();
                            if (zoneView != null) zoneView.invalidate();
                        }
                        return true;
                    case MotionEvent.ACTION_CANCEL:
                        return true;
                }
                return true;
            }
        });
        try {
            windowManager.addView(toggleView, toggleParams);
            updateToggleLabel();
        } catch (Exception ignored) {
            toggleView = null;
            toggleParams = null;
        }
    }

    private void updateToggleLabel() {
        if (toggleView == null) return;
        toggleView.setText(enabled ? "2×\nON" : "2×\nOFF");
        toggleView.setBackground(circleBackground(enabled ? Color.rgb(47, 91, 190) : Color.rgb(95, 101, 114)));
    }

    private void createZone() {
        if (windowManager == null) return;
        removeZoneViews();
        placing = true;
        int diameter = dp(getSharedPreferences(PREFS, MODE_PRIVATE).getInt(KEY_RADIUS, 56) * 2);
        zoneView = new ZoneView(this);
        zoneParams = makeParams(diameter, diameter);
        zoneParams.gravity = Gravity.TOP | Gravity.LEFT;
        int screenW = getResources().getDisplayMetrics().widthPixels;
        int screenH = getResources().getDisplayMetrics().heightPixels;
        zoneParams.x = Math.max(0, (screenW - diameter) / 2);
        zoneParams.y = Math.max(dp(80), (screenH - diameter) / 2);
        try {
            windowManager.addView(zoneView, zoneParams);
            showConfirmButton();
        } catch (Exception e) {
            zoneView = null;
        }
    }

    private void restoreZone() {
        if (windowManager == null) return;
        int diameter = dp(getSharedPreferences(PREFS, MODE_PRIVATE).getInt(KEY_RADIUS, 56) * 2);
        zoneView = new ZoneView(this);
        zoneParams = makeParams(diameter, diameter);
        zoneParams.gravity = Gravity.TOP | Gravity.LEFT;
        zoneParams.x = getSharedPreferences(PREFS, MODE_PRIVATE).getInt(KEY_ZONE_X, dp(100));
        zoneParams.y = getSharedPreferences(PREFS, MODE_PRIVATE).getInt(KEY_ZONE_Y, dp(240));
        placing = false;
        try {
            windowManager.addView(zoneView, zoneParams);
            updateZoneTouchability();
        } catch (Exception e) {
            zoneView = null;
        }
    }

    private void showConfirmButton() {
        confirmView = new TextView(this);
        confirmView.setText("✓");
        confirmView.setTextSize(28);
        confirmView.setTextColor(Color.WHITE);
        confirmView.setGravity(Gravity.CENTER);
        confirmView.setBackground(circleBackground(Color.rgb(39, 170, 105)));
        confirmView.setElevation(dp(10));
        confirmView.setOnClickListener(v -> {
            placing = false;
            getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                    .putBoolean(KEY_ZONE_EXISTS, true)
                    .putInt(KEY_ZONE_X, zoneParams.x)
                    .putInt(KEY_ZONE_Y, zoneParams.y)
                    .apply();
            try { if (confirmView != null) windowManager.removeView(confirmView); } catch (Exception ignored) { }
            confirmView = null;
            updateZoneTouchability();
            if (zoneView != null) zoneView.invalidate();
        });
        WindowManager.LayoutParams p = makeParams(dp(56), dp(56));
        p.gravity = Gravity.TOP | Gravity.CENTER_HORIZONTAL;
        p.y = dp(24);
        try { windowManager.addView(confirmView, p); }
        catch (Exception ignored) { confirmView = null; }
    }

    private void removeZone() {
        getSharedPreferences(PREFS, MODE_PRIVATE).edit().putBoolean(KEY_ZONE_EXISTS, false).apply();
        removeZoneViews();
    }

    private void removeZoneViews() {
        if (zoneView != null) {
            try { windowManager.removeView(zoneView); } catch (Exception ignored) { }
            zoneView = null;
        }
        if (confirmView != null) {
            try { windowManager.removeView(confirmView); } catch (Exception ignored) { }
            confirmView = null;
        }
        zoneParams = null;
    }

    private void updateZoneTouchability() {
        if (zoneView == null || zoneParams == null || placing) return;
        zoneParams.flags = WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN;
        if (!enabled) zoneParams.flags |= WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE;
        try { windowManager.updateViewLayout(zoneView, zoneParams); } catch (Exception ignored) { }
    }

    private void setZoneTemporarilyTouchable(boolean touchable) {
        if (zoneView == null || zoneParams == null) return;
        zoneParams.flags = WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN;
        if (!touchable || !enabled) zoneParams.flags |= WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE;
        try { windowManager.updateViewLayout(zoneView, zoneParams); } catch (Exception ignored) { }
    }

    private GestureDescription createTapGesture(float x, float y) {
        Path path = new Path();
        path.moveTo(x, y);
        GestureDescription.Builder builder = new GestureDescription.Builder();
        builder.addStroke(new GestureDescription.StrokeDescription(path, 0, 75));
        return builder.build();
    }

    private void dispatchDoubleTap(float x, float y) {
        setZoneTemporarilyTouchable(false);
        boolean accepted = false;
        try {
            accepted = dispatchGesture(createTapGesture(x, y), new GestureResultCallback() {
                @Override public void onCompleted(GestureDescription gestureDescription) {
                    boolean secondAccepted = dispatchGesture(createTapGesture(x, y), new GestureResultCallback() {
                        @Override public void onCompleted(GestureDescription secondGesture) {
                            setZoneTemporarilyTouchable(true);
                        }
                        @Override public void onCancelled(GestureDescription secondGesture) {
                            setZoneTemporarilyTouchable(true);
                        }
                    }, null);
                    if (!secondAccepted) setZoneTemporarilyTouchable(true);
                }
                @Override public void onCancelled(GestureDescription gestureDescription) {
                    setZoneTemporarilyTouchable(true);
                }
            }, null);
        } catch (Exception ignored) { }
        if (!accepted) setZoneTemporarilyTouchable(true);
    }

    private void dispatchSingleTap(float x, float y) {
        Path path = new Path();
        path.moveTo(x, y);
        GestureDescription.Builder builder = new GestureDescription.Builder();
        builder.addStroke(new GestureDescription.StrokeDescription(path, 0, 55));
        dispatchOverlayGesture(builder.build());
    }

    private void dispatchForwardedPath(Path path, long durationMs) {
        GestureDescription.Builder builder = new GestureDescription.Builder();
        long safeDuration = Math.max(50, Math.min(1500, durationMs));
        builder.addStroke(new GestureDescription.StrokeDescription(path, 0, safeDuration));
        dispatchOverlayGesture(builder.build());
    }

    private void dispatchOverlayGesture(GestureDescription gesture) {
        setZoneTemporarilyTouchable(false);
        boolean accepted = false;
        try {
            accepted = dispatchGesture(gesture, new GestureResultCallback() {
                @Override public void onCompleted(GestureDescription gestureDescription) { setZoneTemporarilyTouchable(true); }
                @Override public void onCancelled(GestureDescription gestureDescription) { setZoneTemporarilyTouchable(true); }
            }, null);
        } catch (Exception ignored) { }
        if (!accepted) setZoneTemporarilyTouchable(true);
    }

    private WindowManager.LayoutParams makeParams(int width, int height) {
        WindowManager.LayoutParams p = new WindowManager.LayoutParams(
                width, height,
                WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                PixelFormat.TRANSLUCENT);
        p.gravity = Gravity.TOP | Gravity.LEFT;
        return p;
    }

    private GradientDrawable circleBackground(int color) {
        GradientDrawable d = new GradientDrawable();
        d.setShape(GradientDrawable.OVAL);
        d.setColor(color);
        d.setStroke(dp(1), Color.argb(80, 255, 255, 255));
        return d;
    }

    private int dp(float value) { return Math.round(value * getResources().getDisplayMetrics().density); }

    private final class ZoneView extends View {
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        private float startRawX, startRawY;
        private int startWindowX, startWindowY;
        private float downRawX, downRawY;
        private long downTime;
        private boolean moved;
        private final Path motionPath = new Path();
        private boolean multiTouch;

        ZoneView(Context context) {
            super(context);
            setLayerType(View.LAYER_TYPE_SOFTWARE, null);
        }

        @Override protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            float cx = getWidth() / 2f;
            float cy = getHeight() / 2f;
            float radius = Math.min(cx, cy) - dp(3);
            fill.setStyle(Paint.Style.FILL);
            fill.setColor(placing ? Color.argb(65, 75, 135, 255) : (enabled ? Color.argb(42, 63, 135, 255) : Color.argb(30, 150, 150, 150)));
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeWidth(dp(3));
            stroke.setColor(placing ? Color.rgb(105, 166, 255) : (enabled ? Color.rgb(76, 144, 255) : Color.GRAY));
            canvas.drawCircle(cx, cy, radius, fill);
            canvas.drawCircle(cx, cy, radius, stroke);
            if (placing) {
                Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
                p.setColor(Color.WHITE);
                p.setTextSize(dp(12));
                p.setTextAlign(Paint.Align.CENTER);
                canvas.drawText("ПЕРЕМЕСТИ", cx, cy + dp(4), p);
            }
        }

        @Override public boolean onTouchEvent(MotionEvent event) {
            if (placing) {
                switch (event.getActionMasked()) {
                    case MotionEvent.ACTION_DOWN:
                        startRawX = event.getRawX();
                        startRawY = event.getRawY();
                        startWindowX = zoneParams.x;
                        startWindowY = zoneParams.y;
                        return true;
                    case MotionEvent.ACTION_MOVE:
                        zoneParams.x = Math.max(0, startWindowX + Math.round(event.getRawX() - startRawX));
                        zoneParams.y = Math.max(0, startWindowY + Math.round(event.getRawY() - startRawY));
                        try { windowManager.updateViewLayout(this, zoneParams); } catch (Exception ignored) { }
                        return true;
                    case MotionEvent.ACTION_UP:
                    case MotionEvent.ACTION_CANCEL:
                        return true;
                }
                return true;
            }

            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    downRawX = event.getRawX();
                    downRawY = event.getRawY();
                    downTime = SystemClock.uptimeMillis();
                    moved = false;
                    multiTouch = false;
                    motionPath.reset();
                    motionPath.moveTo(downRawX, downRawY);
                    return true;
                case MotionEvent.ACTION_POINTER_DOWN:
                    // Do not inject a synthetic gesture while another finger is down:
                    // Android dispatchGesture() would cancel the active game gesture.
                    multiTouch = true;
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (multiTouch) return true;
                    if (Math.hypot(event.getRawX() - downRawX, event.getRawY() - downRawY) > dp(18)) moved = true;
                    motionPath.lineTo(event.getRawX(), event.getRawY());
                    return true;
                case MotionEvent.ACTION_UP:
                    if (multiTouch) {
                        multiTouch = false;
                        return true;
                    }
                    float dx = event.getRawX() - downRawX;
                    float dy = event.getRawY() - downRawY;
                    boolean insideCircle = Math.hypot(event.getX() - getWidth() / 2f, event.getY() - getHeight() / 2f)
                            <= Math.min(getWidth(), getHeight()) / 2f - dp(6);
                    long duration = SystemClock.uptimeMillis() - downTime;
                    motionPath.lineTo(event.getRawX(), event.getRawY());
                    if (Math.hypot(dx, dy) <= dp(18) && duration < 450) {
                        if (insideCircle && enabled) dispatchDoubleTap(event.getRawX(), event.getRawY());
                        else dispatchSingleTap(event.getRawX(), event.getRawY());
                    } else {
                        dispatchForwardedPath(motionPath, duration);
                    }
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    multiTouch = false;
                    motionPath.reset();
                    return true;
            }
            return true;
        }
    }

    @Override public void onAccessibilityEvent(android.view.accessibility.AccessibilityEvent event) { }
    @Override public void onInterrupt() { }

    @Override public void onDestroy() {
        if (receiverRegistered) {
            try { unregisterReceiver(receiver); } catch (Exception ignored) { }
            receiverRegistered = false;
        }
        if (windowManager != null) {
            removeZoneViews();
            if (toggleView != null) {
                try { windowManager.removeView(toggleView); } catch (Exception ignored) { }
                toggleView = null;
            }
        }
        super.onDestroy();
    }
}
