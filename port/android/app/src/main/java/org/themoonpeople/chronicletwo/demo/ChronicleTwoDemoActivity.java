package org.themoonpeople.chronicletwo.demo;

import android.app.Activity;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.WindowManager;
import org.themoonpeople.chronicletwo.ChronicleTwoSetupStatus;

/**
 * The install demo (docs/INSTALL_DEMO.md): something to play while the disc is converted. Opened from the setup screen, which it goes
 * back to. The setup is a service of its own, so nothing here can hold it up; this only shows how far it is.
 */
public final class ChronicleTwoDemoActivity extends Activity {
    private final Handler ticks = new Handler(Looper.getMainLooper());
    private DemoView game;
    private DemoLower lower;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        game = new DemoView(this);
        setContentView(game);
        // Before the first picture, so that it is the right one.
        ChronicleTwoSetupStatus.read((part, text, done) -> game.setup(part, text, done, ChronicleTwoSetupStatus.logged(), ChronicleTwoSetupStatus.seconds(),
                    ChronicleTwoSetupStatus::line));
        androidx.core.view.WindowCompat.setDecorFitsSystemWindows(getWindow(), false);
        fullscreen();
    }

    private void fullscreen() {
        androidx.core.view.WindowInsetsControllerCompat bars = androidx.core.view.WindowCompat.getInsetsController(getWindow(), getWindow().getDecorView());
        bars.setSystemBarsBehavior(androidx.core.view.WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        bars.hide(androidx.core.view.WindowInsetsCompat.Type.systemBars());
    }

    private final Runnable look = new Runnable() {
        @Override
        public void run() {
            if (ChronicleTwoSetupStatus.failed()) { // the setup screen says why, and lets the player choose again
                finish();
                return;
            }
            ChronicleTwoSetupStatus.read((part, text, done) -> game.setup(part, text, done, ChronicleTwoSetupStatus.logged(), ChronicleTwoSetupStatus.seconds(),
                    ChronicleTwoSetupStatus::line));
            if (lower != null) lower.refresh();
            ticks.postDelayed(this, 100);
        }
    };

    @Override
    protected void onResume() {
        super.onResume();
        fullscreen();
        game.onResume();
        game.requestFocus();
        lower = DemoLower.on(this, game);
        ticks.post(look);
    }

    @Override
    protected void onPause() {
        ticks.removeCallbacks(look);
        if (lower != null) lower.close();
        lower = null;
        game.onPause();
        super.onPause();
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) fullscreen();
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getKeyCode() == KeyEvent.KEYCODE_BUTTON_START) {
            if (event.getAction() == KeyEvent.ACTION_UP) finish();
            return true;
        }
        return game.key(event) || super.dispatchKeyEvent(event);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        return event.isFromSource(android.view.InputDevice.SOURCE_JOYSTICK) && game.sticks(event) || super.dispatchGenericMotionEvent(event);
    }
}
