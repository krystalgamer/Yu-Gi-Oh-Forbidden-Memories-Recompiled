package org.yfmredecomp.game;

import android.app.Activity;
import android.graphics.Color;
import android.os.Build;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;

/**
 * The system bars' backgrounds, transparent (Android_ClearSystemBars,
 * src/pc/platform/android.c; issue #466).
 *
 * The game hides the status and navigation bars (SDL's immersive
 * fullscreen), but the activity's theme, Theme.NoTitleBar.Fullscreen
 * (package_android.py), makes the window paint the status bar's background
 * itself (FORCE_DRAW_STATUS_BAR_BACKGROUND), in the theme's black. Where a
 * device keeps the status bar's inset while the bar is hidden (an AYN Thor,
 * Android 13), that is an opaque strip over the top 55 px of the picture,
 * and over the menu bar drawn there. Drawn by the window itself and
 * transparent, the backgrounds leave the picture showing; a device without
 * the inset shows no difference.
 *
 * Once, after SDL made the window: SDL's later window style changes add and
 * clear the fullscreen flags only, and leave the colours alone.
 *
 * And the border Android 8 and up draws round the view that has the focus
 * once a key of a keyboard or of a controller's directions comes: here that
 * view is the whole game, and the border stayed over the picture's edges.
 */
public final class SystemBars {
    private SystemBars() {
    }

    public static void clear(final Activity activity) {
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                Window window = activity.getWindow();
                if (window == null) return;
                window.addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
                window.setStatusBarColor(Color.TRANSPARENT);
                window.setNavigationBarColor(Color.TRANSPARENT);
                if (Build.VERSION.SDK_INT >= 26) noFocusBorder(window.getDecorView());
            }
        });
    }

    private static void noFocusBorder(View view) {
        view.setDefaultFocusHighlightEnabled(false);
        if (!(view instanceof ViewGroup)) return;
        ViewGroup group = (ViewGroup) view;
        for (int i = 0; i < group.getChildCount(); i++) noFocusBorder(group.getChildAt(i));
    }
}
