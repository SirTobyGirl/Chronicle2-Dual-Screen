package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.WindowManager;

/**
 * The app's own dialogs on the top screen: showing one without losing the game's fullscreen, and the "Enjoying the
 * app?" question. That question comes from the 5th launch on, at the title screen, never on a launch that showed the
 * update prompt, and never once play has started. A yes leads to Ko-fi or a GitHub star, a no to the problem report
 * form; either answer ends it, "Ask me later" waits 5 more launches. Nothing is sent anywhere: the counts live in the
 * "feedback" SharedPreferences, never in a save.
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
        dialog.getWindow().setFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE, WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
        dialog.show();
        dialog.getWindow().getDecorView().setSystemUiVisibility(activity.getWindow().getDecorView().getSystemUiVisibility());
        dialog.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
    }

    /** Counts this launch and, when it is time, asks a little after start. Test launches (chronicle.args) don't count. */
    static void countLaunch(Activity activity) {
        if (activity.getIntent().getStringExtra("chronicle.args") != null
                && !activity.getIntent().getBooleanExtra("chronicle.feedback", false)) {
            return;
        }
        SharedPreferences prefs = activity.getSharedPreferences("feedback", Activity.MODE_PRIVATE);
        if (prefs.getBoolean("done", false)) return;
        int launches = prefs.getInt("launches", 0) + 1;
        prefs.edit().putInt("launches", launches).apply();
        if (launches < prefs.getInt("ask_at", FIRST_ASK)) return;
        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            if (activity.isFinishing() || updateAsked || afterCrash || !ChronicleTwoUpdater.beforePlay()) {
                Log.i(TAG, "feedback: not this launch");
                return;
            }
            ask(activity, prefs, launches);
        }, DELAY_MS);
    }

    private static AlertDialog.Builder builder(Activity activity) {
        return new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert);
    }

    private static void ask(Activity activity, SharedPreferences prefs, int launches) {
        Log.i(TAG, "feedback: asking at launch " + launches);
        show(activity, builder(activity)
                .setTitle("Enjoying Dark Chronicle DS?")
                .setMessage("You've played a few times now, and your answer helps the project.")
                .setPositiveButton("Yes, I am", (d, w) -> {
                    done(prefs);
                    thanks(activity);
                })
                .setNegativeButton("Not really", (d, w) -> {
                    done(prefs);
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
