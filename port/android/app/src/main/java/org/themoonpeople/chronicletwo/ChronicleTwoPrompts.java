package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Rect;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.util.TypedValue;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.TextView;
import java.io.File;

/**
 * The app's own dialogs on the top screen: showing one without losing the game's fullscreen, and the "Enjoying the
 * app?" question. That question comes from the 5th launch on, at the title screen, never on a launch that showed the
 * update prompt, and never once play has started. A yes leads to Ko-fi or a GitHub star, a no to the problem report
 * form; either answer ends it, "Ask me later" waits 5 more launches. The counts live in the "feedback" SharedPreferences, never in
 * a save. The answer goes nowhere but beside the player's name online, which the question says (ChronicleTwoFlair).
 */
final class ChronicleTwoPrompts {
    private static final String TAG = "ChronicleTwo";
    private static final int FIRST_ASK = 5;    // launches before the first question
    private static final int ASK_AGAIN = 5;    // more launches after "Ask me later"
    private static final long DELAY_MS = 10000; // after start, so the update check has had its say
    private static final String KOFI = "https://ko-fi.com/sirtobycreations";
    private static final String GITHUB = "https://github.com/SirTobyGirl/Chronicle2-Dual-Screen";
    private static final String REPORT = GITHUB + "/issues/new/choose";

    /** Set when the update prompt showed this launch: one question per launch is enough. */
    static volatile boolean updateAsked;
    /** Set when this launch followed a crash (ChronicleTwoCrashReport): no time to ask whether they enjoy it. */
    static volatile boolean afterCrash;

    private ChronicleTwoPrompts() {}

    /** Shows a dialog without bringing back the status or navigation bar over the game. */
    static void show(Activity activity, AlertDialog dialog) {
        Window window = dialog.getWindow();
        window.setFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE, WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
        // The bars are hidden, so nothing needs room for them. A dialog about as tall as the screen otherwise gains and
        // loses that room on every layout, and bounces up and down.
        window.setDecorFitsSystemWindows(false);
        window.getDecorView().setOnApplyWindowInsetsListener((view, insets) -> WindowInsets.CONSUMED);
        dialog.show();
        TextView message = dialog.findViewById(android.R.id.message);
        if (message != null) message.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        // Wide, and never taller than most of the screen: a long message scrolls inside.
        View decor = window.getDecorView();
        Rect screen = activity.getWindowManager().getCurrentWindowMetrics().getBounds();
        int width = screen.width() * 7 / 10;
        int tallest = screen.height() * 8 / 10;
        decor.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(screen.height() * 4, View.MeasureSpec.AT_MOST));
        window.setLayout(width, decor.getMeasuredHeight() > tallest ? tallest : WindowManager.LayoutParams.WRAP_CONTENT);
        WindowInsetsController bars = window.getInsetsController();
        if (bars != null) {
            bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            bars.hide(WindowInsets.Type.systemBars());
        }
        window.clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
    }

    /** Counts this launch and, when it is time, asks a little after start. Test launches (chronicle.args) don't count. */
    static void countLaunch(Activity activity, File runDir) {
        if (activity.getIntent().getStringExtra("chronicle.args") != null
                && !activity.getIntent().getBooleanExtra("chronicle.feedback", false)) {
            return;
        }
        SharedPreferences prefs = activity.getSharedPreferences("feedback", Activity.MODE_PRIVATE);
        if (prefs.getBoolean("done", false)) {
            answer(runDir, ChronicleTwoFlair.NONE); // answered, perhaps before there were thumbs: theirs to pick, none shown
            return;
        }
        int launches = prefs.getInt("launches", 0) + 1;
        prefs.edit().putInt("launches", launches).apply();
        if (launches < prefs.getInt("ask_at", FIRST_ASK)) return;
        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            if (activity.isFinishing() || updateAsked || afterCrash || !ChronicleTwoUpdater.beforePlay()) {
                Log.i(TAG, "feedback: not this launch");
                return;
            }
            ask(activity, runDir, prefs, launches);
        }, DELAY_MS);
    }

    private static AlertDialog.Builder builder(Activity activity) {
        return new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert);
    }

    private static void ask(Activity activity, File runDir, SharedPreferences prefs, int launches) {
        Log.i(TAG, "feedback: asking at launch " + launches);
        show(activity, builder(activity)
                .setTitle("Enjoying Dark Chronicle DS?")
                .setMessage(BuildConfig.HUB_URL.isEmpty() ? "You've played a few times now, and your answer helps the project."
                        : "Your answer puts a thumbs up or down beside your name online, where other players see it. "
                                + "You can change or hide it in Settings, Online, on the bottom screen.")
                .setPositiveButton("Yes, I am", (d, w) -> {
                    done(prefs);
                    answer(runDir, ChronicleTwoFlair.THUMBS_UP);
                    thanks(activity);
                })
                .setNegativeButton("Not really", (d, w) -> {
                    done(prefs);
                    answer(runDir, ChronicleTwoFlair.THUMBS_DOWN);
                    sorry(activity);
                })
                .setNeutralButton("Ask me later", (d, w) -> prefs.edit().putInt("ask_at", launches + ASK_AGAIN).apply())
                .setCancelable(false)
                .create());
    }

    private static void thanks(Activity activity) {
        show(activity, builder(activity)
                .setTitle("Thank you!")
                .setMessage("Dark Chronicle DS is a free fan project, built on the ChronicleTwo decompilation with help from AI. "
                        + "If you'd like to help it keep going, "
                        + "you can support it on Ko-fi, or star it on GitHub so more Thor owners find it.")
                .setPositiveButton("Support on Ko-fi", (d, w) -> open(activity, KOFI))
                .setNeutralButton("Star on GitHub", (d, w) -> open(activity, GITHUB))
                .setNegativeButton("No thanks", null)
                .create());
    }

    private static void sorry(Activity activity) {
        show(activity, builder(activity)
                .setTitle("Sorry to hear that")
                .setMessage("Telling us what went wrong is the best way to get it fixed. The report form on GitHub asks "
                        + "a few short questions.")
                .setPositiveButton("Report a problem", (d, w) -> open(activity, REPORT))
                .setNegativeButton("No thanks", null)
                .create());
    }

    /** Either answer earns both thumbs, so that a player can change their mind. */
    private static void answer(File runDir, int thumb) {
        ChronicleTwoFlair.earn(runDir, thumb, ChronicleTwoFlair.THUMBS_UP, ChronicleTwoFlair.THUMBS_DOWN);
    }

    private static void done(SharedPreferences prefs) {
        prefs.edit().putBoolean("done", true).apply();
    }

    private static void open(Activity activity, String url) {
        try {
            activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (RuntimeException e) {
            Log.w(TAG, "feedback: no browser for " + url);
        }
    }
}
