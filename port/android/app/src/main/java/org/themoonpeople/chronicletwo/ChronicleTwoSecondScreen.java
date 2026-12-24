package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.app.Presentation;
import android.content.Context;
import android.graphics.Color;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Display;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.FrameLayout;

/**
 * The second display of a dual-screen handheld (the AYN Thor's lower screen). While the activity is in the
 * foreground a Presentation with one SurfaceView sits on it and its surface goes to the renderer, which draws there
 * beside the game's own window. Displays that come and go are followed. Ported from Chronicle-Dual-Screen.
 */
final class ChronicleTwoSecondScreen implements DisplayManager.DisplayListener, SurfaceHolder.Callback {
    private static final String TAG = "ChronicleTwoScreen2";

    private final Activity activity;
    private final DisplayManager displays;
    private Presentation presentation;
    private int displayId = -1;
    private boolean running;

    ChronicleTwoSecondScreen(Activity activity) {
        this.activity = activity;
        this.displays = (DisplayManager) activity.getSystemService(Context.DISPLAY_SERVICE);
    }

    /** Foreground: watch the displays and put the presentation on the second one if there is one. */
    void start() {
        if (running) return;
        running = true;
        displays.registerDisplayListener(this, null);
        refresh();
    }

    /** Background: take the presentation down (which tells the renderer to let go of the surface). */
    void stop() {
        if (!running) return;
        running = false;
        displays.unregisterDisplayListener(this);
        dismiss();
    }

    private Display pick() {
        int own = activity.getDisplay() != null ? activity.getDisplay().getDisplayId() : Display.DEFAULT_DISPLAY;
        for (Display display : displays.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)) {
            if (display.getDisplayId() != own && display.getDisplayId() != Display.DEFAULT_DISPLAY) return display;
        }
        for (Display display : displays.getDisplays()) {
            if (display.getDisplayId() != own && display.getDisplayId() != Display.DEFAULT_DISPLAY
                    && display.getState() != Display.STATE_OFF) return display;
        }
        return null;
    }

    private void refresh() {
        activity.runOnUiThread(() -> {
            if (!running) return;
            Display display = pick();
            if (display == null) {
                dismiss();
            } else if (presentation == null || displayId != display.getDisplayId()) {
                dismiss();
                show(display);
            }
        });
    }

    private void show(Display display) {
        Log.i(TAG, "second display " + display.getDisplayId() + " " + display.getName() + " "
                + display.getMode().getPhysicalWidth() + "x" + display.getMode().getPhysicalHeight());
        try {
            presentation = new Presentation(activity, display) {
                @Override
                protected void onCreate(Bundle state) {
                    super.onCreate(state);
                    // Never take key focus: a focusable window here would take the controller away from the game's
                    // own window whenever the lower screen is touched (CLAUDE.md constraint 5).
                    getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                            | WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL);
                    final boolean[] pinchState = new boolean[1];
                    SurfaceView view = new SurfaceView(getContext());
                    view.setOnTouchListener((v, event) -> {
                        // One finger drives the panel. The window is not focusable, so this never moves the game's input.
                        int action = event.getActionMasked();
                        // Two fingers pinch (zoom) and drag (move) the map: 10 distance apart, 11 midpoint, 12 lifted.
                        if (action == MotionEvent.ACTION_POINTER_DOWN && event.getPointerCount() == 2) {
                            ChronicleTwoActivity.nativeSecondTouch(MotionEvent.ACTION_CANCEL, event.getX(0), event.getY(0), v.getWidth(), v.getHeight());
                            pinchState[0] = true;
                        }
                        if (pinchState[0]) {
                            if (event.getPointerCount() >= 2 && (action == MotionEvent.ACTION_MOVE || action == MotionEvent.ACTION_POINTER_DOWN)) {
                                float dx = event.getX(0) - event.getX(1);
                                float dy = event.getY(0) - event.getY(1);
                                ChronicleTwoActivity.nativeSecondTouch(10, (float) Math.hypot(dx, dy), 0, v.getWidth(), v.getHeight());
                                ChronicleTwoActivity.nativeSecondTouch(11, (event.getX(0) + event.getX(1)) / 2, (event.getY(0) + event.getY(1)) / 2,
                                        v.getWidth(), v.getHeight());
                            } else if (action == MotionEvent.ACTION_POINTER_UP || action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
                                ChronicleTwoActivity.nativeSecondTouch(12, 0, 0, v.getWidth(), v.getHeight());
                                if (action != MotionEvent.ACTION_POINTER_UP) {
                                    pinchState[0] = false;
                                }
                            }
                            return true; // the fingers belong to the pinch until all are up
                        }
                        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_UP
                                || action == MotionEvent.ACTION_MOVE || action == MotionEvent.ACTION_CANCEL) {
                            ChronicleTwoActivity.nativeSecondTouch(action, event.getX(), event.getY(), v.getWidth(), v.getHeight());
                        }
                        return true;
                    });
                    view.getHolder().addCallback(ChronicleTwoSecondScreen.this);
                    FrameLayout root = new FrameLayout(getContext());
                    root.setBackgroundColor(Color.BLACK);
                    root.addView(view, new FrameLayout.LayoutParams(-1, -1));
                    setContentView(root, new ViewGroup.LayoutParams(-1, -1));
                }
            };
            displayId = display.getDisplayId();
            ChronicleTwoActivity.nativeSecondShare(share(display));
            presentation.show();
        } catch (RuntimeException failed) {
            // A display that refuses a presentation (it went away, or is not one): carry on with one screen.
            Log.w(TAG, "no presentation on display " + display.getDisplayId(), failed);
            presentation = null;
            displayId = -1;
        }
    }

    /** The two screens' widths as the displays state their pixels per inch, or 0 when that cannot be right. */
    private float share(Display lower) {
        DisplayMetrics top = new DisplayMetrics();
        DisplayMetrics bottom = new DisplayMetrics();
        Display own = activity.getDisplay();
        if (own == null) return 0;
        own.getRealMetrics(top);
        lower.getRealMetrics(bottom);
        if (top.xdpi < 150 || top.xdpi > 700 || bottom.xdpi < 150 || bottom.xdpi > 700) return 0;
        float topInches = top.widthPixels / top.xdpi;
        float bottomInches = bottom.widthPixels / bottom.xdpi;
        // Two handheld screens, not a television or a made-up density.
        if (topInches < 3 || topInches > 9 || bottomInches < 2 || bottomInches > topInches) return 0;
        return bottomInches / topInches;
    }

    private void dismiss() {
        if (presentation != null) {
            presentation.dismiss(); // the surface's destroy callback tells the renderer
            presentation = null;
            displayId = -1;
        }
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        ChronicleTwoActivity.nativeSecondSurface(holder.getSurface());
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        Log.i(TAG, "surface " + width + "x" + height);
        ChronicleTwoActivity.nativeSecondSurface(holder.getSurface());
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        ChronicleTwoActivity.nativeSecondSurface(null);
    }

    @Override public void onDisplayAdded(int id) { refresh(); }
    @Override public void onDisplayRemoved(int id) { refresh(); }
    @Override public void onDisplayChanged(int id) { if (id == displayId) refresh(); }
}
